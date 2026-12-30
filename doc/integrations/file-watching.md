# Watching files

`io::FileWatcher` tells you when files change under a folder: an editor reloading a file, a
file tree staying current, a tool reloading its configuration. It watches a whole tree at once,
and the folders you skip are never watched at all.

| Part | Header | Meson option | Link with |
|---|---|---|---|
| The watcher | `prism/io/file_watcher.hpp` | always (not on bare metal) | `prism_dep` |
| From Python | `prism.watch` | always | the `prism` package |

| System | How |
|---|---|
| Linux | inotify, one watch per folder not skipped |
| macOS | FSEvents, one stream for the tree |
| Windows | `ReadDirectoryChangesW`, one handle for the tree |
| The BSDs, the browser | polling, every second (or `poll`) |
| Bare metal | none: `watch` fails with `std::errc::not_supported` |

## In a window

Changes come in batches, on the watcher's own thread. A `Channel` carries them to the logic
thread, where the model may change:

```cpp
#include <prism/prism.hpp>
#include <prism/io/file_watcher.hpp>
using namespace prism;

struct Project {
    core::List<std::string> log;
    core::Channel<std::vector<io::FileChange>> changes;
    std::optional<io::FileWatcher> watcher;

    void attach(app::AppContext& ctx) {
        io::WatchOptions options;
        options.skip = [](const std::filesystem::path& folder) {
            return folder.filename() == ".git" || std::filesystem::exists(folder / "meson-info");
        };
        auto made = io::FileWatcher::watch(".", options,
                                           [this](std::vector<io::FileChange> batch) { changes.send(std::move(batch)); });
        if (made) watcher.emplace(std::move(*made));
        ctx.receive(changes, [this](const std::vector<io::FileChange>& batch) {
            for (auto& c : batch) log.push_back(c.path.string());
        });
    }

    void view(app::ViewBuilder& vb) { vb.list(log).follow_tail(); }
};
```

The watcher stops when it is destroyed, or with `stop()`.

## From Python

```python
import prism

def changed(changes):           # on the watcher's thread
    for path, kind in changes:  # kind: "created", "modified", "removed" or "rescan"
        print(kind, path)

watcher = prism.watch("src", changed, skip=lambda folder: folder.endswith("/build"))
# poll=1.0: walk the tree every second instead of the system's own way
...
watcher.stop()
```

`on_change` and `skip` run on the watcher's thread. To change a model from there, post to the
logic thread, as any other worker does. `stop()` may be called from anywhere, including the
callback; dropping the last reference stops it too.

## What is reported

| Kind | When |
|---|---|
| `created` | a file or folder appeared; a folder that arrived with files in it (moved in, made at once) reports each of them too |
| `modified` | a file's content changed (not its permissions or time stamps) |
| `removed` | a file or folder went away; a removed folder is reported alone, everything under it went with it (a slow recursive delete, seen half done, can report some of its files first) |
| `rescan` | the system dropped events for this folder, or the folder just became skipped: read it again |

- Paths are absolute, under the root as you gave it: watching `~/src` through a symlink
  reports `~/src/...`, not where the link points. A rename is a `removed` and a `created`; a
  file replaced by a rename onto it (how many editors save) is `modified`.
- In Python, paths are `str` decoded as `os.fsdecode` does: a name that is not valid UTF-8 comes
  back to its bytes with `os.fsencode`.
- Changes are merged over `batch` (50 ms): a file written in a thousand small writes is one
  `modified`; a file created and removed in the same batch is `removed`, though its creation was never reported.
- `skip(folder)` is asked as folders are found, never for the root, and again for a folder when
  an entry appears directly in it: what makes a folder skippable (a `meson-info/`, a
  `pyvenv.cfg`) often arrives after the folder.
- `depth = 0` watches the root's own entries only; `-1` (the default) the whole tree.
- Symbolic links to folders are listed, not followed.

## On Linux

Each watched folder uses one inotify watch, and a user has a limited number of them
(`/proc/sys/fs/inotify/max_user_watches`). Skip build folders and virtualenvs: they hold most
of a project's folders. When the limit is reached, the folder that could not be watched is
reported as `rescan` and one line on stderr names the setting to raise.
`watched_folders()` says how many folders the watcher holds.
