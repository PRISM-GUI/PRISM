// The macOS backend (doc/design/file-watching.md): one FSEvents stream on the root. FSEvents
// watches a tree at no cost per folder, so skipping is done on its events, plus its exclusion
// list for the top-level skips. The stream's queue only queues the events; the backend's thread
// does the rest, so `skip` and `on_change` always run on one thread.
#include "file_watcher_backend.hpp"

#include "fsevents_shim.h"

#include <sys/stat.h>
#include <time.h>

#include <condition_variable>
#include <deque>
#include <set>

namespace prism::io::file_watcher_detail {
namespace {

namespace fs = std::filesystem;

bool real_folder(const fs::path& path) {
    std::error_code error;
    return fs::is_directory(fs::symlink_status(path, error));   // a symlinked folder is not followed
}

bool present(const fs::path& path) {
    std::error_code error;
    return fs::exists(fs::symlink_status(path, error));
}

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
    explicit FsEvents(Setup setup) : Backend(std::move(setup)) { add_tree(this->setup.root, false); }
    ~FsEvents() override { prism_fsevents_stop(stream_); }

    // The first eight skipped folders found at the start: FSEvents' own exclusion list.
    bool open() {
        std::vector<const char*> excluded;
        for (auto& folder : skipped_)
            if (excluded.size() < 8) excluded.push_back(folder.c_str());
        stream_ = prism_fsevents_start(setup.real_root.c_str(), setup.options.batch.count() / 1000.0, excluded.data(),
                                       static_cast<int>(excluded.size()), &FsEvents::queue_event, this);
        return stream_ != nullptr;
    }

    std::size_t watched_folders() const override { return 1; }
    void wake() override {
        std::lock_guard lock(mutex_);
        cv_.notify_all();
    }

    void run() override {
        while (!stopping) {
            std::deque<std::pair<fs::path, unsigned>> events;
            {
                std::unique_lock lock(mutex_);
                cv_.wait_for(lock, wait_time() + std::chrono::milliseconds{1},
                             [&] { return stopping.load() || !raw_.empty(); });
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
        std::lock_guard lock(self->mutex_);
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
        if (path == setup.root || hidden(path)) return;
        // FSEvents folds several changes into one event: what the path is now decides.
        bool now = present(path), before = known_.contains(path);
        if (!now) {
            if (before) {
                auto gone = removed_with(path);
                collect({gone, FileChangeKind::removed});
                forget_tree(gone);
            }
        } else if (!before) {
            collect({path, FileChangeKind::created});
            known_.insert(path);
            if (real_folder(path) && !skipped(setup, path)) add_tree(path, true);
            else if (real_folder(path)) skipped_.insert(path);
        } else if ((flags & (PRISM_FSE_MODIFIED | PRISM_FSE_RENAMED | PRISM_FSE_CREATED)) && !real_folder(path) &&
                   changed_since(path, started_)) {
            // a file it knew: written, or replaced by a rename (an editor's save). Not one unchanged
            // since the start: FSEvents can deliver, once started, a write made just before.
            collect({path, FileChangeKind::modified});
        }
        if (!before && now) recheck(path.parent_path());   // what makes a folder skipped can arrive after it
    }

    // The topmost folder removed along with `path`: FSEvents can send a removed file in an
    // earlier batch than its removed folder, and the folder alone is reported.
    fs::path removed_with(fs::path path) const {
        for (auto parent = path.parent_path(); parent != setup.root && known_.contains(parent) && !present(parent);
             parent = parent.parent_path())
            path = parent;
        return path;
    }

    // Under a skipped folder, or deeper than the depth asked for: not reported.
    bool hidden(const fs::path& path) const {
        for (auto parent = path.parent_path(); parent != setup.root && parent != parent.parent_path();
             parent = parent.parent_path())
            if (skipped_.contains(parent)) return true;
        return setup.options.depth >= 0 && depth_of(setup, path.parent_path()) > setup.options.depth;
    }

    void add_tree(const fs::path& folder, bool report) {
        std::error_code error;
        for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, error);
             !error && it != fs::directory_iterator(); it.increment(error)) {
            const auto& path = it->path();
            known_.insert(path);
            if (report) collect({path, FileChangeKind::created});
            if (!real_folder(path)) continue;
            if (skipped(setup, path)) skipped_.insert(path);
            else add_tree(path, report);
        }
    }

    void recheck(const fs::path& folder) {
        if (folder == setup.root || skipped_.contains(folder) || !skipped(setup, folder)) return;
        skipped_.insert(folder);
        forget_tree(folder, false);
        collect({folder, FileChangeKind::rescan});
    }

    void forget_tree(const fs::path& folder, bool itself = true) {
        if (itself) known_.erase(folder);
        for (auto it = known_.lower_bound(folder); it != known_.end();) {
            auto relative = it->lexically_relative(folder);
            if (*it != folder && (relative.empty() || *relative.begin() == "..")) break;
            it = (*it == folder) ? std::next(it) : known_.erase(it);
        }
    }

    const timespec started_ = clock_now();   // before the first scan
    prism_fsevents* stream_ = nullptr;
    std::set<fs::path> known_;     // what is there now, under folders not skipped
    std::set<fs::path> skipped_;   // skipped folders found
    std::mutex mutex_;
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
