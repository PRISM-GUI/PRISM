// The tree a one-handle backend watches (file_watcher_tree.hpp): FSEvents and ReadDirectoryChangesW.
#include "file_watcher_tree.hpp"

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

} // namespace

void TreeState::load() { add_tree(backend_.setup.root, false); }

void TreeState::handle(const fs::path& path, bool written) {
    if (path == backend_.setup.root || hidden(path)) return;
    bool now = present(path), before = known_.contains(path);
    if (!now) {
        if (before) {
            auto gone = removed_with(path);
            backend_.collect({gone, FileChangeKind::removed});
            forget_tree(gone);
        }
    } else if (!before) {
        backend_.collect({path, FileChangeKind::created});
        known_.insert(path);
        if (real_folder(path) && !skipped(backend_.setup, path)) add_tree(path, true);
        else if (real_folder(path)) skipped_.insert(path);
    } else if (!real_folder(path)) {
        if (written) backend_.collect({path, FileChangeKind::modified});
    } else if (known_empty(path) && !skipped_.contains(path)) {
        add_tree(path, true);   // another folder may have been moved onto it, which only an empty one allows
    }
    if (!before && now) recheck(path.parent_path());   // what makes a folder skipped can arrive after it
}

// The topmost folder removed along with `path`: the system can send a removed file in an earlier
// batch than its removed folder, and the folder alone is reported.
fs::path TreeState::removed_with(fs::path path) const {
    for (auto parent = path.parent_path();
         parent != backend_.setup.root && known_.contains(parent) && !present(parent); parent = parent.parent_path())
        path = parent;
    return path;
}

bool TreeState::known_empty(const fs::path& folder) const {
    const auto next = known_.upper_bound(folder);
    return next == known_.end() || next->parent_path() != folder;
}

// Under a skipped folder, or deeper than the depth asked for: not reported.
bool TreeState::hidden(const fs::path& path) const {
    const auto& setup = backend_.setup;
    for (auto parent = path.parent_path(); parent != setup.root && parent != parent.parent_path();
         parent = parent.parent_path())
        if (skipped_.contains(parent)) return true;
    return setup.options.depth >= 0 && depth_of(setup, path.parent_path()) > setup.options.depth;
}

void TreeState::add_tree(const fs::path& folder, bool report) {
    std::error_code error;
    for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, error);
         !error && it != fs::directory_iterator(); it.increment(error)) {
        const auto& path = it->path();
        known_.insert(path);
        if (report) backend_.collect({path, FileChangeKind::created});
        if (!real_folder(path)) continue;
        if (skipped(backend_.setup, path)) skipped_.insert(path);
        else add_tree(path, report);
    }
}

void TreeState::recheck(const fs::path& folder) {
    if (folder == backend_.setup.root || skipped_.contains(folder) || !skipped(backend_.setup, folder)) return;
    skipped_.insert(folder);
    forget_tree(folder, false);
    backend_.collect({folder, FileChangeKind::rescan});
}

void TreeState::forget_tree(const fs::path& folder, bool itself) {
    if (itself) known_.erase(folder);
    for (auto it = known_.lower_bound(folder); it != known_.end();) {
        auto relative = it->lexically_relative(folder);
        if (*it != folder && (relative.empty() || *relative.begin() == "..")) break;
        it = (*it == folder) ? std::next(it) : known_.erase(it);
    }
}

} // namespace prism::io::file_watcher_detail
