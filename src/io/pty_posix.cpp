#include <prism/io/pty.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#include <util.h>
#else
#include <pty.h>
#endif

#ifndef __APPLE__
extern char** environ;
#endif

namespace prism::io {
namespace {

std::error_code last_error() { return {errno, std::generic_category()}; }

class Fd {
public:
    Fd() = default;
    explicit Fd(int fd) : fd_{fd} {}
    Fd(Fd&& o) noexcept : fd_{std::exchange(o.fd_, -1)} {}
    Fd& operator=(Fd&& o) noexcept {
        Fd gone{std::exchange(fd_, std::exchange(o.fd_, -1))};
        return *this;
    }
    ~Fd() { if (fd_ >= 0) ::close(fd_); }
    [[nodiscard]] int get() const { return fd_; }

private:
    int fd_ = -1;
};

struct Pipe {
    Fd read, write;
};

std::expected<Pipe, std::error_code> make_pipe() {
    int ends[2];
    if (::pipe(ends) != 0) return std::unexpected(last_error());
    Pipe made{Fd{ends[0]}, Fd{ends[1]}};
    for (int fd : ends) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    return made;
}

char** own_environment() {
#ifdef __APPLE__
    return *::_NSGetEnviron();   // a Mac library has no direct access to `environ`
#else
    return environ;
#endif
}

std::vector<std::string> environment_with(const std::map<std::string, std::string>& added) {
    std::vector<std::string> out;
    for (char** e = own_environment(); *e; ++e) {
        const std::string_view entry{*e};
        if (!added.contains(std::string{entry.substr(0, entry.find('='))})) out.emplace_back(entry);
    }
    for (const auto& [name, value] : added) out.push_back(name + "=" + value);
    return out;
}

std::string value_of(const std::vector<std::string>& environment, std::string_view name) {
    for (const auto& e : environment)
        if (e.size() > name.size() && e.starts_with(name) && e[name.size()] == '=') return e.substr(name.size() + 1);
    return {};
}

// Where the program is, looked up before the fork: after it, only async-signal-safe calls are allowed.
std::expected<std::string, std::error_code> located(const std::string& program, std::string_view path) {
    if (program.contains('/')) return program;
    for (std::size_t from = 0; from <= path.size();) {
        const auto to = std::min(path.find(':', from), path.size());
        const std::string candidate = (to == from ? "." : std::string{path.substr(from, to - from)}) + "/" + program;
        std::error_code ignored;
        if (::access(candidate.c_str(), X_OK) == 0 && std::filesystem::is_regular_file(candidate, ignored)) return candidate;
        from = to + 1;
    }
    return std::unexpected(std::make_error_code(std::errc::no_such_file_or_directory));
}

std::vector<char*> pointers(std::vector<std::string>& strings) {
    std::vector<char*> out;
    for (auto& s : strings) out.push_back(s.data());
    out.push_back(nullptr);
    return out;
}

void close_from(int first) {
#if defined(__linux__)
    if (::close_range(static_cast<unsigned>(first), ~0u, 0) == 0) return;
#endif
    const long most = std::min(::sysconf(_SC_OPEN_MAX), 65536L);
    for (long fd = first; fd < most; ++fd) ::close(static_cast<int>(fd));
}

struct Launch {
    const char* program;
    char** arguments;
    char** environment;
    const char* folder;   // null: stay
    int terminal, failure;
};

// In the child, between fork and exec: async-signal-safe calls only. The app's other threads do not
// exist here, and may have held any lock.
[[noreturn]] void become(const Launch& l) {
    const auto fail = [&](int fd) {
        const int why = errno;
        (void)!::write(fd, &why, sizeof why);
        ::_exit(127);
    };
    ::setsid();
    if (::ioctl(l.terminal, TIOCSCTTY, 0) != 0) fail(l.failure);
    // First, before the standard files: a pipe made while the app had two of them closed is fd 2 or
    // lower, and would be gone with the copy taken below.
    int failure = 3;
    if (l.failure != failure) {
        ::dup2(l.failure, failure);
        ::fcntl(failure, F_SETFD, FD_CLOEXEC);
    }
    for (int fd : {0, 1, 2}) ::dup2(l.terminal, fd);
    close_from(4);
    sigset_t none;
    (void)sigemptyset(&none);   // a macro on macOS: no `::`
    ::sigprocmask(SIG_SETMASK, &none, nullptr);
    for (int s = 1; s < NSIG; ++s) ::signal(s, SIG_DFL);   // an ignored one would stay ignored
    if (l.folder && ::chdir(l.folder) != 0) fail(failure);
    ::execve(l.program, l.arguments, l.environment);
    fail(failure);
    ::_exit(127);
}

winsize size_of(std::uint16_t columns, std::uint16_t rows) {
    winsize size{};
    size.ws_col = columns;
    size.ws_row = rows;
    return size;
}

} // namespace

struct Pty::Impl {
    Fd terminal;     // our end
    pid_t pid = -1;
    Pipe ended;      // written once and never read: every poll sees it from then on
    std::atomic<bool> closed{false};
    mutable std::mutex mutex;
    std::condition_variable reaped;
    std::optional<int> code;   // under `mutex`; while empty, `pid` is still our program's
    std::thread waiter;

