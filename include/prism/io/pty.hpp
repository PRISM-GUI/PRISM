#pragma once
// io::Pty: a local program run in a pseudo terminal, as a terminal window runs a shell. What it
// prints and reads is raw bytes; term::Terminal::run shows them. Linux, macOS, and Windows from 10
// 1809 on (ConPTY), where the bytes are UTF-8 whatever the program writes in.
#include <prism/io/byte_stream.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace prism::io {

struct PtyOptions {
    // The program, looked up in PATH, and its arguments. On Windows a batch file is run by cmd.exe, and
    // refused with an argument that cannot be said to it safely.
    std::vector<std::string> command;
    std::filesystem::path folder;                    // where it starts; empty: the app's own
    std::map<std::string, std::string> environment;  // added to the app's own, or in place of it there
    std::uint16_t columns = 80, rows = 24;
};

// A ByteStream. One thread may read while another writes; resize(), busy(), exit_code() and close()
// are for any thread. Destroying it ends the program.
class Pty {
public:
    static std::expected<Pty, std::error_code> start(const PtyOptions& options);

    Pty(Pty&&) noexcept;
    Pty& operator=(Pty&&) noexcept;
    ~Pty();

    std::expected<void, std::error_code> write(std::span<const std::byte> bytes);
    // Waits for output. 0 once the program has ended and all it printed was read, or after close().
    std::expected<std::size_t, std::error_code> read_some(std::span<std::byte> into);
    void resize(std::uint16_t columns, std::uint16_t rows);

    // Another program runs in front of the one started: a shell is running a command. On Windows, any
    // it started that still runs, one with a window of its own too.
    [[nodiscard]] bool busy() const;
    // The exit code, or 128 plus the signal that ended it (Windows: its own code, -1073741510 after a
    // Ctrl+C); nothing while it runs.
    [[nodiscard]] std::optional<int> exit_code() const;
    // Hangs up, as closing a terminal's window does; what has not ended shortly after is killed. On
    // Windows that ends every program in the terminal, one left in the background too.
    void close();

private:
    struct Impl;
    explicit Pty(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

static_assert(ByteStream<Pty>);

} // namespace prism::io
