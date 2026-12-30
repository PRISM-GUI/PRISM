// io::FileWatcher (doc/design/file-watching.md): a tree watched in batches, skipped folders
// never watched. Each case runs on every backend this system has.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/io/file_watcher.hpp>

#include "../src/io/file_watcher_backend.hpp"
#ifdef __linux__
#include "../src/io/file_watcher_tree.hpp"   // built into the test here; elsewhere it is libprism's own
#include <sys/resource.h>
#endif

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
namespace fs = std::filesystem;
using prism::io::FileChange;
using prism::io::FileChangeKind;
using prism::io::FileWatcher;
using prism::io::WatchOptions;

namespace {

// A temporary folder, removed with what it holds.
struct Tree {
    fs::path root;
    Tree() {
        std::random_device rd;
        root = fs::temp_directory_path() / ("prism-watch-" + std::to_string(rd()));
        fs::create_directories(root);
        root = fs::canonical(root);
    }
    ~Tree() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    fs::path write(const std::string& relative, const std::string& text = "x") const {
        auto path = root / relative;
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
        return path;
    }
};

// What a watcher reported, waited for from the test thread.
struct Collected {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<FileChange> all;
    int batches = 0;

    auto sink() {
        return [this](std::vector<FileChange> batch) {
            std::lock_guard lock(mutex);
            all.insert(all.end(), batch.begin(), batch.end());
            ++batches;
            changed.notify_all();
        };
    }
    bool has(const fs::path& path, FileChangeKind kind) {
        return std::ranges::contains(all, FileChange{path, kind});
    }
    bool wait_for(const fs::path& path, FileChangeKind kind, std::chrono::milliseconds limit = 3s) {
        std::unique_lock lock(mutex);
        return changed.wait_for(lock, limit, [&] { return has(path, kind); });
    }
    std::vector<FileChange> about(const fs::path& path) {
        std::lock_guard lock(mutex);
        std::vector<FileChange> found;
        for (auto& c : all)
            if (c.path == path) found.push_back(c);
        return found;
    }
    void clear() {
        std::lock_guard lock(mutex);
        all.clear();
    }
    // Every report so far, one per line, to show with a failed check.
    std::string log() {
        constexpr const char* kinds[] = {"created", "modified", "removed", "rescan"};
        std::lock_guard lock(mutex);
        std::string out;
        for (auto& c : all) out += std::string{kinds[static_cast<int>(c.kind)]} + " " + c.path.string() + "\n";
        return out;
    }
};

// The backends to run each case on: polling everywhere, plus the system's own where it has one.
std::vector<std::optional<std::chrono::milliseconds>> backends() {
    std::vector<std::optional<std::chrono::milliseconds>> found{20ms};
#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
    found.push_back(std::nullopt);
#endif
    return found;
}

WatchOptions options_for(std::optional<std::chrono::milliseconds> poll) {
    WatchOptions options;
    options.batch = 30ms;
    options.poll = poll;
    return options;
}

// Long enough for any backend to have looked twice.
void settle() { std::this_thread::sleep_for(300ms); }

// Windows refuses to rename a folder while anything inside it is open, whatever its sharing: a
// poll reading moving/42 holds moving in place for that moment. Try again, as a user would.
void move_folder(const fs::path& from, const fs::path& to) {
    std::error_code error;
    for (auto until = std::chrono::steady_clock::now() + 1s;;) {
        fs::rename(from, to, error);
        if (error != std::errc::permission_denied || std::chrono::steady_clock::now() > until) break;
        std::this_thread::yield();
    }
    if (error) throw fs::filesystem_error("rename", from, to, error);
}

} // namespace

TEST_CASE("a created file is reported once as created") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree;
        Collected got;
        auto watcher = FileWatcher::watch(tree.root, options_for(poll), got.sink());
        REQUIRE(watcher);
        settle();
        auto file = tree.write("a.txt");
        CHECK(got.wait_for(file, FileChangeKind::created));
        settle();
        CHECK(got.about(file).size() == 1);
    }
}