    Impl(Fd t, pid_t p, Pipe e) : terminal{std::move(t)}, pid{p}, ended{std::move(e)} {
        waiter = std::thread{[this] { wait_for_end(); }};
    }
    ~Impl() {
        close();
        // Nobody reads any more: on macOS a program that ends waits until what it printed was read
        // or this end is closed, and cannot even be killed meanwhile.
        terminal = Fd{};
        if (std::unique_lock lock{mutex}; !reaped.wait_for(lock, std::chrono::milliseconds(500), [this] { return code.has_value(); }))
            ::kill(-pid, SIGKILL);
        waiter.join();
    }

    void wake() { (void)!::write(ended.write.get(), "", 1); }

    // Waits without reaping, so that the number cannot name another process while signal() uses it.
    void wait_for_end() {
        siginfo_t info{};
        while (::waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOWAIT) != 0 && errno == EINTR) {}
        {
            std::lock_guard lock{mutex};
            int status = 0;
            const bool known = ::waitpid(pid, &status, 0) == pid;
            code = !known ? -1 : WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        }
        reaped.notify_all();
        wake();
    }

    void signal(int which) const {
        std::lock_guard lock{mutex};
        if (code) return;
        // The command in front of a shell is a group of its own.
        if (const pid_t front = ::tcgetpgrp(terminal.get()); front > 0 && front != pid) ::kill(-front, which);
        ::kill(-pid, which);
    }

    void close() {
        if (closed.exchange(true)) return;
        signal(SIGHUP);
        signal(SIGCONT);   // a stopped program hears it too
        wake();
    }

    // Waits until the terminal is ready for `what`; false: the program ended, or close().
    [[nodiscard]] bool ready(short what) const {
        std::array<pollfd, 2> fds{{{terminal.get(), what, 0}, {ended.read.get(), POLLIN, 0}}};
        while (::poll(fds.data(), fds.size(), -1) < 0 && errno == EINTR) {}
        return fds[1].revents == 0;
    }
};

