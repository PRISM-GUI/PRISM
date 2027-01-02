// The polling backend (doc/design/file-watching.md): walks the tree every interval and compares
// what it finds. The fallback where the system has no native way, and on request (tests).
#include "file_watcher_backend.hpp"

#include <condition_variable>
#include <set>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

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

struct Listed {
    fs::path name;
    Entry entry;
};

#if defined(_WIN32)
fs::file_time_type file_time(long long ticks) {   // 100 ns ticks; compared, never shown
    using Ticks = std::chrono::duration<long long, std::ratio<1, 10'000'000>>;
    return fs::file_time_type{std::chrono::duration_cast<fs::file_time_type::duration>(Ticks{ticks})};
}

Listed listed(const FILE_FULL_DIR_INFO& info, std::wstring_view name) {
    // A reparse point's tag is in EaSize (MS-FSCC 2.4.17). Links and junctions are listed, not
    // followed; a cloud placeholder folder (OneDrive) is a folder.
    bool reparse = (info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    bool link = reparse && (info.EaSize == IO_REPARSE_TAG_SYMLINK || info.EaSize == IO_REPARSE_TAG_MOUNT_POINT);
    bool folder = !link && (info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    Entry entry{folder, 0, {}};
    if (!folder) {
        entry.size = static_cast<std::uintmax_t>(info.EndOfFile.QuadPart);
        entry.time = file_time(info.LastWriteTime.QuadPart);
    }
    return {fs::path{name}, entry};
}

// std::filesystem opens a folder without FILE_SHARE_DELETE: while it is open, nobody can rename
// or delete it, or the folders it is in ("Access is denied").
bool list_folder(const fs::path& folder, std::vector<Listed>& out) {
    HANDLE handle = CreateFileW(folder.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_ACCESS_DENIED;   // not ours to read
    std::vector<std::uint64_t> buffer(8 * 1024);   // 64 KiB, aligned for the records
    bool whole = true;
    for (auto kind = FileFullDirectoryRestartInfo;; kind = FileFullDirectoryInfo) {
        if (!GetFileInformationByHandleEx(handle, kind, buffer.data(), static_cast<DWORD>(buffer.size() * 8))) {
            auto error = GetLastError();
            whole = error == ERROR_NO_MORE_FILES || error == ERROR_FILE_NOT_FOUND;
            break;
        }
        for (auto* at = reinterpret_cast<const std::byte*>(buffer.data());;) {
            const auto& info = *reinterpret_cast<const FILE_FULL_DIR_INFO*>(at);
            std::wstring_view name{info.FileName, info.FileNameLength / sizeof(wchar_t)};
            if (name != L"." && name != L"..") out.push_back(listed(info, name));
            if (info.NextEntryOffset == 0) break;
            at += info.NextEntryOffset;
        }
    }
    CloseHandle(handle);
    return whole;
}
#else
bool list_folder(const fs::path& folder, std::vector<Listed>& out) {
    std::error_code error;
    bool whole = true;
    fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, error);
    for (; !error && it != fs::directory_iterator(); it.increment(error)) {
        std::error_code unread;   // moved or removed while read; or a link to nothing, kept
        bool link = it->is_symlink(unread);
        bool sub = !link && it->is_directory(unread);
        Entry entry{sub, 0, {}};
        if (!sub) {
            entry.size = it->file_size(unread);
            entry.time = it->last_write_time(unread);
        }
        if (unread && !link) whole = false;
        else out.push_back({it->path().filename(), entry});
    }
    return whole && !error;
}
#endif

// A folder with nothing in it is listed twice: one that moves away between its opening and its first
// read looks empty, without an error, where it is read by its path (Emscripten on node, whose C
// library takes ENOENT for the end of the folder).
bool list_whole(const fs::path& folder, std::vector<Listed>& out) {
    if (!list_folder(folder, out)) return false;
    return !out.empty() || (list_folder(folder, out) && out.empty());
}

// One folder at a time, read in full and closed before its subfolders are: on Windows an open
// folder cannot be renamed. A folder that went away while listed tears the walk (part before
// the move, part after); what it did not reach would look removed, so it stops there.
// simplify: a symlinked folder is listed, not followed (no cycles); follow it when asked for.
// From the resolved root: Emscripten's NODERAWFS cannot open a symlinked folder (ENOTDIR).
Snapshot walk(const Setup& setup) {
    Snapshot snap;
    std::vector<fs::path> folders{fs::path{}};   // still to list, relative to the root
    std::vector<Listed> contents;
    while (!folders.empty() && !snap.torn) {
        auto folder = std::move(folders.back());
        folders.pop_back();
        contents.clear();
        snap.torn = !list_whole(folder.empty() ? setup.real_root : setup.real_root / folder, contents);
        for (auto& [name, entry] : contents) {
            auto inner = folder / name;
            auto path = setup.root / inner;
            bool skip = entry.folder && skipped(setup, path);   // listed (it can appear and go), not looked into
            if (skip) snap.skipped.insert(path);
            else if (entry.folder) folders.push_back(inner);
            snap.entries.emplace(path, entry);
        }
    }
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
        std::lock_guard lock(scan_mutex_);
        cv_.notify_all();
    }

    void run() override {
        auto next_scan = std::chrono::steady_clock::now() + interval_;
        while (!stopping) {
            {
                std::unique_lock lock(scan_mutex_);
                const auto due = wait_time();
                const auto until = due ? std::min(next_scan, std::chrono::steady_clock::now() + *due) : next_scan;
                cv_.wait_until(lock, until, [&] { return stopping.load() || has_test_task(); });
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
        if (now.torn) return;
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
    std::mutex scan_mutex_;
    std::condition_variable cv_;
};

} // namespace

std::shared_ptr<Backend> make_polling(Setup setup, std::chrono::milliseconds interval) {
    auto backend = std::make_shared<Polling>(std::move(setup), interval);
    backend->start();
    return backend;
}

} // namespace prism::io::file_watcher_detail