TEST_CASE("a modified file is modified; many writes in a batch are one change") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree;
        auto file = tree.write("a.txt");
        Collected got;
        auto options = options_for(poll);
        options.batch = 400ms;   // every write below falls in one batch
        auto watcher = FileWatcher::watch(tree.root, options, got.sink());
        REQUIRE(watcher);
        settle();
        {
            std::ofstream out(file, std::ios::app);
            for (int i = 0; i < 50; ++i) out << "line\n" << std::flush;
        }
        CHECK(got.wait_for(file, FileChangeKind::modified));
        settle();
        CHECK(got.about(file).size() == 1);
    }
}

TEST_CASE("a removed file is removed; a renamed one is removed and created") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree;
        auto gone = tree.write("gone.txt");
        auto old_name = tree.write("old.txt");
        Collected got;
        auto watcher = FileWatcher::watch(tree.root, options_for(poll), got.sink());
        REQUIRE(watcher);
        settle();
        fs::remove(gone);
        fs::rename(old_name, tree.root / "new.txt");
        CHECK(got.wait_for(gone, FileChangeKind::removed));
        CHECK(got.wait_for(old_name, FileChangeKind::removed));
        CHECK(got.wait_for(tree.root / "new.txt", FileChangeKind::created));
    }
}

TEST_CASE("a new folder with files reports itself and its files") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree;
        Collected got;
        auto watcher = FileWatcher::watch(tree.root, options_for(poll), got.sink());
        REQUIRE(watcher);
        settle();
        auto file = tree.write("a/b/c/f.txt");   // as mkdir -p and a write, at once
        CHECK(got.wait_for(tree.root / "a", FileChangeKind::created));
        CHECK(got.wait_for(tree.root / "a/b", FileChangeKind::created));
        CHECK(got.wait_for(tree.root / "a/b/c", FileChangeKind::created));
        CHECK(got.wait_for(file, FileChangeKind::created));
        // and the new folders are watched from now on
        got.clear();
        auto later = tree.write("a/b/c/later.txt");
        CHECK(got.wait_for(later, FileChangeKind::created));
    }
}

TEST_CASE("a removed folder reports itself only") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree;
        tree.write("d/e/f.txt");
        Collected got;
        auto watcher = FileWatcher::watch(tree.root, options_for(poll), got.sink());
        REQUIRE(watcher);
        settle();
        // Moved out whole, not remove_all: that deletes the file first, and on Windows or a busy
        // macOS runner slowly enough that the watcher rightly sees the file go before its folder.
        auto gone = tree.root.parent_path() / (tree.root.filename().string() + "-gone");
        move_folder(tree.root / "d", gone);
        CHECK(got.wait_for(tree.root / "d", FileChangeKind::removed));
        settle();
        INFO(got.log());
        CHECK(got.about(tree.root / "d/e/f.txt").empty());
        CHECK(got.about(tree.root / "d/e").empty());
        fs::remove_all(gone);
    }
}

// A walk that crosses a move sees the folder without what it holds. A move every few
// milliseconds, so that many walks cross one.
TEST_CASE("a poll racing a folder moved out and back never sees half a tree") {
    Tree tree;
    for (int i = 0; i < 20; ++i) tree.write("still/" + std::to_string(i) + ".txt");
    for (int i = 0; i < 200; ++i) tree.write("moving/" + std::to_string(i) + "/f.txt");   // a long walk
    Collected got;
    auto watcher = FileWatcher::watch(tree.root, options_for(1ms), got.sink());
    REQUIRE(watcher);
    settle();
    auto away = tree.root.parent_path() / (tree.root.filename().string() + "-away");
    for (auto until = std::chrono::steady_clock::now() + 1500ms; std::chrono::steady_clock::now() < until;) {
        move_folder(tree.root / "moving", away);
        std::this_thread::sleep_for(3ms);
        move_folder(away, tree.root / "moving");
        std::this_thread::sleep_for(3ms);
    }
    settle();
    const auto log = got.log();
    INFO(log);
    std::lock_guard lock(got.mutex);
    auto moving = tree.root / "moving";
    auto expected = [&](const FileChange& c) {
        return c.path == moving || (c.kind == FileChangeKind::created && c.path.string().starts_with(moving.string()));
    };
    CHECK(std::ranges::all_of(got.all, expected));
}

