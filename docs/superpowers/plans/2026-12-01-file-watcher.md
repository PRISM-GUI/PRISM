# File watcher Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** `io::FileWatcher` (C++) and `prism.watch` (Python): a recursive tree watch with skipped folders never watched, changes in batches, inotify on Linux, FSEvents on macOS, polling elsewhere.

**Architecture:** One public header and a shared batching/merging core (`src/io/file_watcher.cpp`); one backend file per system, chosen in `src/meson.build` by host system; the polling backend also selectable on any system (`WatchOptions::poll`), so the shared test suite runs against it on Linux too.

**Tech Stack:** C++26 (no reflection needed), Meson, doctest, nanobind; inotify + eventfd (Linux), CoreServices FSEvents (macOS).

**Spec:** `doc/design/file-watching.md`

## Global Constraints

- Header `include/prism/io/file_watcher.hpp`, namespace `prism::io`; non-template code in `src/io/`.
- Compiled into libprism on hosted systems (not `-Dio`/Asio); bare metal (`host_machine.system() == 'none'`) and Emscripten: `watch` returns `std::errc::not_supported`.
- `on_change` and `skip` run on the watcher's own thread; the destructor and `stop()` stop and join it (never join from the watcher thread itself).
- Event rules (every backend): absolute paths; folders reported; a created folder reports itself and its files `created`; a removed folder reports only itself; `modified` = content change only; rename = `removed` + `created`; `rescan` = a folder whose events were lost or that just became skipped.
- Root must be an existing folder (`std::errc::not_a_directory` otherwise); `skip` never asked about the root; `skip` asked again for a watched folder when an entry appears directly in it.
- Symlinked folders are not followed.
- Builds and tests run on the Coder workspace `prism`, one at a time, foreground.

## Review Focus

1. A file written in many small `write()` calls (a build) — one `modified` per batch, not one per write. (Task 1 merge rule + Task 2 test)
2. `mkdir -p a/b/c && touch a/b/c/f` faster than the watch is added — `a`, `a/b`, `a/b/c`, `f` all reported `created`. (Task 2)
3. A folder deleted with watched subfolders inside — no stale watches left (`watched_folders()` drops back), no crash on `IN_IGNORED` for descendants. (Task 2)
4. `stop()` while a callback is running, and destroying the watcher from inside its callback — no deadlock, no use-after-free. (Task 1 for the thread rule; Task 4 for Python)
5. A path with non-ASCII characters — reported byte-exact. (Task 2)

---

## File Structure

- Create `include/prism/io/file_watcher.hpp` — API.
- Create `src/io/file_watcher.cpp` — `FileWatcher` move/stop/destructor, the `Batcher` (merging and the time window), backend selection.
- Create `src/io/file_watcher_backend.hpp` — the internal backend interface and `file_watcher_testing::overflow`.
- Create `src/io/file_watcher_poll.cpp`, `src/io/file_watcher_inotify.cpp`, `src/io/file_watcher_fsevents.cpp`, `src/io/file_watcher_none.cpp`.
- Modify `src/meson.build` — sources per host system; CoreServices on macOS.
- Create `tests/test_file_watcher.cpp`; register `'file_watcher'` in `tests/meson.build` `headless_tests`.
- Modify `python/src/prism_ext.cpp` (+ `python/prism/__init__.py` export) — `prism.watch`.
- Create `doc/integrations/file-watching.md`; link from `doc/index.md`.
- Modify `.github/workflows/ci.yml` — a `macos-watcher` job.

---

### Task 1: API, batching, and the polling backend

