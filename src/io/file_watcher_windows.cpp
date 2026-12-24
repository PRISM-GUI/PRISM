// The Windows backend (doc/design/file-watching.md): ReadDirectoryChangesW on the root, for the
// whole tree. Its one handle is shared for delete and is the root's own: nothing inside the tree
// is held open, so the user can rename or delete any folder in it (a poll cannot promise that).
#include "file_watcher_tree.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::io::file_watcher_detail {
namespace {

namespace fs = std::filesystem;

constexpr DWORD watched = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE |
                          FILE_NOTIFY_CHANGE_LAST_WRITE;

// A path relative to the root, and whether the system says it was written or replaced.
using Event = std::pair<fs::path, bool>;

std::vector<Event> events_in(const std::byte* at) {
    std::vector<Event> events;
    for (;;) {
        const auto& info = *reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(at);
        std::wstring_view name{info.FileName, info.FileNameLength / sizeof(wchar_t)};
        bool written = info.Action == FILE_ACTION_MODIFIED || info.Action == FILE_ACTION_RENAMED_NEW_NAME;
        events.emplace_back(fs::path{name}, written);
        if (info.NextEntryOffset == 0) return events;
        at += info.NextEntryOffset;
    }
}

class DirectoryChanges final : public Backend {
public:
    explicit DirectoryChanges(Setup setup) : Backend(std::move(setup)) {}
    ~DirectoryChanges() override {
        if (root_ != INVALID_HANDLE_VALUE) {
            DWORD bytes = 0;
            if (CancelIoEx(root_, &overlapped_) || GetLastError() != ERROR_NOT_FOUND)
                GetOverlappedResult(root_, &overlapped_, &bytes, TRUE);   // the system is done with buffer_
            CloseHandle(root_);
        }
        if (overlapped_.hEvent) CloseHandle(overlapped_.hEvent);
        if (wake_) CloseHandle(wake_);
    }

    // Reading before the walk: what changes meanwhile arrives as events, and the walk's state decides.
    std::error_code open() {
        root_ = CreateFileW(setup.real_root.c_str(), FILE_LIST_DIRECTORY,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        auto refused = [] { return std::error_code{static_cast<int>(GetLastError()), std::system_category()}; };
        if (root_ == INVALID_HANDLE_VALUE) return refused();
        overlapped_.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!overlapped_.hEvent || !wake_ || !read()) return refused();
        tree_.load();
        return {};
    }

    std::size_t watched_folders() const override { return 1; }
    void wake() override { SetEvent(wake_); }

    void run() override {
        const HANDLE handles[] = {overlapped_.hEvent, wake_};
        while (!stopping) {
            const auto due = wait_time();
            const auto timeout = due ? static_cast<DWORD>(due->count()) + 1 : INFINITE;
            auto woken = WaitForMultipleObjects(reading_ ? 2 : 1, reading_ ? handles : handles + 1, FALSE, timeout);
            if (stopping) break;
            run_test_task();
            if (reading_ && woken == WAIT_OBJECT_0) take_events();
            deliver_due();
        }
    }

private:
    bool read() {
        reading_ = ReadDirectoryChangesW(root_, buffer_.data(), static_cast<DWORD>(buffer_.size() * sizeof(DWORD)),
                                         TRUE, watched, nullptr, &overlapped_, nullptr);
        return reading_;
    }

    // Copied out and read again before handling: the system writes into the buffer.
    void take_events() {
        DWORD bytes = 0;
        bool done = GetOverlappedResult(root_, &overlapped_, &bytes, FALSE);
        auto events = done && bytes ? events_in(reinterpret_cast<const std::byte*>(buffer_.data())) : std::vector<Event>{};
        ResetEvent(overlapped_.hEvent);
        // simplify: a root that went away (or a read refused) is one rescan, then silence; watch
        // again to resume.
        if (!read() || !done || bytes == 0) collect({setup.root, FileChangeKind::rescan});   // 0 bytes: too many to keep
        for (auto& [relative, written] : events) tree_.handle(setup.root / relative, written);
    }

    HANDLE root_ = INVALID_HANDLE_VALUE;
    HANDLE wake_ = nullptr;
    OVERLAPPED overlapped_{};
    bool reading_ = false;
    std::vector<DWORD> buffer_ = std::vector<DWORD>(16 * 1024);   // 64 KiB: a network share takes no more
    TreeState tree_{*this};
};

} // namespace

std::shared_ptr<Backend> make_native(const Setup& setup, std::error_code& error) {
    auto backend = std::make_shared<DirectoryChanges>(setup);
    error = backend->open();
    if (error) return nullptr;
    backend->start();
    return backend;
}

} // namespace prism::io::file_watcher_detail