// A poll that cannot read a folder holds a walk that did not reach what is inside it: those paths
// still exist, so nothing is reported for them.
TEST_CASE("a folder a poll cannot read does not lose what it holds") {
    Tree tree;
    auto file = tree.write("d/f.txt");
    Collected got;
    auto watcher = FileWatcher::watch(tree.root, options_for(20ms), got.sink());
    REQUIRE(watcher);
    settle();
    const auto folder = tree.root / "d";
    fs::permissions(folder, fs::perms::owner_read, fs::perm_options::replace);   // listed, not searched
    std::error_code stat_error;
    const bool searched = fs::exists(file, stat_error) && !stat_error;   // root reads it anyway
    settle();
    fs::permissions(folder, fs::perms::owner_all, fs::perm_options::replace);
    settle();
    INFO(got.log());
    if (!searched) CHECK(got.about(file).empty());
    got.clear();
    auto later = tree.write("d/later.txt");
    CHECK(got.wait_for(later, FileChangeKind::created));
}

TEST_CASE("a skipped folder is never reported, the root is never asked about") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree;
        tree.write("build/old.o");
        Collected got;
        std::vector<fs::path> asked;
        std::mutex asked_mutex;
        auto options = options_for(poll);
        options.skip = [&](const fs::path& folder) {
            std::lock_guard lock(asked_mutex);
            asked.push_back(folder);
            return folder.filename() == "build";
        };
        auto watcher = FileWatcher::watch(tree.root, options, got.sink());
        REQUIRE(watcher);
        settle();
        tree.write("build/new.o");
        auto kept = tree.write("src.c");
        CHECK(got.wait_for(kept, FileChangeKind::created));
        settle();
        CHECK(got.about(tree.root / "build/new.o").empty());
        std::lock_guard lock(asked_mutex);
        CHECK_FALSE(std::ranges::contains(asked, tree.root));
    }
}

TEST_CASE("depth 0 watches the folder's entries, not its subfolders") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree;
        fs::create_directories(tree.root / "sub");
        Collected got;
        auto options = options_for(poll);
        options.depth = 0;
        auto watcher = FileWatcher::watch(tree.root, options, got.sink());
        REQUIRE(watcher);
        settle();
        tree.write("sub/deep.txt");
        auto top = tree.write("top.txt");
        CHECK(got.wait_for(top, FileChangeKind::created));
        settle();
        CHECK(got.about(tree.root / "sub/deep.txt").empty());
    }
}

TEST_CASE("a missing root, or a file as root, is not a directory") {
    for (auto poll : backends()) {
        Tree tree;
        auto file = tree.write("f.txt");
        Collected got;
        auto missing = FileWatcher::watch(tree.root / "nope", options_for(poll), got.sink());
        REQUIRE_FALSE(missing);
        CHECK(missing.error() == std::make_error_code(std::errc::not_a_directory));
        auto not_folder = FileWatcher::watch(file, options_for(poll), got.sink());
        REQUIRE_FALSE(not_folder);
        CHECK(not_folder.error() == std::make_error_code(std::errc::not_a_directory));
    }
}

TEST_CASE("stop returns quickly, and nothing arrives after it") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree;
        Collected got;
        auto watcher = FileWatcher::watch(tree.root, options_for(poll), got.sink());
        REQUIRE(watcher);
        settle();
        auto start = std::chrono::steady_clock::now();
        watcher->stop();
        CHECK(std::chrono::steady_clock::now() - start < 1s);
        tree.write("late.txt");
        settle();
        CHECK(got.about(tree.root / "late.txt").empty());
    }
}

TEST_CASE("the watcher may be destroyed from its own callback") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree;
        std::optional<FileWatcher> watcher;
        std::mutex mutex;
        std::condition_variable done_cv;
        bool done = false;
        auto made = FileWatcher::watch(tree.root, options_for(poll), [&](std::vector<FileChange>) {
            std::lock_guard lock(mutex);
            watcher.reset();   // stops it, on its own thread: must not join itself
            done = true;
            done_cv.notify_all();
        });
        REQUIRE(made);
        {
            std::lock_guard lock(mutex);
            watcher.emplace(std::move(*made));
        }
        settle();
        tree.write("trigger.txt");
        std::unique_lock lock(mutex);
        CHECK(done_cv.wait_for(lock, 3s, [&] { return done; }));
        CHECK_FALSE(watcher.has_value());
    }
}

