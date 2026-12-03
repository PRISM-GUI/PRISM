#pragma once

// io::FileWatcher (doc/design/file-watching.md): a folder tree watched for changes, reported in
// batches on the watcher's own thread. Skipped folders are never watched. inotify on Linux,
// FSEvents on macOS, polling elsewhere (or on request); bare metal and the browser have none.
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <system_error>
#include <vector>

namespace prism::io {

enum class FileChangeKind {
    created,
    modified,   // the content, not permissions or times
    removed,    // a removed folder is reported alone: everything under it is gone too (a slow
                // recursive delete, seen half done, may report some of its files first)
    rescan,     // this folder's events were lost, or it just became skipped: read it again
};

struct FileChange {
    std::filesystem::path path;   // absolute
    FileChangeKind kind;
    bool operator==(const FileChange&) const = default;
};

struct WatchOptions {
    // Asked on the watcher's thread for each folder found (never the root), and again for a
    // watched folder when an entry appears directly in it; true: the folder is not watched.
    std::function<bool(const std::filesystem::path& folder)> skip;
    int depth = -1;   // -1: the whole tree; 0: the root's own entries
    std::chrono::milliseconds batch{50};   // changes coalesced over this window
    std::optional<std::chrono::milliseconds> poll;   // set: poll at this interval, even where
                                                     // the system has a native way
};

namespace file_watcher_detail {
struct Backend;
}
class FileWatcher;
namespace file_watcher_testing {
void lose_events(FileWatcher& watcher, std::function<void()> meanwhile);
}

class FileWatcher {
public:
    // Starts watching `root`, an existing folder (else std::errc::not_a_directory). `on_change`
    // runs on the watcher's thread with the changes of one batch.
    static std::expected<FileWatcher, std::error_code>
    watch(std::filesystem::path root, WatchOptions options,
          std::function<void(std::vector<FileChange>)> on_change);

    FileWatcher(FileWatcher&&) noexcept;
    FileWatcher& operator=(FileWatcher&&) noexcept;
    ~FileWatcher();   // stops it
    FileWatcher(const FileWatcher&) = delete;
    FileWatcher& operator=(const FileWatcher&) = delete;

    // Stops watching: no callback starts after this returns. From the watcher's own callback,
    // it returns at once and the thread ends when the callback does.
    void stop();
    // How many folders the system watches for it: one per folder with inotify, one otherwise.
    [[nodiscard]] std::size_t watched_folders() const;

private:
    friend void file_watcher_testing::lose_events(FileWatcher& watcher, std::function<void()> meanwhile);
    explicit FileWatcher(std::shared_ptr<file_watcher_detail::Backend> backend);
    // Shared with the backend's thread: destroyed from its own callback, the watcher lets go
    // and the thread frees the backend when it ends.
    std::shared_ptr<file_watcher_detail::Backend> backend_;
};

} // namespace prism::io
