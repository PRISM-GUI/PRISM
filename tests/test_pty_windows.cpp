// io::Pty on Windows: real programs in a pseudo console. The program is often this one, started
// again with a word that says what to do: what a console shows is not what was printed (it places
// words with escape codes), so what a program was given comes back in a file.
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include <prism/io/pty.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using prism::io::Pty;
using prism::io::PtyOptions;
using namespace std::chrono_literals;

namespace {

// ---- the program started -------------------------------------------------------------------------

std::string utf8(std::wstring_view text) {
    const auto bytes = fs::path{text}.u8string();
    return {bytes.begin(), bytes.end()};
}

std::vector<std::wstring> own_arguments() {
    int count = 0;
    wchar_t** const words = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::wstring> out(words, words + count);
    LocalFree(words);
    return out;
}

void print(std::wstring_view text) {
    DWORD written = 0;
    WriteConsoleW(GetStdHandle(STD_OUTPUT_HANDLE), text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

std::wstring read_line() {
    std::array<wchar_t, 200> line{};
    DWORD count = 0;
    ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), line.data(), static_cast<DWORD>(line.size()), &count, nullptr);
    std::wstring_view read{line.data(), count};
    return std::wstring{read.substr(0, read.find_first_of(L"\r\n"))};
}

COORD window_size() {
    CONSOLE_SCREEN_BUFFER_INFO info{};
    GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info);
    return {static_cast<SHORT>(info.srWindow.Right - info.srWindow.Left + 1), static_cast<SHORT>(info.srWindow.Bottom - info.srWindow.Top + 1)};
}

BOOL WINAPI stay(DWORD) {
    Sleep(INFINITE);
    return TRUE;
}

void write_file(const fs::path& path, std::string_view text) {
    const fs::path unfinished = path.native() + L".part";
    std::ofstream{unfinished, std::ios::binary} << text;
    fs::rename(unfinished, path);
}

DWORD start_stubborn() {
    const auto line = L"\"" + own_arguments()[0] + L"\" --stubborn";
    std::wstring writable = line;
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    CreateProcessW(nullptr, writable.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process);
    return process.dwProcessId;
}