**Interfaces — Produces:**
- `enum class FileChangeKind { created, modified, removed, rescan };`
- `struct FileChange { std::filesystem::path path; FileChangeKind kind; bool operator==(const FileChange&) const = default; };`
- `struct WatchOptions { std::function<bool(const std::filesystem::path&)> skip; int depth = -1; std::chrono::milliseconds batch{50}; std::optional<std::chrono::milliseconds> poll; };` — `poll` set: the polling backend at that interval.
- `class FileWatcher { static std::expected<FileWatcher, std::error_code> watch(std::filesystem::path root, WatchOptions, std::function<void(std::vector<FileChange>)> on_change); void stop(); std::size_t watched_folders() const; };` move-only.
- Internal (`src/io/file_watcher_backend.hpp`): `struct WatchBackend { virtual ~WatchBackend(); virtual std::size_t watched_folders() const = 0; virtual void stop() = 0; };` and `class Batcher { void add(FileChange); }` delivering merged batches every `batch`.
- Merge rule in a batch (decided here): per path, last kind wins, except `created` then `modified` → `created`, `created` then `removed` → dropped, `removed` then `created` → `modified` for a file. Order: first appearance.

- [ ] **Step 1: Failing tests** in `tests/test_file_watcher.cpp`, a `Tree` fixture (temp folder, removed after) and `Collected` (a mutex-guarded vector, `wait_for(pred, 3s)`), cases parameterized over `{poll 20 ms}` (Task 2 adds native):
  - `a created file is reported once as created`;
  - `a modified file is modified; many writes in a batch are one change`;
  - `a removed file and a renamed file` (`removed` old, `created` new);
  - `a new folder with files reports all of them`;
  - `a removed folder reports itself only`;
  - `a skipped folder is never reported` (`skip` = name `build`);
  - `depth 0 ignores subfolders`;
  - `a missing root is not_a_directory`;
  - `stop returns quickly and nothing arrives after it`;
  - `the watcher may be destroyed from its own callback` (callback resets a `std::optional<FileWatcher>` captured by reference; no deadlock — test finishes);
  - `the batcher merges` — unit test of `Batcher` with a fake clock: the merge rule table above.
