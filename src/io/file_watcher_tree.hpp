#pragma once

// What a backend watching a whole tree through one handle (FSEvents, ReadDirectoryChangesW) knows
// of it. Such a system says something happened at a path and folds several changes into one, so
// what the path is now decides what is reported. Runs on the backend's thread only.
#include "file_watcher_backend.hpp"

#include <filesystem>
#include <set>

namespace prism::io::file_watcher_detail {

class TreeState {
public:
    explicit TreeState(Backend& backend) : backend_(backend) {}

    void load();   // what is there at the start, not reported
    // `written`: the system says the file at `path` was written, or replaced by a rename (an
    // editor's save).
    void handle(const std::filesystem::path& path, bool written);
    const std::set<std::filesystem::path>& skipped_folders() const { return skipped_; }

private:
    std::filesystem::path removed_with(std::filesystem::path path) const;
    bool known_empty(const std::filesystem::path& folder) const;
    bool hidden(const std::filesystem::path& path) const;
    void add_tree(const std::filesystem::path& folder, bool report);
    void recheck(const std::filesystem::path& folder);
    void forget_tree(const std::filesystem::path& folder, bool itself = true);

    Backend& backend_;
    std::set<std::filesystem::path> known_;     // what is there now, under folders not skipped
    std::set<std::filesystem::path> skipped_;   // skipped folders found
};

} // namespace prism::io::file_watcher_detail
