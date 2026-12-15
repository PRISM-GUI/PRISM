# File watching

## Intent

Applications need to know when files change on disk: an IDE's file tree and open documents
(Candide), an image viewer, a tool reloading its configuration. Qt has `QFileSystemWatcher`;
PRISM has nothing, so Candide uses the Python `watchfiles` package (a Rust library on its own
thread). PRISM gets its own watcher, from C++ and from Python, and Candide moves to it.

## Goals

- Watch a **whole tree**, recursively, as one call: the case an IDE has. Watching one folder is
  the same call with `depth = 0` (its entries, no subfolders); one file is its folder, the caller
  keeping the changes to that file (no file filter option).
- **Skipped folders are never watched**: a skip test runs on each folder as it is found
  (`.git`, build folders, virtualenvs). On Linux each watched folder costs one of a limited
  number of inotify watches; a PRISM checkout with ~25 build folders must not use them up.
- New folders are followed as they appear; removed ones are dropped.
- Changes arrive **in batches** (paths and what happened), coalesced over a short window, so a
  build writing a thousand files is a few callbacks, not a thousand.
- An event the OS dropped (queue overflow) is reported as "rescan this folder", never lost silently.

## Non-goals

- The Qt-style list of watched paths (`addPath`): the user chose the tree watch; people find
  `QFileSystemWatcher` awkward exactly because an IDE must walk the tree and add every folder.
- Content diffs, file hashes, or debouncing per application: callers get paths, they read files.
- Watching on bare metal and in the browser (no file system to watch): the type exists, `watch`
  fails with `std::errc::not_supported`.

## Anti-goals

- Missing a change without saying so (overflow, watch limit reached).
- A watcher that keeps a process alive or blocks its shutdown.
- A new third-party dependency for a primitive this small.

## Approaches

- **A. PRISM's own backends** *(chosen by the user)*: inotify (Linux), FSEvents (macOS), and a
  polling fallback; each a small file behind one type. Skips apply before a folder is watched.
- B. Wrap a library (e-dant/watcher, efsw, Panoptes): none documents skipping folders, so on Linux
  they would watch every build folder, hit the watch limit, and report every object file a build
  writes; plus a vendored dependency. Rejected.
- C. Polling only: one code path, but a big tree costs CPU and battery all the time and changes
  arrive late. Kept as the fallback only.

## The design

### API (C++, `include/prism/io/file_watcher.hpp`, namespace `prism::io`)

```cpp
enum class FileChangeKind { created, modified, removed, rescan };
struct FileChange { std::filesystem::path path; FileChangeKind kind; };

struct WatchOptions {
    std::function<bool(const std::filesystem::path& folder)> skip;   // true: never watched
    int depth = -1;                                                  // -1: the whole tree
    std::chrono::milliseconds batch{50};                             // coalescing window
};

class FileWatcher {   // move-only; the destructor stops it and joins its thread
public:
    static std::expected<FileWatcher, std::error_code>
    watch(std::filesystem::path root, WatchOptions options,
          std::function<void(std::vector<FileChange>)> on_change);
    void stop();
};
```

