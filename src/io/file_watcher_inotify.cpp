// The Linux backend (doc/design/file-watching.md): one inotify watch per folder that is not
// skipped. A folder that appears is walked (its contents reported, its folders watched); one
// that goes away takes its watches with it.
#include "file_watcher_backend.hpp"

#include <cerrno>
#include <cstdio>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <unistd.h>

#include <set>

namespace prism::io::file_watcher_detail {
namespace {

namespace fs = std::filesystem;

// No IN_ATTRIB: a permission or time-stamp change is not a change of the file.
constexpr std::uint32_t mask = IN_CREATE | IN_DELETE | IN_MODIFY | IN_CLOSE_WRITE | IN_MOVED_FROM |
                               IN_MOVED_TO | IN_ONLYDIR | IN_DONT_FOLLOW;

bool real_folder(const fs::path& path) {
    std::error_code error;
    return fs::is_directory(fs::symlink_status(path, error));   // a symlinked folder is not followed
}

class Inotify final : public Backend {
public:
    Inotify(Setup setup, int fd, int wake_fd) : Backend(std::move(setup)), fd_(fd), wake_fd_(wake_fd) {
        add_tree(this->setup.root, false);
    }
    ~Inotify() override {
        ::close(fd_);
        ::close(wake_fd_);
    }
    std::size_t watched_folders() const override { return count_; }
    void wake() override {
        std::uint64_t one = 1;
        (void)!::write(wake_fd_, &one, sizeof one);
    }

    // Tests: as a full queue would, the events `meanwhile` causes are lost, then reported so.
    void lose_events_now(const std::function<void()>& meanwhile) override {
        drain();
        meanwhile();
        drain();
        overflowed();
    }

    void run() override {
        alignas(inotify_event) char buffer[64 * 1024];
        while (!stopping) {
            pollfd fds[2] = {{fd_, POLLIN, 0}, {wake_fd_, POLLIN, 0}};
            const auto due = wait_time();
            ::poll(fds, 2, due ? static_cast<int>(due->count()) + 1 : -1);
            if (std::uint64_t woken = 0; fds[1].revents & POLLIN) (void)!::read(wake_fd_, &woken, sizeof woken);
            if (stopping) break;
            run_test_task();
            if (fds[0].revents & POLLIN) {
                for (ssize_t n; (n = ::read(fd_, buffer, sizeof buffer)) > 0;)
                    for (char* at = buffer; at < buffer + n;) {
                        auto* event = reinterpret_cast<inotify_event*>(at);
                        handle(*event);
                        at += sizeof(inotify_event) + event->len;
                    }
            }
            deliver_due();
        }
    }

private:
    void handle(const inotify_event& event) {
        if (event.mask & IN_Q_OVERFLOW) {
            overflowed();
            return;
        }
        auto folder = folders_.find(event.wd);
        if (folder == folders_.end()) return;
        if (event.mask & IN_IGNORED) {   // the folder is gone, or no longer watched
            forget(event.wd);
            return;
        }
        if (event.len == 0) return;
        fs::path parent = folder->second;
        fs::path path = parent / event.name;
        bool is_folder = event.mask & IN_ISDIR;
        if (event.mask & (IN_CREATE | IN_MOVED_TO)) {
            // a file moved onto one that was there (an editor's save) replaces it: modified
            bool replaced = !is_folder && !files_.insert(path).second;
            collect({path, replaced ? FileChangeKind::modified : FileChangeKind::created});
            if (is_folder && !skipped(setup, path)) add_tree(path, true);
            recheck(parent);   // what makes a folder skipped can arrive after it
        } else if (event.mask & (IN_DELETE | IN_MOVED_FROM)) {
            collect({path, FileChangeKind::removed});
            if (is_folder) unwatch_tree(path);
            else files_.erase(path);
        } else if (event.mask & (IN_MODIFY | IN_CLOSE_WRITE)) {
            if (!is_folder) collect({path, FileChangeKind::modified});
        }
    }