std::expected<Pty, std::error_code> Pty::start(const PtyOptions& options) {
    if (options.command.empty()) return std::unexpected(std::make_error_code(std::errc::invalid_argument));
    auto environment = environment_with(options.environment);
    const auto program = located(options.command.front(), value_of(environment, "PATH"));
    if (!program) return std::unexpected(program.error());
    auto arguments = options.command;
    const auto argv = pointers(arguments), envp = pointers(environment);
    const std::string folder = options.folder.string();

    auto failure = make_pipe();
    auto ended = make_pipe();
    if (!failure || !ended) return std::unexpected(!failure ? failure.error() : ended.error());
    int ours = -1, theirs = -1;
    auto size = size_of(options.columns, options.rows);
    if (::openpty(&ours, &theirs, nullptr, nullptr, &size) != 0) return std::unexpected(last_error());
    Fd terminal{ours}, program_end{theirs};
    ::fcntl(ours, F_SETFD, FD_CLOEXEC);
    ::fcntl(theirs, F_SETFD, FD_CLOEXEC);

    // A signal handler of the app must not run in the child: all are blocked until it resets them.
    sigset_t all, before;
    (void)sigfillset(&all);
    ::pthread_sigmask(SIG_SETMASK, &all, &before);
    const pid_t pid = ::fork();
    if (pid == 0)
        become({program->c_str(), const_cast<char**>(argv.data()), const_cast<char**>(envp.data()),
                folder.empty() ? nullptr : folder.c_str(), theirs, failure->write.get()});
    const auto fork_error = last_error();
    ::pthread_sigmask(SIG_SETMASK, &before, nullptr);
    if (pid < 0) return std::unexpected(fork_error);

    failure->write = Fd{};   // so that the read ends when the child's copy closes, at exec
    program_end = Fd{};
    int why = 0;
    ssize_t got = 0;
    while ((got = ::read(failure->read.get(), &why, sizeof why)) < 0 && errno == EINTR) {}
    if (got == sizeof why) {
        ::waitpid(pid, nullptr, 0);
        return std::unexpected(std::error_code{why, std::generic_category()});
    }
    ::fcntl(ours, F_SETFL, ::fcntl(ours, F_GETFL) | O_NONBLOCK);
    return Pty{std::make_unique<Impl>(std::move(terminal), pid, std::move(*ended))};
}

Pty::Pty(std::unique_ptr<Impl> impl) : impl_{std::move(impl)} {}
Pty::Pty(Pty&&) noexcept = default;
Pty& Pty::operator=(Pty&&) noexcept = default;
Pty::~Pty() = default;

std::expected<void, std::error_code> Pty::write(std::span<const std::byte> bytes) {
    while (!bytes.empty()) {
        const auto sent = ::write(impl_->terminal.get(), bytes.data(), bytes.size());
        if (sent > 0) bytes = bytes.subspan(static_cast<std::size_t>(sent));
        else if (errno == EAGAIN) {
            if (!impl_->ready(POLLOUT)) return std::unexpected(std::make_error_code(std::errc::broken_pipe));
        } else if (errno != EINTR) return std::unexpected(last_error());
    }
    return {};
}

std::expected<std::size_t, std::error_code> Pty::read_some(std::span<std::byte> into) {
    if (into.empty()) return 0;
    for (;;) {
        if (impl_->closed) return 0;
        const bool runs = impl_->ready(POLLIN);
        const auto got = ::read(impl_->terminal.get(), into.data(), into.size());
        if (got > 0) return static_cast<std::size_t>(got);
        if (got == 0 || errno == EIO) return 0;   // nobody holds the other end any more
        if (errno == EAGAIN && !runs) return 0;   // ended, though what it left running holds it
        if (errno != EAGAIN && errno != EINTR) return std::unexpected(last_error());
    }
}

void Pty::resize(std::uint16_t columns, std::uint16_t rows) {
    const auto size = size_of(columns, rows);
    ::ioctl(impl_->terminal.get(), TIOCSWINSZ, &size);
}

bool Pty::busy() const {
    std::lock_guard lock{impl_->mutex};
    if (impl_->code) return false;
    const pid_t front = ::tcgetpgrp(impl_->terminal.get());
    return front > 0 && front != impl_->pid;
}

std::optional<int> Pty::exit_code() const {
    std::lock_guard lock{impl_->mutex};
    return impl_->code;
}

void Pty::close() { impl_->close(); }

} // namespace prism::io
