// The polling backend (doc/design/file-watching.md): walks the tree every interval and compares
// what it finds. The fallback where the system has no native way, and on request (tests).
#include "file_watcher_backend.hpp"

#include <condition_variable>
#include <set>

namespace prism::io::file_watcher_detail {
namespace {

namespace fs = std::filesystem;

struct Entry {
    bool folder = false;
    std::uintmax_t size = 0;
    fs::file_time_type time{};
};

struct Snapshot {
    std::map<fs::path, Entry> entries;   // everything watched, the root excluded
    std::set<fs::path> skipped;          // folders found and left out
    bool torn = false;                   // something went away while walked: part before, part after
};

Snapshot walk(const Setup& setup) {
    Snapshot snap;
    std::error_code error;
    // simplify: a symlinked folder is listed, not followed (no cycles); follow it when asked for.
    // From the resolved root: Emscripten's NODERAWFS cannot open a symlinked folder (ENOTDIR).
    fs::recursive_directory_iterator it(setup.real_root, fs::directory_options::skip_permission_denied, error);
    for (; !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
        const auto path = setup.root / it->path().lexically_relative(setup.real_root);
        std::error_code unread;   // moved or removed while walked; or a link to nothing, kept
        bool link = it->is_symlink(unread);
        bool folder = !link && it->is_directory(unread);
        if (folder && skipped(setup, path)) {   // listed (it can appear and go), not looked into
            snap.skipped.insert(path);
            snap.entries.emplace(path, Entry{true, 0, {}});
            it.disable_recursion_pending();
            continue;
        }
        Entry entry{folder, 0, {}};
        if (!folder) {
            entry.size = it->file_size(unread);
            entry.time = it->last_write_time(unread);
        }
        if (unread && !link) snap.torn = true;
        else snap.entries.emplace(path, entry);
    }
    snap.torn = snap.torn || bool(error);   // stopped early: what it did not reach would look removed
    return snap;
}

// A walk that crossed a move saw part of the tree before it and part after: walk again. A retry
// crosses the next move about one time in five when moves come every few milliseconds.
// simplify: ten walks at most; a tree that keeps moving faster is reported as last seen.
Snapshot steady_walk(const Setup& setup) {
    Snapshot snap = walk(setup);
    for (int walks = 1; snap.torn && walks < 10; ++walks) snap = walk(setup);
    return snap;
}

bool under_any(const fs::path& path, const std::set<fs::path>& folders) {
    for (auto parent = path.parent_path(); !parent.empty() && parent != parent.parent_path(); parent = parent.parent_path())
        if (folders.contains(parent)) return true;
    return false;
}

class Polling final : public Backend {
public:
    Polling(Setup setup, std::chrono::milliseconds interval) : Backend(std::move(setup)), interval_(interval) {
        last_ = steady_walk(this->setup);
    }
    std::size_t watched_folders() const override { return 1; }
    void wake() override {
        std::lock_guard lock(mutex_);
        cv_.notify_all();
    }

    void run() override {
        auto next_scan = std::chrono::steady_clock::now() + interval_;
        while (!stopping) {
            {
                std::unique_lock lock(mutex_);
                auto until = std::min(next_scan, std::chrono::steady_clock::now() + wait_time());
                cv_.wait_until(lock, until, [&] { return stopping.load(); });
            }
            if (stopping) break;
            run_test_task();
            if (std::chrono::steady_clock::now() >= next_scan) {
                scan();
                next_scan = std::chrono::steady_clock::now() + interval_;
            }
            deliver_due();
        }
    }

private:
    void scan() {
        Snapshot now = steady_walk(setup);
        std::set<fs::path> newly_skipped;
        for (auto& folder : now.skipped)
            if (!last_.skipped.contains(folder) && last_.entries.contains(folder)) newly_skipped.insert(folder);
        std::set<fs::path> removed_folders;
        for (auto& [path, entry] : last_.entries) {
            if (now.entries.contains(path) || under_any(path, newly_skipped)) continue;
            if (entry.folder) removed_folders.insert(path);
        }
        for (auto& [path, entry] : last_.entries) {
            if (now.entries.contains(path) || under_any(path, newly_skipped)) continue;
            if (!under_any(path, removed_folders)) collect({path, FileChangeKind::removed});   // a folder alone
        }
        for (auto& folder : newly_skipped) collect({folder, FileChangeKind::rescan});
        for (auto& [path, entry] : now.entries) {
            auto before = last_.entries.find(path);
            if (before == last_.entries.end()) collect({path, FileChangeKind::created});
            else if (!entry.folder && (entry.size != before->second.size || entry.time != before->second.time))
                collect({path, FileChangeKind::modified});
        }
        last_ = std::move(now);
    }

    std::chrono::milliseconds interval_;
    Snapshot last_;
    std::mutex mutex_;
    std::condition_variable cv_;
};

} // namespace

std::shared_ptr<Backend> make_polling(Setup setup, std::chrono::milliseconds interval) {
    auto backend = std::make_shared<Polling>(std::move(setup), interval);
    backend->start();
    return backend;
}

} // namespace prism::io::file_watcher_detail