TEST_CASE("a batch merges the changes of one path") {
    using K = FileChangeKind;
    auto merged = [](std::vector<FileChange> in) {
        prism::io::file_watcher_detail::Batcher batcher;
        for (auto& c : in) batcher.add(std::move(c));
        return batcher.take();
    };
    fs::path a{"/a"}, b{"/b"};
    CHECK(merged({{a, K::created}, {a, K::modified}}) == std::vector<FileChange>{{a, K::created}});
    // who listed the folder in between has it: told that it is gone
    CHECK(merged({{a, K::created}, {a, K::removed}}) == std::vector<FileChange>{{a, K::removed}});
    CHECK(merged({{a, K::created}, {a, K::removed}, {a, K::created}}) == std::vector<FileChange>{{a, K::created}});
    CHECK(merged({{a, K::removed}, {a, K::created}}) == std::vector<FileChange>{{a, K::modified}});
    CHECK(merged({{a, K::modified}, {a, K::modified}}) == std::vector<FileChange>{{a, K::modified}});
    CHECK(merged({{b, K::modified}, {a, K::created}, {b, K::removed}}) ==
          std::vector<FileChange>{{b, K::removed}, {a, K::created}});   // first appearance order
    CHECK(merged({{a, K::modified}, {a, K::rescan}}) == std::vector<FileChange>{{a, K::rescan}});
    // a removed folder stands for what was under it (rm -rf reports the files first)
    CHECK(merged({{fs::path{"/d/e/f"}, K::removed}, {fs::path{"/d/e"}, K::removed}, {fs::path{"/d"}, K::removed},
                  {fs::path{"/dx"}, K::removed}}) ==
          std::vector<FileChange>{{fs::path{"/d"}, K::removed}, {fs::path{"/dx"}, K::removed}});
    prism::io::file_watcher_detail::Batcher empty;
    CHECK(empty.take().empty());
}

TEST_CASE("a skipped folder that appears is reported, not watched; so is a subfolder past the depth") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree;
        Collected got;
        auto options = options_for(poll);
        options.skip = [](const fs::path& folder) { return folder.filename() == "build"; };
        options.depth = 0;
        auto watcher = FileWatcher::watch(tree.root, options, got.sink());
        REQUIRE(watcher);
        settle();
        fs::create_directories(tree.root / "build");
        fs::create_directories(tree.root / "sub");
        CHECK(got.wait_for(tree.root / "build", FileChangeKind::created));
        CHECK(got.wait_for(tree.root / "sub", FileChangeKind::created));
        tree.write("build/x.o");
        tree.write("sub/y.txt");
        settle();
        CHECK(got.about(tree.root / "build/x.o").empty());
        CHECK(got.about(tree.root / "sub/y.txt").empty());
    }
}

TEST_CASE("a file replaced by a rename, as an editor saves, is modified") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree;
        auto file = tree.write("a.txt", "old");
        Collected got;
        auto watcher = FileWatcher::watch(tree.root, options_for(poll), got.sink());
        REQUIRE(watcher);
        settle();
        auto temp = tree.write(".a.txt.swp", "new text");
        fs::rename(temp, file);
        CHECK(got.wait_for(file, FileChangeKind::modified));
        CHECK_FALSE(got.has(file, FileChangeKind::created));
    }
}

TEST_CASE("paths are under the root as given, not its resolved form") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree;
        fs::create_directories(tree.root / "real");
        std::error_code no_links;   // Windows without developer mode or the privilege
        fs::create_directory_symlink(tree.root / "real", tree.root / "link", no_links);
        if (no_links) {
            MESSAGE("no symbolic links here: " << no_links.message());
            return;
        }
        Collected got;
        auto watcher = FileWatcher::watch(tree.root / "link", options_for(poll), got.sink());
        REQUIRE(watcher);
        settle();
        tree.write("real/a.txt");
        CHECK(got.wait_for(tree.root / "link/a.txt", FileChangeKind::created));
    }
}