- `on_change` runs on the watcher's own thread. A UI forwards the batch with a `Channel` (the
  ordered, lossless cross-thread type) or `AppContext::post`; the doc page shows both.
  *(Claude's call: one rule everywhere, no "logic thread when an app runs, else elsewhere".)*
- Paths in changes are absolute. A rename is a `removed` and a `created`. Folders are reported
  too. A folder created with files in it (moved in, or `mkdir -p` + writes racing the watch)
  reports itself and its files as `created`; a removed folder reports itself only (a caller drops
  everything under it). A recursive delete removes the files first: a slow one (Windows, a busy
  macOS) can be seen half done, and then some of its files are reported before the folder. `modified` is a content change (`IN_MODIFY`/`IN_CLOSE_WRITE` and their
  FSEvents and polling equivalents), not a permission or time-stamp change. Every backend follows
  these rules, and the tests check them on each.
- The root: must be an existing folder (else `std::errc::not_a_directory`); `skip` is never asked
  about it.
- `skip` is asked when a folder is found, and asked again for a watched folder when an entry
  appears directly in it, since what makes a folder skippable can arrive after the folder
  (`pyvenv.cfg` while a virtualenv is being made, `meson-info/` on `meson setup`): a folder that
  becomes skipped stops being watched and is reported as a `rescan` (the caller re-reads it and
  now leaves it out).
- `rescan` names a folder whose events were lost; the caller re-reads it (Candide: it forwards the
  folder's path, and its file list is re-read anyway).
- `watched_folders()` returns how many folders the backend watches (one on FSEvents and polling,
  one per folder on inotify): a diagnostic, and how the tests see that skipped folders cost nothing.
- Errors after start (inotify watch limit reached) are a `rescan` of the folder that could not be
  watched plus one line on stderr naming `fs.inotify.max_user_watches`. *(Claude's call.)*

Build: compiled into libprism on hosted systems, like `io::FileStream` (no `-Dio`, no Asio), so
the default Python wheels have `prism.watch`.

### Backends (`src/io/`)

- **Linux, `file_watcher_inotify.cpp`**: one inotify descriptor; a watch per folder not skipped;
  `IN_CREATE|IN_ISDIR` and `IN_MOVED_TO` of a folder walk it and add watches; `IN_IGNORED` drops
  one; `IN_Q_OVERFLOW` is a `rescan` of the root. The thread waits on `poll()` with an `eventfd`
  that `stop()` signals.
- **macOS, `file_watcher_fsevents.cpp`**: one `FSEventStream` on the root with file-level events
  (`kFSEventStreamCreateFlagFileEvents`) on a dispatch queue; skipped folders are filtered out of
  the events (FSEvents watches a tree at no per-folder cost) and the first eight top-level ones
  are also given to `FSEventStreamSetExclusionPaths`. `MustScanSubDirs` is a `rescan`.
- **Windows, `file_watcher_windows.cpp`**: one overlapped `ReadDirectoryChangesW` on the root for
  the whole tree. Its handle, shared for delete, is the only one open: the user can rename or
  delete any folder inside, which a poll cannot promise. An empty result (the system's buffer
  overflowed) or a refused read is a `rescan` of the root.
- FSEvents and `ReadDirectoryChangesW` both name a path and fold several changes into one, so both
  keep what the tree holds (`file_watcher_tree.cpp`) and report what the path is now: there and
  unknown is created, gone and known is removed (the topmost folder gone with it, alone), a file
  the system says was written is modified. A folder that arrives is walked, its contents created.
- **Fallback, `file_watcher_poll.cpp`**: walks the tree (honouring `skip`) every `poll_interval`
  (1 s), compares sizes and modification times. It reads one folder at a time and closes it before
  its subfolders: on Windows an open folder cannot be renamed, so it lists through a handle shared
  for delete, which `std::filesystem` does not use. Windows still refuses to rename a folder while
  anything inside it is open, whatever its sharing: during the moment a poll reads one of its
  subfolders. A walk that crosses a move is walked again.
  Used on the BSDs and anything else hosted, and with `poll`.
- Bare metal and Emscripten: `watch` returns `std::errc::not_supported`.

### Python (`prism.watch`)

```python
watcher = prism.watch(root, on_change, skip=lambda folder: ..., depth=-1)
watcher.stop()
```

`on_change(changes)` gets a list of `(path, kind)` with `kind` one of `"created"`, `"modified"`,
`"removed"`, `"rescan"`, on the watcher's thread, holding the GIL; `skip` likewise (it runs as
folders are found). Works with or without an app running. `stop()` releases the GIL while it
joins the thread (the thread may be waiting for the GIL to run a callback). The watcher stops
when `stop()` is called or the object is collected; collected from inside its own callback, it
stops without joining itself.

### Testing

- Linux: `tests/test_file_watcher.cpp` on a temporary tree — create, modify, remove, rename,
  new nested folders followed, skipped folders not reported (and on Linux not watched: the watch
  count is `watched_folders()`), a folder that becomes skipped, batching, overflow (an internal
  hook, `io::file_watcher_testing::overflow(FileWatcher&)`, declared in a test-only header in
  `src/io/`), stop joins quickly. The same cases run against the polling backend.
- macOS: a new CI job, `macos-latest`, builds PRISM with Apple clang (no reflection: the test is
  written without it, as most tests are) and runs `test_file_watcher` only; the rest of the suite
  is covered on Linux.
- Python: `python/tests` — `prism.watch` sees a created file, `skip` keeps a folder quiet.

### Candide

`Workspace` watches through `prism.watch` with its existing skip rule (`.git`, `__pycache__`,
`.venv`, `.candide`, folders holding `meson-info/` or `pyvenv.cfg`); its observers keep their
current signature (a set of workspace-relative paths); `watchfiles` leaves the dependencies.
Done after a prism-gui release with the watcher.

## Left to the builder

- Exact batching (time window and a size cap), and how events of one path inside a batch merge
  (created then removed inside one window: report nothing, or both — pick, document, test).
- Symlinked folders: not followed (*Claude's call*, to avoid cycles); say so in the doc page.
- The doc page: `doc/` (Read the Docs manual) gets a "Watching files" page under integrations with a
  complete C++ and Python example.
