#pragma once

// What FileWatcher's backends share (src/io/file_watcher_*.cpp): the batch, the thread rule, and
// the walk that honours skip and depth. Internal; the tests include it for the batch and hooks.
#include <prism/io/file_watcher.hpp>

#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

namespace prism::io::file_watcher_detail {

// The changes of one batch, one per path, in the order paths first appeared.
class Batcher {
public:
    void add(FileChange change);
    [[nodiscard]] bool empty() const { return order_.empty(); }
    std::vector<FileChange> take();

private:
    std::vector<std::filesystem::path> order_;
    std::set<std::filesystem::path> listed_;   // what order_ holds: a lookup, not a scan
    std::map<std::filesystem::path, FileChangeKind> kinds_;   // absent: cancelled out
};

struct Setup {
    std::filesystem::path root;        // as the caller gave it (absolute): changes are under it
    std::filesystem::path real_root;   // with symlinks resolved, as FSEvents reports paths
    WatchOptions options;
    std::function<void(std::vector<FileChange>)> on_change;
};

// A backend runs its own thread, which holds a reference to it. stop() from any other thread
// joins it; from the thread itself (a callback destroying the watcher) it only asks it to end.
struct Backend : std::enable_shared_from_this<Backend> {
    explicit Backend(Setup setup) : setup(std::move(setup)) {}
    virtual ~Backend() = default;
    virtual std::size_t watched_folders() const = 0;
    void start();   // runs run() on the backend's thread
    void stop();
    // Called on the backend's thread with what it saw; delivers when the window has passed.
    void collect(FileChange change);
    // Called on the backend's thread each time it wakes: delivers a batch that is due.
    void deliver_due();
    std::optional<std::chrono::milliseconds> wait_time() const;   // until the pending batch is due; none pending: as long as it takes
    bool has_test_task() const;

    Setup setup;
    std::atomic<bool> stopping{false};
    std::thread thread;
    virtual void wake() {}   // interrupts the backend's wait so it sees `stopping`
    virtual void run() = 0;  // the backend's loop, until `stopping`
    // Tests: runs `meanwhile` on the backend's thread, drops the events it causes and reports
    // the loss, as a full event queue would. Backends call run_test_task() in their loop.
    void post_test_task(std::function<void()> meanwhile);
    void run_test_task();
    virtual void lose_events_now(const std::function<void()>& meanwhile) {
        meanwhile();
        collect({setup.root, FileChangeKind::rescan});
    }

private:
    std::function<void()> test_task_;   // guarded by mutex_
    mutable std::mutex mutex_;   // the pending batch and the test task
    Batcher pending_;
    std::chrono::steady_clock::time_point first_{};
};

// Whether a folder is watched: not the root's business, depth and skip for the others.
bool skipped(const Setup& setup, const std::filesystem::path& folder);
int depth_of(const Setup& setup, const std::filesystem::path& folder);   // root: 0
// A folder that is one, not a link to one: a symlinked folder is not followed.
bool real_folder(const std::filesystem::path& path);

// Built and started; null with `error` set when the system refused.
std::shared_ptr<Backend> make_native(const Setup& setup, std::error_code& error);
std::shared_ptr<Backend> make_polling(Setup setup, std::chrono::milliseconds interval);

} // namespace prism::io::file_watcher_detail

