// io::Pty: a real program in a pseudo terminal. Linux and macOS.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/io/pty.hpp>

#include <array>
#include <chrono>
#include <csignal>
#include <future>
#include <string>
#include <thread>

#include <unistd.h>

using prism::io::Pty;
using prism::io::PtyOptions;

namespace {
Pty started(PtyOptions options) {
    auto pty = Pty::start(options);
    REQUIRE_MESSAGE(pty, (pty ? "" : pty.error().message()));
    return std::move(*pty);
}

PtyOptions shell(std::string script) { return {.command = {"sh", "-c", std::move(script)}, .folder = {}, .environment = {}}; }

std::string read_until(Pty& pty, std::string_view stop) {
    std::string out;
    std::array<std::byte, 4096> chunk;
    while (stop.empty() || !out.contains(stop)) {
        const auto got = pty.read_some(chunk);
        if (!got || *got == 0) break;
        out.append(reinterpret_cast<const char*>(chunk.data()), *got);
    }
    return out;
}

std::string read_all(Pty& pty) { return read_until(pty, {}); }

template <typename Condition>
bool soon(Condition holds) {
    for (int i = 0; i < 500; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(10)))
        if (holds()) return true;
    return false;
}

// Again until it holds: dash drops a Ctrl+C that comes while it starts a command.
template <typename Condition>
bool interrupted(Pty& pty, Condition holds) {
    return soon([&] {
        (void)pty.write(prism::io::as_bytes("\x03"));
        return holds();
    });
}
} // namespace

TEST_CASE("a program runs in a terminal of the size asked, in its folder and environment") {
    auto options = shell("test -t 0 && test -t 1 && stty size; pwd; echo $WHAT");
    options.folder = "/";
    options.environment = {{"WHAT", "this one"}};
    options.columns = 101;
    options.rows = 33;
    auto pty = started(options);
    CHECK(read_all(pty) == "33 101\r\n/\r\nthis one\r\n");
    CHECK(soon([&] { return pty.exit_code() == 0; }));
}

TEST_CASE("its exit code, or the signal that ended it") {
    auto failed = started(shell("exit 3"));
    read_all(failed);
    CHECK(soon([&] { return failed.exit_code() == 3; }));
    auto killed = started(shell("kill -TERM $$"));
    read_all(killed);
    CHECK(soon([&] { return killed.exit_code() == 128 + SIGTERM; }));
}

TEST_CASE("a program that is not there, or a folder, says why") {
    CHECK(Pty::start({.command = {"no-such-program-here"}, .folder = {}, .environment = {}}).error() == std::errc::no_such_file_or_directory);
    CHECK(Pty::start({.command = {"/etc/passwd"}, .folder = {}, .environment = {}}).error() == std::errc::permission_denied);
    CHECK(Pty::start({.command = {"sh"}, .folder = "/no/such/folder", .environment = {}}).error() == std::errc::no_such_file_or_directory);
    CHECK(Pty::start({}).error() == std::errc::invalid_argument);
}

// The pipe that reports a failure is made before the terminal: with the app's standard files closed
// it is fd 2 or lower, and the child's copies of the terminal would take it away from the report.
TEST_CASE("the folder's refusal reaches us, though the app has its standard files closed") {
    const std::array<int, 3> kept{::dup(0), ::dup(1), ::dup(2)};
    for (const int fd : {0, 1, 2}) ::close(fd);
    const auto refused = Pty::start({.command = {"sh"}, .folder = "/no/such/folder", .environment = {}});
    ::dup2(kept[0], 0);
    ::dup2(kept[1], 1);
    ::dup2(kept[2], 2);
    for (const int fd : kept) ::close(fd);
    REQUIRE_FALSE(refused);
    CHECK(refused.error() == std::errc::no_such_file_or_directory);
}

TEST_CASE("what is written is typed, and Ctrl+C interrupts") {
    auto pty = started(shell("read line; echo got $line; sleep 20"));
    REQUIRE(pty.write(prism::io::as_bytes("hello\r")));
    CHECK(read_until(pty, "got hello\r\n").contains("got hello"));
    const auto reading = std::async(std::launch::async, [&] { read_all(pty); });   // macOS lets no program go before its output is read
    REQUIRE(interrupted(pty, [&] { return pty.exit_code().has_value(); }));
    CHECK(*pty.exit_code() != 0);
}

TEST_CASE("a new size reaches the program") {
    auto pty = started(shell("trap 'stty size; exit' WINCH; echo ready; while :; do sleep 0.05; done"));
    read_until(pty, "ready");
    pty.resize(77, 22);
    CHECK(read_all(pty).contains("22 77"));
}

TEST_CASE("a shell is busy while a command runs in it") {
    auto pty = started({.command = {"sh", "-i"}, .folder = {}, .environment = {{"PS1", "ready> "}, {"ENV", ""}}});
    read_until(pty, "ready> ");
    CHECK_FALSE(pty.busy());
    REQUIRE(pty.write(prism::io::as_bytes("sleep 100\r")));
    CHECK(soon([&] { return pty.busy(); }));
    CHECK(interrupted(pty, [&] { return !pty.busy(); }));
}

TEST_CASE("reading ends with the program, though what it left running holds the terminal") {
    auto pty = started(shell("(trap '' HUP; sleep 20) & echo done"));
    const auto start = std::chrono::steady_clock::now();
    CHECK(read_all(pty) == "done\r\n");
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
}

TEST_CASE("close wakes a reader and a writer, and ends a program that ignores the hang-up") {
    const auto start = std::chrono::steady_clock::now();
    {
        auto pty = started(shell("trap '' HUP; stty raw -echo; echo ready; while :; do sleep 1; done"));
        read_until(pty, "ready");
        std::thread reader{[&] { read_all(pty); }};
        std::thread writer{[&] { (void)pty.write(prism::io::as_bytes(std::string(10'000'000, 'x'))); }};   // nobody reads it
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        pty.close();
        reader.join();
        writer.join();
    }
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
}

TEST_CASE("the program gets none of the app's open files") {
    const int leaked = ::dup(1);
    auto pty = started(shell("ls /dev/fd/ | sort -n | tr '\\n' ' '; test -e /dev/fd/" + std::to_string(leaked) + " || echo none"));
    CHECK(read_all(pty).contains("none"));
    ::close(leaked);
}

// macOS: a program that ends waits until what it printed was read, or our end is closed.
TEST_CASE("a program still printing, that nobody reads any more, ends with its terminal") {
    const auto start = std::chrono::steady_clock::now();
    {
        auto pty = started({.command = {"yes"}, .folder = {}, .environment = {}});
        read_until(pty, "y");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));   // it fills the terminal
    }
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
}
