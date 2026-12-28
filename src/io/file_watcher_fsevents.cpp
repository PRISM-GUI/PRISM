// The macOS backend (doc/design/file-watching.md): one FSEvents stream on the root. FSEvents
// watches a tree at no cost per folder, so skipping is done on its events, plus its exclusion
// list for the top-level skips. The stream's queue only queues the events; the backend's thread
// does the rest, so `skip` and `on_change` always run on one thread.
#include "file_watcher_tree.hpp"

#include "fsevents_shim.h"

#include <sys/stat.h>
#include <time.h>

#include <condition_variable>
#include <deque>
#include <set>

namespace prism::io::file_watcher_detail {
namespace {

namespace fs = std::filesystem;

timespec clock_now() {
    timespec time{};
    clock_gettime(CLOCK_REALTIME, &time);
    return time;
}

// Status change, not modification time: a copy that keeps the old modification time (rsync,
// tar) still changes the file.
bool changed_since(const fs::path& path, timespec since) {
    struct stat info{};
    if (::stat(path.c_str(), &info) != 0) return true;
    const auto& changed = info.st_ctimespec;
    return changed.tv_sec != since.tv_sec ? changed.tv_sec > since.tv_sec : changed.tv_nsec >= since.tv_nsec;
}

class FsEvents final : public Backend {
public:
    explicit FsEvents(Setup setup) : Backend(std::move(setup)) { tree_.load(); }
    ~FsEvents() override { prism_fsevents_stop(stream_); }

    // The first eight skipped folders found at the start: FSEvents' own exclusion list.
    bool open() {
        std::vector<const char*> excluded;
        for (auto& folder : tree_.skipped_folders())
            if (excluded.size() < 8) excluded.push_back(folder.c_str());
        stream_ = prism_fsevents_start(setup.real_root.c_str(), setup.options.batch.count() / 1000.0, excluded.data(),
                                       static_cast<int>(excluded.size()), &FsEvents::queue_event, this);
        return stream_ != nullptr;
    }

    std::size_t watched_folders() const override { return 1; }
    void wake() override {
        std::lock_guard lock(queue_mutex_);
        cv_.notify_all();
    }

    void run() override {
        while (!stopping) {
            std::deque<std::pair<fs::path, unsigned>> events;
            {
                std::unique_lock lock(queue_mutex_);
                const auto woken = [&] { return stopping.load() || !raw_.empty() || has_test_task(); };
                if (const auto due = wait_time()) cv_.wait_for(lock, *due + std::chrono::milliseconds{1}, woken);
                else cv_.wait(lock, woken);
                events.swap(raw_);
            }
            if (stopping) break;
            run_test_task();
            for (auto& [path, flags] : events) handle(path, flags);
            deliver_due();
        }
    }

private:
    static void queue_event(void* context, const char* path, unsigned flags) {
        auto* self = static_cast<FsEvents*>(context);
        auto given = self->as_given(fs::path(path));
        std::lock_guard lock(self->queue_mutex_);
        self->raw_.emplace_back(std::move(given), flags);
        self->cv_.notify_all();
    }

    // FSEvents reports resolved paths (/private/var/...): back under the root as the caller gave it.
    fs::path as_given(fs::path path) const {
        auto text = path.string();
        while (text.size() > 1 && text.back() == '/') text.pop_back();   // a rescan of a folder may end in '/'
        path = text;
        auto relative = path.lexically_relative(setup.real_root);
        if (relative.empty() || *relative.begin() == "..") return path;
        return relative == "." ? setup.root : (setup.root / relative).lexically_normal();
    }

    void handle(const fs::path& path, unsigned flags) {
        if (flags & PRISM_FSE_RESCAN) {
            collect({path, FileChangeKind::rescan});
            return;
        }
        // Not a file unchanged since the start: FSEvents can deliver, once started, a write made
        // just before.
        tree_.handle(path, (flags & (PRISM_FSE_MODIFIED | PRISM_FSE_RENAMED | PRISM_FSE_CREATED)) &&
                               changed_since(path, started_));
    }

    const timespec started_ = clock_now();   // before the first scan
    prism_fsevents* stream_ = nullptr;
    TreeState tree_{*this};
    std::mutex queue_mutex_;
    std::condition_variable cv_;
    std::deque<std::pair<fs::path, unsigned>> raw_;   // from the stream's queue, not handled yet
};

} // namespace

std::shared_ptr<Backend> make_native(const Setup& setup, std::error_code& error) {
    auto backend = std::make_shared<FsEvents>(setup);
    if (!backend->open()) {
        error = std::make_error_code(std::errc::io_error);
        return nullptr;
    }
    backend->start();
    return backend;
}

} // namespace prism::io::file_watcher_detail