- [ ] **Step 2: Register the test; build; run; expect compile failure** (`ninja -C builddir tests/test_file_watcher`).
- [ ] **Step 3: Implement** the header, `file_watcher.cpp` (thread ownership: the backend owns its thread; `FileWatcher` holds `std::unique_ptr<WatchBackend>`; destructor calls `stop()`; a backend's `stop()` called on its own thread sets the flag and detaches), the `Batcher`, and the polling backend (snapshot `path → (is_dir, size, mtime)` walked with `skip`/`depth`, diffed each interval).
- [ ] **Step 4: Run `./builddir/tests/test_file_watcher`; expect PASS.** Then the full `meson test -C builddir`.
- [ ] **Step 5: Commit** `feat(io): FileWatcher: a tree watch in batches, with skipped folders; the polling backend`.

### Task 2: inotify backend (Linux)

**Interfaces — Consumes:** Task 1's `WatchBackend`, `Batcher`. **Produces:** native backend on Linux; `io::file_watcher_testing::overflow(FileWatcher&)` (forces the overflow path).

- [ ] **Step 1: Failing tests:** the Task 1 cases now also run with `poll` unset (native); plus native-only:
  - `skipped folders cost no watch`: tree with `src/` and `build/` (100 subfolders); `watched_folders() == 2` (root + src);
  - `a folder that becomes skipped stops being watched`: skip = "holds meson-info"; `mkdir sub; mkdir sub/meson-info` → a `rescan` of `sub`, `watched_folders()` back to 1, later writes in `sub` unreported;
  - `mkdir -p a/b/c and a file, at once`: all four `created` (Review Focus 2);
  - `removing a tree drops its watches` (Review Focus 3);
  - `overflow is a rescan of the root` (via the hook);
  - `a non-ASCII name is reported exactly` (`é漢.txt`, Review Focus 5).
- [ ] **Step 2: Run; expect the native cases to fail** (until this task, `poll` unset returns `std::errc::not_supported` on Linux).
- [ ] **Step 3: Implement** `file_watcher_inotify.cpp`: `inotify_init1(IN_NONBLOCK|IN_CLOEXEC)`, `eventfd` for stop, `poll()` on both; mask `IN_CREATE|IN_DELETE|IN_MODIFY|IN_CLOSE_WRITE|IN_MOVED_FROM|IN_MOVED_TO|IN_DELETE_SELF|IN_ONLYDIR` (no `IN_ATTRIB`); `wd → path` map; a created/moved-in folder is walked (reporting its contents `created`, adding watches, honouring `skip`); an entry appearing in folder F re-asks `skip(F)`; `ENOSPC` from `inotify_add_watch` → `rescan` of that folder and one stderr line naming `fs.inotify.max_user_watches`.
- [ ] **Step 4: Run; expect PASS;** full suite.
- [ ] **Step 5: Commit** `feat(io): FileWatcher on Linux: inotify, a watch per folder not skipped`.

### Task 3: FSEvents backend (macOS) and its CI job

**Interfaces — Consumes:** Task 1/2 test suite (native cases). **Produces:** native backend on macOS.

- [ ] **Step 1: Add the CI job** `macos-watcher` (`macos-latest`): `pip install meson ninja`, `meson setup builddir -Dsdl=disabled`, `meson compile -C builddir tests/test_file_watcher`, run it. Push nothing yet: the job runs when the user approves a push.
- [ ] **Step 2: Implement** `file_watcher_fsevents.cpp`: `FSEventStreamCreate` on the root, `kFSEventStreamCreateFlagFileEvents|kFSEventStreamCreateFlagNoDefer|kFSEventStreamCreateFlagWatchRoot`, latency = `batch`; `FSEventStreamSetDispatchQueue` on a private serial queue; flags → kinds (`ItemCreated`, `ItemRemoved`, `ItemModified`, `ItemRenamed` resolved by `exists()`); events under a skipped folder dropped (skip asked once per folder, cached; re-asked when an entry appears directly in it); first eight top-level skips to `FSEventStreamSetExclusionPaths`; `MustScanSubDirs`/`UserDropped`/`KernelDropped` → `rescan`. `watched_folders()` = 1. Native-only Linux tests that count watches are `#ifdef __linux__`.
- [ ] **Step 3: Verify:** no macOS SDK here, so the CI job is the compile and test check; the commit message says so. Locally, only the Linux build (unaffected) is run.
- [ ] **Step 4: Commit** `feat(io): FileWatcher on macOS: FSEvents; a CI job runs its tests`.

### Task 4: `prism.watch` and the doc page

**Interfaces — Consumes:** `io::FileWatcher`. **Produces:** `prism.watch(root, on_change, *, skip=None, depth=-1, batch=0.05) -> Watcher` with `.stop()`, `.watched_folders()`; `on_change(list[tuple[str, str]])`.

- [ ] **Step 1: Failing Python tests** (`python/tests/test_prism_python.py`): a created file arrives as `(path, "created")`; `skip` keeps a folder quiet; `stop()` from the main thread while a callback holds the GIL returns (callback sleeps 0.3 s, `stop()` called meanwhile); dropping the last reference inside the callback finishes (Review Focus 4); a missing root raises `NotADirectoryError`.
- [ ] **Step 2: Run; expect AttributeError.**
- [ ] **Step 3: Implement** in `prism_ext.cpp`: a `PyWatcher` holding the `FileWatcher`; callbacks acquire the GIL; `stop()` under `gil_scoped_release`; the error code mapped to `OSError` subclasses.
- [ ] **Step 4: Run; expect PASS;** full suites; syntax check without reflection and with clang+libc++.
- [ ] **Step 5: Write `doc/integrations/file-watching.md`** (C++ example forwarding through a `Channel`, Python example, the event rules, platform table, the inotify limit) and link it; `sphinx-build doc` with no warnings.
- [ ] **Step 6: Commit** `feat(python): prism.watch, and a page on watching files`.

## After the tasks

Ask to push (CI runs the macOS job); then a prism-gui release; then Candide's `Workspace` moves to `prism.watch` and drops `watchfiles` (its own small plan).