int act(const std::vector<std::wstring>& words) {
    const auto& what = words[1];
    if (what == L"--arguments") {
        std::string all;
        for (std::size_t i = 3; i < words.size(); ++i) all += utf8(words[i]) + "\n";
        write_file(words[2], all);
    } else if (what == L"--answer") {
        print(L"\u00e9t\u00e9-\u20ac");
        write_file(words[2], utf8(read_line()));
    } else if (what == L"--size") {
        const auto written = [&](int n) { return fs::path{words[2] + std::to_wstring(n)}; };
        COORD last = window_size();
        write_file(written(1), std::to_string(last.X) + "x" + std::to_string(last.Y));
        for (int i = 0; i < 500 && window_size().X == last.X; ++i) Sleep(20);
        Sleep(100);
        last = window_size();
        write_file(written(2), std::to_string(last.X) + "x" + std::to_string(last.Y));
    } else if (what == L"--wait") {
        print(L"waiting");
        Sleep(60'000);
    } else if (what == L"--stubborn") {
        SetConsoleCtrlHandler(stay, TRUE);
        print(L"stubborn");
        Sleep(60'000);
    } else if (what == L"--tree") {
        SetConsoleCtrlHandler(stay, TRUE);
        write_file(words[2], std::to_string(start_stubborn()));
        Sleep(60'000);
    }
    return 0;
}

// ---- the tests' side -----------------------------------------------------------------------------

std::string self() { return utf8(own_arguments()[0]); }

struct Folder {
    fs::path path = fs::temp_directory_path() / (L"prism pty \u00e9 " + std::to_wstring(GetCurrentProcessId()));
    Folder() { fs::create_directories(path); }
    ~Folder() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    [[nodiscard]] std::string file(const char* name) const { return utf8((path / name).native()); }
};

Pty started(PtyOptions options) {
    auto pty = Pty::start(options);
    REQUIRE_MESSAGE(pty, (pty ? "" : pty.error().message()));
    return std::move(*pty);
}

PtyOptions program(std::vector<std::string> command) { return {.command = std::move(command), .folder = {}, .environment = {}}; }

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
    for (int i = 0; i < 1000; ++i, std::this_thread::sleep_for(10ms))
        if (holds()) return true;
    return false;
}

std::string content(const fs::path& path) {
    if (!soon([&] { return fs::exists(path); })) return "(no file)";
    std::ifstream file{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{file}, {}};
}

// Reads on another thread until the program ends: a console holds up a program nobody reads.
struct Reader {
    std::string text;
    std::thread thread;
    explicit Reader(Pty& pty) : thread{[this, &pty] { text = read_all(pty); }} {}
    ~Reader() { if (thread.joinable()) thread.join(); }
};

bool ended(DWORD process) {
    const HANDLE opened = OpenProcess(SYNCHRONIZE, FALSE, process);
    if (!opened) return true;
    const bool gone = WaitForSingleObject(opened, 0) == WAIT_OBJECT_0;
    CloseHandle(opened);
    return gone;
}

// What a batch file or a program was given, one a line.
std::string lines(const std::vector<std::string>& words) {
    std::string out;
    for (const auto& word : words) out += word + "\n";
    return out;
}

const std::vector<std::string> awkward{"plain", "two words", "say \"hi\"", "a&echo b", "\"&echo c", "%PATH%", "a^b", "C:\\dir\\", "x \\", "",
                                       "\u00e9\u20ac\U0001F600", "(x)|y>z", "!PATH!"};

} // namespace

TEST_CASE("what a program prints is read, to the last word, and then its exit code") {
    auto pty = started(program({"cmd", "/d", "/c", "echo it-runs"}));
    CHECK(read_all(pty).contains("it-runs"));
    CHECK(soon([&] { return pty.exit_code() == 0; }));
    auto failed = started(program({"cmd.exe", "/d", "/c", "exit 3"}));
    read_all(failed);
    CHECK(soon([&] { return failed.exit_code() == 3; }));
}

TEST_CASE("a program that is not there, or no program, says why") {
    const Folder folder;
    std::ofstream{folder.path / "notes.exe"} << "not a program";
    CHECK(Pty::start(program({"no-such-program-here"})).error() == std::errc::no_such_file_or_directory);
    CHECK(Pty::start(program({folder.file("notes.exe")})).error() == std::errc::executable_format_error);
    CHECK(Pty::start({.command = {"cmd"}, .folder = "C:\\no\\such\\folder", .environment = {}}).error() == std::errc::no_such_file_or_directory);
    CHECK(Pty::start({}).error() == std::errc::invalid_argument);
    CHECK(Pty::start(program({"cmd", "\xff"})).error() == std::errc::invalid_argument);
}

TEST_CASE("a program of the folder is not taken for one of PATH") {
    const Folder folder;
    fs::copy_file(self(), folder.path / "only-here.exe");
    PtyOptions options = program({"only-here"});
    options.folder = folder.path;
    CHECK(Pty::start(options).error() == std::errc::no_such_file_or_directory);
    options.command = {".\\only-here", "--arguments", folder.file("out")};
    auto pty = started(options);
    const Reader reader{pty};
    CHECK(content(folder.path / "out") == "");
}

TEST_CASE("it starts in its folder, with its variables") {
    const Folder folder;
    PtyOptions options = program({"cmd", "/d", "/c", "echo x>%PRISM_TEST_NAME%"});
    options.folder = folder.path;
    options.environment = {{"PRISM_TEST_NAME", "made-here"}};
    auto pty = started(options);
    read_all(pty);
    CHECK(fs::exists(folder.path / "made-here"));
}

TEST_CASE("the arguments arrive as they were given") {
    const Folder folder;
    std::vector<std::string> command{self(), "--arguments", folder.file("out")};
    command.insert(command.end(), awkward.begin(), awkward.end());
    auto pty = started(program(command));
    const Reader reader{pty};
    CHECK(content(folder.path / "out") == lines(awkward));
}

TEST_CASE("a batch file's arguments arrive too") {
    const Folder folder;
    // Not those with a quote: how a doubled one is read depends on the program.
    std::vector<std::string> given = awkward;
    std::erase_if(given, [](const std::string& word) { return word.contains('"'); });
    std::vector<std::string> command{folder.file("run it.cmd"), folder.file("out")};
    command.insert(command.end(), given.begin(), given.end());
    write_file(folder.path / "run it.cmd", "@\"%PRISM_TEST_PROGRAM%\" --arguments %*\r\n");
    PtyOptions options = program(command);
    options.environment = {{"PRISM_TEST_PROGRAM", self()}};
    auto pty = started(options);
    const Reader reader{pty};
    CHECK(content(folder.path / "out") == lines(given));
}

TEST_CASE("a batch file's arguments start no other command") {
    const Folder folder;
    write_file(folder.path / "run.cmd", "@echo %* >nul\r\n@echo ran>ran\r\n");
    for (const std::string hostile : {"\"&echo x>other", "&echo x>other", "\\\"&echo x>other", "a\" & echo x>other & \"", "%PRISM_TEST_QUOTE%&echo x>other"}) {
        CAPTURE(hostile);
        PtyOptions options = program({folder.file("run.cmd"), hostile});
        options.folder = folder.path;
        options.environment = {{"PRISM_TEST_QUOTE", "\""}};
        auto pty = started(options);
        read_all(pty);
        CHECK(fs::exists(folder.path / "ran"));
        CHECK_FALSE(fs::exists(folder.path / "other"));
        fs::remove(folder.path / "ran");
    }
    CHECK(Pty::start(program({folder.file("run.cmd"), "a\necho x>other"})).error() == std::errc::invalid_argument);
}

TEST_CASE("what is printed and typed is UTF-8") {
    const Folder folder;
    auto pty = started(program({self(), "--answer", folder.file("out")}));
    CHECK(read_until(pty, "\u20ac").contains("\u00e9t\u00e9-\u20ac"));
    REQUIRE(pty.write(prism::io::as_bytes("\u00e0 b\u20ac\r")));
    const Reader reader{pty};
    CHECK(content(folder.path / "out") == "\u00e0 b\u20ac");
}

TEST_CASE("the size asked, and a new one, reach the program") {
    const Folder folder;
    PtyOptions options = program({self(), "--size", folder.file("size")});
    options.columns = 101;
    options.rows = 33;
    auto pty = started(options);
    const Reader reader{pty};
    CHECK(content(folder.path / "size1") == "101x33");
    pty.resize(77, 22);
    CHECK(content(folder.path / "size2") == "77x22");
}

TEST_CASE("Ctrl+C interrupts, though the app itself ignores it") {
    SetConsoleCtrlHandler(nullptr, TRUE);   // as in an app started in a process group of its own
    auto pty = started(program({self(), "--wait"}));
    read_until(pty, "waiting");
    REQUIRE(pty.write(prism::io::as_bytes("\x03")));
    const Reader reader{pty};
    CHECK(soon([&] { return pty.exit_code().has_value(); }));
    CHECK(pty.exit_code().value_or(0) == static_cast<int>(0xC000013A));   // STATUS_CONTROL_C_EXIT
}

TEST_CASE("a shell is busy while a program runs in it") {
    auto pty = started(program({"cmd", "/d", "/k", "echo ready"}));
    read_until(pty, "ready");
    CHECK_FALSE(pty.busy());
    REQUIRE(pty.write(prism::io::as_bytes("\"" + self() + "\" --wait\r")));
    const Reader reader{pty};
    CHECK(soon([&] { return pty.busy(); }));
    REQUIRE(pty.write(prism::io::as_bytes("\x03")));
    CHECK(soon([&] { return !pty.busy(); }));
    pty.close();
}

TEST_CASE("closing wakes a reader and a writer") {
    const auto start = std::chrono::steady_clock::now();
    {
        auto pty = started(program({self(), "--wait"}));
        read_until(pty, "waiting");
        const Reader reader{pty};
        std::thread writer{[&] { (void)pty.write(prism::io::as_bytes(std::string(10'000'000, 'x'))); }};   // nobody reads it
        std::this_thread::sleep_for(100ms);
        pty.close();
        writer.join();
    }
    CHECK(std::chrono::steady_clock::now() - start < 10s);
}

TEST_CASE("a program that does not want to end is killed, and what it started too") {
    const Folder folder;
    DWORD child = 0;
    {
        auto pty = started(program({self(), "--tree", folder.file("child")}));
        read_until(pty, "stubborn");
        child = static_cast<DWORD>(std::stoul(content(folder.path / "child")));
        CHECK_FALSE(ended(child));
    }
    CHECK(soon([&] { return ended(child); }));
}

TEST_CASE("a program still printing, that nobody reads any more, ends with its terminal") {
    const auto start = std::chrono::steady_clock::now();
    {
        auto pty = started(program({"cmd", "/d", "/c", "for /l %i in (1,0,2) do @echo yes"}));
        read_until(pty, "yes");
        std::this_thread::sleep_for(200ms);   // it fills the pipe
    }
    CHECK(std::chrono::steady_clock::now() - start < 10s);
}

int main(int argc, char** argv) {
    if (const auto words = own_arguments(); words.size() > 1 && words[1].starts_with(L"--") && !words[1].starts_with(L"--dt")) return act(words);
    return doctest::Context{argc, argv}.run();
}