TEST_CASE("a batch of fifty thousand paths is quick") {
    prism::io::file_watcher_detail::Batcher batcher;
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 50000; ++i) batcher.add({fs::path("/w/node_modules") / std::to_string(i), FileChangeKind::removed});
    batcher.add({fs::path("/w/node_modules"), FileChangeKind::removed});
    auto batch = batcher.take();
    CHECK(std::chrono::steady_clock::now() - start < 10s);   // the quadratic scan took about a minute; wasm in CI is slow
    CHECK(batch == std::vector<FileChange>{{fs::path("/w/node_modules"), FileChangeKind::removed}});
}

#if !defined(__linux__) && !defined(__APPLE__) && !defined(_WIN32)
TEST_CASE("without a native way, watching polls") {
    Tree tree;
    Collected got;
    auto watcher = FileWatcher::watch(tree.root, WatchOptions{}, got.sink());   // no `poll` asked for
    REQUIRE(watcher);
    std::this_thread::sleep_for(1200ms);
    auto file = tree.write("a.txt");
    CHECK(got.wait_for(file, FileChangeKind::created, 5s));
}
#endif

#ifdef __linux__
// inotify only: a watch per folder, so what is skipped must cost nothing.

TEST_CASE("skipped folders cost no watch") {
    Tree tree;
    fs::create_directories(tree.root / "src");
    for (int i = 0; i < 100; ++i) fs::create_directories(tree.root / "build" / std::to_string(i));
    Collected got;
    auto options = options_for(std::nullopt);
    options.skip = [](const fs::path& folder) { return folder.filename() == "build"; };
    auto watcher = FileWatcher::watch(tree.root, options, got.sink());
    REQUIRE(watcher);
    CHECK(watcher->watched_folders() == 2);   // the root and src
}

TEST_CASE("a folder that becomes skipped stops being watched") {
    Tree tree;
    Collected got;
    auto options = options_for(std::nullopt);
    options.skip = [](const fs::path& folder) { return fs::is_directory(folder / "meson-info"); };
    auto watcher = FileWatcher::watch(tree.root, options, got.sink());
    REQUIRE(watcher);
    fs::create_directories(tree.root / "sub");
    CHECK(got.wait_for(tree.root / "sub", FileChangeKind::created));
    CHECK(watcher->watched_folders() == 2);
    fs::create_directories(tree.root / "sub/meson-info");   // as meson setup does
    CHECK(got.wait_for(tree.root / "sub", FileChangeKind::rescan));
    CHECK(watcher->watched_folders() == 1);
    got.clear();
    tree.write("sub/out.o");
    settle();
    CHECK(got.about(tree.root / "sub/out.o").empty());
}

TEST_CASE("removing a tree drops its watches") {
    Tree tree;
    fs::create_directories(tree.root / "d/e/f");
    Collected got;
    auto watcher = FileWatcher::watch(tree.root, options_for(std::nullopt), got.sink());
    REQUIRE(watcher);
    CHECK(watcher->watched_folders() == 4);
    fs::remove_all(tree.root / "d");
    CHECK(got.wait_for(tree.root / "d", FileChangeKind::removed));
    settle();
    CHECK(watcher->watched_folders() == 1);
}

TEST_CASE("an overflow is a rescan of the root, and folders made meanwhile are watched") {
    Tree tree;
    Collected got;
    auto watcher = FileWatcher::watch(tree.root, options_for(std::nullopt), got.sink());
    REQUIRE(watcher);
    // the events of making `late/` are lost, as in a real queue overflow
    prism::io::file_watcher_testing::lose_events(*watcher, [&] { fs::create_directories(tree.root / "late/deeper"); });
    CHECK(got.wait_for(tree.root, FileChangeKind::rescan));
    CHECK(watcher->watched_folders() == 3);
    auto file = tree.write("late/deeper/f.txt");
    CHECK(got.wait_for(file, FileChangeKind::created));
}

TEST_CASE("a non-ASCII name is reported exactly") {
    Tree tree;
    Collected got;
    auto watcher = FileWatcher::watch(tree.root, options_for(std::nullopt), got.sink());
    REQUIRE(watcher);
    auto file = tree.write("\xc3\xa9\xe6\xbc\xa2.txt");
    CHECK(got.wait_for(file, FileChangeKind::created));
}
#endif

