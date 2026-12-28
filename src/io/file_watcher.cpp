// io::FileWatcher's shared parts (doc/design/file-watching.md): the batch, the thread rule, the
// walk rules, and picking a backend. The backends are src/io/file_watcher_{inotify,fsevents,poll}.cpp.
#include "file_watcher_backend.hpp"

#include <algorithm>
#include <utility>

namespace prism::io {
namespace file_watcher_detail {

void Batcher::add(FileChange change) {
    using K = FileChangeKind;
    auto it = kinds_.find(change.path);
    if (it == kinds_.end()) {
        if (listed_.insert(change.path).second) order_.push_back(change.path);
        kinds_.emplace(std::move(change.path), change.kind);
        return;
    }
    K& kind = it->second;
    if (kind == K::rescan || change.kind == K::rescan) kind = K::rescan;
    else if (kind == K::created && change.kind == K::modified) {}           // still new
    else if (kind == K::created && change.kind == K::removed) kinds_.erase(it);   // never seen
    else if (kind == K::removed && change.kind == K::created) kind = K::modified;  // replaced
    else kind = change.kind;
}

namespace {
// Whether `path` lies under a folder removed in the same batch: that folder stands for it.
bool under_removed(const std::filesystem::path& path, const std::map<std::filesystem::path, FileChangeKind>& kinds) {
    for (auto parent = path.parent_path(); parent != parent.parent_path(); parent = parent.parent_path())
        if (auto it = kinds.find(parent); it != kinds.end() && it->second == FileChangeKind::removed) return true;
    return false;
}
} // namespace

std::vector<FileChange> Batcher::take() {
    std::vector<FileChange> batch;
    for (auto& path : order_) {
        auto it = kinds_.find(path);
        if (it == kinds_.end()) continue;
        if (it->second == FileChangeKind::removed && under_removed(path, kinds_)) continue;
        batch.push_back({path, it->second});
    }
    order_.clear();
    listed_.clear();
    kinds_.clear();
    return batch;
}

void Backend::start() {
    thread = std::thread([self = shared_from_this()] { self->run(); });
}

void Backend::stop() {
    stopping = true;
    wake();
    if (!thread.joinable()) return;
    if (thread.get_id() == std::this_thread::get_id()) thread.detach();   // from its own callback
    else thread.join();
}

void Backend::collect(FileChange change) {
    std::lock_guard lock(mutex_);
    if (pending_.empty()) first_ = std::chrono::steady_clock::now();
    pending_.add(std::move(change));
}

std::optional<std::chrono::milliseconds> Backend::wait_time() const {
    std::lock_guard lock(mutex_);
    if (pending_.empty()) return std::nullopt;
    auto due = first_ + setup.options.batch - std::chrono::steady_clock::now();
    return std::max(std::chrono::duration_cast<std::chrono::milliseconds>(due), std::chrono::milliseconds{0});
}

void Backend::deliver_due() {
    std::vector<FileChange> batch;
    {
        std::lock_guard lock(mutex_);
        if (pending_.empty() || std::chrono::steady_clock::now() < first_ + setup.options.batch) return;
        batch = pending_.take();
    }
    if (!batch.empty() && !stopping) setup.on_change(std::move(batch));
}

bool Backend::has_test_task() const {
    std::lock_guard lock(mutex_);
    return test_task_ != nullptr;
}

void Backend::post_test_task(std::function<void()> meanwhile) {
    {
        std::lock_guard lock(mutex_);
        test_task_ = std::move(meanwhile);
    }
    wake();
}

void Backend::run_test_task() {
    std::function<void()> task;
    {
        std::lock_guard lock(mutex_);
        task = std::exchange(test_task_, nullptr);
    }
    if (task) lose_events_now(task);
}

int depth_of(const Setup& setup, const std::filesystem::path& folder) {
    auto relative = folder.lexically_relative(setup.root);
    if (relative.empty() || relative == ".") return 0;
    return static_cast<int>(std::distance(relative.begin(), relative.end()));
}

bool skipped(const Setup& setup, const std::filesystem::path& folder) {
    if (folder == setup.root) return false;
    if (setup.options.depth >= 0 && depth_of(setup, folder) > setup.options.depth) return true;
    return setup.options.skip && setup.options.skip(folder);
}

bool real_folder(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::is_directory(std::filesystem::symlink_status(path, error));
}

} // namespace file_watcher_detail

std::expected<FileWatcher, std::error_code>
FileWatcher::watch(std::filesystem::path root, WatchOptions options,
                   std::function<void(std::vector<FileChange>)> on_change) {
    std::error_code error;
    if (!std::filesystem::is_directory(root, error)) return std::unexpected(std::make_error_code(std::errc::not_a_directory));
    // As given, made absolute: a caller watching ~/src through a symlink gets ~/src paths.
    auto given = std::filesystem::absolute(root, error).lexically_normal();
    if (given.has_parent_path() && !given.has_filename()) given = given.parent_path();   // no trailing '/'
    auto real = std::filesystem::canonical(root, error);
    if (error) return std::unexpected(error);
    file_watcher_detail::Setup setup{std::move(given), std::move(real), std::move(options), std::move(on_change)};
    if (!setup.options.poll) {
        auto backend = file_watcher_detail::make_native(setup, error);
        if (backend) return FileWatcher{std::move(backend)};
        if (error != std::errc::not_supported) return std::unexpected(error);
    }
    // No native way here (Windows, the BSDs...), or polling asked for.
    auto interval = setup.options.poll.value_or(std::chrono::milliseconds{1000});
    return FileWatcher{file_watcher_detail::make_polling(std::move(setup), interval)};
}

FileWatcher::FileWatcher(std::shared_ptr<file_watcher_detail::Backend> backend) : backend_(std::move(backend)) {}
FileWatcher::FileWatcher(FileWatcher&&) noexcept = default;
FileWatcher& FileWatcher::operator=(FileWatcher&& other) noexcept {
    if (this != &other) {
        stop();
        backend_ = std::move(other.backend_);
    }
    return *this;
}
FileWatcher::~FileWatcher() { stop(); }

void FileWatcher::stop() {
    if (!backend_) return;
    backend_->stop();
    backend_.reset();   // from its own callback, the thread still holds it until it ends
}

std::size_t FileWatcher::watched_folders() const { return backend_ ? backend_->watched_folders() : 0; }

namespace file_watcher_testing {
void lose_events(FileWatcher& watcher, std::function<void()> meanwhile) {
    if (watcher.backend_) watcher.backend_->post_test_task(std::move(meanwhile));
}
}

} // namespace prism::io