    // Watches `folder` and the folders under it that are not skipped; `report`: a new folder,
    // whose contents arrived before its watch, so they are reported as created.
    void add_tree(const fs::path& folder, bool report) {
        if (!watch(folder)) return;
        std::error_code error;
        for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, error);
             !error && it != fs::directory_iterator(); it.increment(error)) {
            const auto& path = it->path();
            bool folder = real_folder(path);
            if (!folder) files_.insert(path);
            if (report) collect({path, FileChangeKind::created});
            if (folder && !skipped(setup, path)) add_tree(path, report);
        }
    }

    bool watch(const fs::path& folder) {
        // The root may be a symlink the caller chose: followed. Links inside the tree are not.
        int wd = ::inotify_add_watch(fd_, folder.c_str(), folder == setup.root ? mask & ~IN_DONT_FOLLOW : mask);
        if (wd < 0) {
            if (errno == ENOSPC && !warned_) {
                warned_ = true;
                std::fprintf(stderr, "prism: out of inotify watches at %s; raise fs.inotify.max_user_watches\n",
                             folder.c_str());
            }
            if (errno == ENOSPC) collect({folder, FileChangeKind::rescan});
            return false;
        }
        if (folders_.emplace(wd, folder).second) ++count_;
        watched_.insert_or_assign(folder, wd);
        return true;
    }

    // A folder that became skipped: its watches go, and the caller reads it again.
    void recheck(const fs::path& folder) {
        if (folder == setup.root || !skipped(setup, folder)) return;
        unwatch_tree(folder);
        collect({folder, FileChangeKind::rescan});
    }

    // Events were lost: what appeared meanwhile is found by walking again (watching a folder
    // twice is harmless: inotify returns the same watch), and the caller reads the tree again.
    void overflowed() {
        add_tree(setup.root, false);
        collect({setup.root, FileChangeKind::rescan});
    }

    void drain() {
        alignas(inotify_event) char buffer[64 * 1024];
        while (::read(fd_, buffer, sizeof buffer) > 0) {}
    }

    void unwatch_tree(const fs::path& folder) {
        // the files known under it go too
        for (auto it = files_.lower_bound(folder); it != files_.end();) {
            auto relative = it->lexically_relative(folder);
            if (relative.empty() || *relative.begin() == "..") break;
            it = files_.erase(it);
        }
        for (auto it = watched_.lower_bound(folder); it != watched_.end();) {
            auto relative = it->first.lexically_relative(folder);
            if (it->first != folder && (relative.empty() || *relative.begin() == "..")) break;
            ::inotify_rm_watch(fd_, it->second);   // its IN_IGNORED follows; forget now anyway
            if (folders_.erase(it->second)) --count_;
            it = watched_.erase(it);
        }
    }

    void forget(int wd) {
        auto it = folders_.find(wd);
        if (it == folders_.end()) return;
        // Another folder can be there by now, moved onto this one: its watch stays.
        if (const auto at = watched_.find(it->second); at != watched_.end() && at->second == wd) watched_.erase(at);
        folders_.erase(it);
        --count_;
    }

    int fd_;
    int wake_fd_;
    std::map<int, fs::path> folders_;   // watch -> folder
    std::map<fs::path, int> watched_;   // folder -> watch, sorted: a subtree is a range
    std::set<fs::path> files_;          // the files under watched folders: replaced or new?
    std::atomic<std::size_t> count_{0};
    bool warned_ = false;
};

} // namespace

std::shared_ptr<Backend> make_native(const Setup& setup, std::error_code& error) {
    int fd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd < 0) {
        error = std::error_code(errno, std::generic_category());
        return nullptr;
    }
    int wake_fd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (wake_fd < 0) {
        error = std::error_code(errno, std::generic_category());
        ::close(fd);
        return nullptr;
    }
    auto backend = std::make_shared<Inotify>(setup, fd, wake_fd);
    backend->start();
    return backend;
}

} // namespace prism::io::file_watcher_detail