TEST_CASE("a folder moved onto an empty one reports what it brings, and is watched") {
    for (auto poll : backends()) {
        CAPTURE(poll.has_value());
        Tree tree, other;
        fs::create_directories(tree.root / "into");
        other.write("from/deep/a.txt");
        Collected got;
        auto watcher = FileWatcher::watch(tree.root, options_for(poll), got.sink());
        REQUIRE(watcher);
        settle();
        const auto folders = watcher->watched_folders();
#ifdef _WIN32
        fs::remove(tree.root / "into");   // Windows moves no folder onto another
#endif
        move_folder(other.root / "from", tree.root / "into");
        CHECK(got.wait_for(tree.root / "into/deep/a.txt", FileChangeKind::created));
        settle();
        got.clear();
        auto later = tree.write("into/deep/b.txt");
        CHECK(got.wait_for(later, FileChangeKind::created));
        if (folders > 1) CHECK(watcher->watched_folders() == 3);
        fs::remove_all(tree.root / "into");
        CHECK(got.wait_for(tree.root / "into", FileChangeKind::removed));
        settle();
        CHECK(watcher->watched_folders() == 1);
    }
}

#ifdef __linux__
// What the macOS and Windows backends know of the tree, asked here without their system.
struct ToldTree {
    struct Told : prism::io::file_watcher_detail::Backend {
        using Backend::Backend;
        std::size_t watched_folders() const override { return 1; }
        void run() override {}
    };
    static WatchOptions at_once() {
        WatchOptions options;
        options.batch = 0ms;
        return options;
    }

    Tree tree;
    std::vector<FileChange> got;
    Told backend{{tree.root, tree.root, at_once(), [this](std::vector<FileChange> batch) { got = std::move(batch); }}};
    prism::io::file_watcher_detail::TreeState state{backend};

    std::vector<FileChange> told(const std::vector<fs::path>& paths) {
        got.clear();
        for (const auto& path : paths) state.handle(path, false);
        backend.deliver_due();
        return got;
    }
};

TEST_CASE("one-handle backends: a folder moved onto a known empty one is read") {
    ToldTree told;
    const auto& root = told.tree.root;
    Tree other;
    fs::create_directories(root / "into");
    fs::create_directories(root / "into-too");
    other.write("from/deep/a.txt");
    told.state.load();
    fs::rename(other.root / "from", root / "into");
    CHECK(told.told({root / "into"}) == std::vector<FileChange>{{root / "into/deep", FileChangeKind::created},
                                                                {root / "into/deep/a.txt", FileChangeKind::created}});
    CHECK(told.told({root / "into"}).empty());
}

TEST_CASE("one-handle backends: what came and went before it was looked at is removed") {
    ToldTree told;
    const auto& root = told.tree.root;
    told.tree.write("kept/a.txt");
    told.state.load();
    CHECK(told.told({root / "brief.txt", root / "kept/brief"}) ==
          std::vector<FileChange>{{root / "brief.txt", FileChangeKind::removed},
                                  {root / "kept/brief", FileChangeKind::removed}});
    CHECK(told.told({root / "gone", root / "gone/deep", root / "gone/deep/a.txt"}) ==
          std::vector<FileChange>{{root / "gone", FileChangeKind::removed}});
}

TEST_CASE("one-handle backends: a removed folder is reported alone, whatever the order of its files") {
    ToldTree told;
    const auto& root = told.tree.root;
    told.tree.write("folder/a.txt");
    told.tree.write("folder/b.txt");
    told.state.load();
    fs::remove_all(root / "folder");
    const std::vector<FileChange> alone{{root / "folder", FileChangeKind::removed}};
    CHECK(told.told({root / "folder/a.txt", root / "folder/b.txt", root / "folder"}) == alone);
    CHECK(told.told({root / "folder/b.txt"}).empty());
}
#endif

#ifdef __linux__
TEST_CASE("an idle watcher does not wake up") {
    Tree tree;
    Collected got;
    std::vector<FileWatcher> watchers;
    for (int i = 0; i < 20; ++i) watchers.push_back(*FileWatcher::watch(tree.root, options_for(std::nullopt), got.sink()));
    const auto wakes = [] {
        rusage use{};
        ::getrusage(RUSAGE_SELF, &use);
        return use.ru_nvcsw;
    };
    settle();
    const auto before = wakes();
    std::this_thread::sleep_for(500ms);
    CHECK(wakes() - before < 20);   // one each 30 ms would be 300
}
#endif
