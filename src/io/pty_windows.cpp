// io::Pty over ConPTY: a console of Windows' own, without a window, that says what it shows as a
// terminal's bytes. How a session is made and ended:
// https://learn.microsoft.com/en-us/windows/console/creating-a-pseudoconsole-session
#include <prism/io/pty.hpp>

#include "windows_command.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <random>
#include <string_view>
#include <thread>
#include <utility>

namespace prism::io {
namespace {

namespace command = windows_command;

template <typename T>
using Result = std::expected<T, std::error_code>;

std::error_code error_of(DWORD code) {
    switch (code) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_DIRECTORY: return std::make_error_code(std::errc::no_such_file_or_directory);
    case ERROR_ACCESS_DENIED: return std::make_error_code(std::errc::permission_denied);
    case ERROR_BAD_EXE_FORMAT:
    case ERROR_EXE_MACHINE_TYPE_MISMATCH: return std::make_error_code(std::errc::executable_format_error);
    case ERROR_FILENAME_EXCED_RANGE: return std::make_error_code(std::errc::argument_list_too_long);
    default: return {static_cast<int>(code), std::system_category()};
    }
}
std::unexpected<std::error_code> last_error() { return std::unexpected(error_of(GetLastError())); }
std::unexpected<std::error_code> refused(std::errc why) { return std::unexpected(std::make_error_code(why)); }

std::wstring wide(std::u16string_view text) { return {text.begin(), text.end()}; }
std::u16string from_wide(std::wstring_view text) { return {text.begin(), text.end()}; }

class Handle {
public:
    Handle() = default;
    explicit Handle(HANDLE handle) : handle_{handle == INVALID_HANDLE_VALUE ? nullptr : handle} {}
    Handle(Handle&& o) noexcept : handle_{std::exchange(o.handle_, nullptr)} {}
    Handle& operator=(Handle&& o) noexcept {
        Handle gone{std::exchange(handle_, std::exchange(o.handle_, nullptr))};
        return *this;
    }
    ~Handle() { if (handle_) CloseHandle(handle_); }
    [[nodiscard]] HANDLE get() const { return handle_; }
    explicit operator bool() const { return handle_ != nullptr; }

private:
    HANDLE handle_ = nullptr;
};

Handle make_event() { return Handle{CreateEventW(nullptr, TRUE, FALSE, nullptr)}; }

// Looked up when asked for: Windows before 10 1809 has none of them, and a program that names them
// would not start there. The handle of a console (HPCON) is a pointer.
struct ConsoleFunctions {
    HRESULT(WINAPI* create)(COORD, HANDLE, HANDLE, DWORD, void**) = nullptr;
    HRESULT(WINAPI* resize)(void*, COORD) = nullptr;
    void(WINAPI* close)(void*) = nullptr;

    explicit operator bool() const { return create && resize && close; }
};

const ConsoleFunctions& console_functions() {
    static const ConsoleFunctions found = [] {
        const HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
        const auto look_up = [&]<typename F>(F& function, const char* name) {
            function = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(kernel, name)));
        };
        ConsoleFunctions f;
        look_up(f.create, "CreatePseudoConsole");
        look_up(f.resize, "ResizePseudoConsole");
        look_up(f.close, "ClosePseudoConsole");
        return f;
    }();
    return found;
}

class PseudoConsole {
public:
    PseudoConsole() = default;
    explicit PseudoConsole(void* console) : console_{console} {}
    PseudoConsole(PseudoConsole&& o) noexcept : console_{std::exchange(o.console_, nullptr)} {}
    PseudoConsole& operator=(PseudoConsole&& o) noexcept {
        PseudoConsole gone{std::exchange(console_, std::exchange(o.console_, nullptr))};
        return *this;
    }
    // Its programs are told that it closes. Before Windows 11 24H2 this waits until they have gone
    // and what they printed was read, or our end of the output is broken.
    ~PseudoConsole() { if (console_) console_functions().close(console_); }
    [[nodiscard]] void* get() const { return console_; }
    void resize(COORD size) const { if (console_) console_functions().resize(console_, size); }

private:
    void* console_ = nullptr;
};

COORD size_of(std::uint16_t columns, std::uint16_t rows) {
    const auto held = [](std::uint16_t n) { return static_cast<SHORT>(std::clamp<int>(n, 1, 32767)); };
    return {held(columns), held(rows)};
}

struct Pipe {
    Handle ours, theirs;
};

std::wstring pipe_name() {
    static std::atomic<unsigned> made{0};
    std::random_device random;
    return L"\\\\.\\pipe\\prism-pty-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++made) + L"-" +
           std::to_wstring(random()) + std::to_wstring(random());
}

// Named, for only such a pipe has an end whose waits can be cut short (overlapped): ours. The
// console wants plain ones. One pipe a direction: on a plain end, a read holds up the writes.
Result<Pipe> make_pipe(DWORD direction) {
    constexpr DWORD held = 128 * 1024;
    const auto name = pipe_name();
    const DWORD theirs = direction == PIPE_ACCESS_INBOUND ? GENERIC_WRITE | FILE_READ_ATTRIBUTES : GENERIC_READ | FILE_WRITE_ATTRIBUTES;
    Pipe made;
    made.ours = Handle{CreateNamedPipeW(name.c_str(), direction | FILE_FLAG_FIRST_PIPE_INSTANCE | FILE_FLAG_OVERLAPPED,
                                        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, held, held, 0, nullptr)};
    if (!made.ours) return last_error();
    made.theirs = Handle{CreateFileW(name.c_str(), theirs, 0, nullptr, OPEN_EXISTING, 0, nullptr)};
    if (!made.theirs) return last_error();
    return made;
}

Result<PseudoConsole> make_console(COORD size, const Pipe& input, const Pipe& output) {
    void* console = nullptr;
    const HRESULT made = console_functions().create(size, input.theirs.get(), output.theirs.get(), 0, &console);
    if (SUCCEEDED(made)) return PseudoConsole{console};
    return std::unexpected(HRESULT_FACILITY(made) == FACILITY_WIN32 ? error_of(static_cast<DWORD>(HRESULT_CODE(made)))
                                                                    : std::error_code{static_cast<int>(made), std::system_category()});
}

// What CreateProcessW takes beside the program: here the console it is in and the job it belongs to.
class Attributes {
public:
    static Result<Attributes> make(DWORD count) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, count, 0, &size);
        Attributes made{size};
        if (!InitializeProcThreadAttributeList(made.list(), count, 0, &size)) return last_error();
        made.ready_ = true;
        return made;
    }
    Attributes(Attributes&& o) noexcept : bytes_{std::move(o.bytes_)}, ready_{std::exchange(o.ready_, false)} {}
    Attributes& operator=(Attributes&&) = delete;
    ~Attributes() { if (ready_) DeleteProcThreadAttributeList(list()); }

    // `value` is not copied: it must be there when the program starts.
    bool set(DWORD_PTR attribute, void* value, SIZE_T size) {
        return UpdateProcThreadAttribute(list(), 0, attribute, value, size, nullptr, nullptr);
    }
    [[nodiscard]] LPPROC_THREAD_ATTRIBUTE_LIST list() { return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(bytes_.data()); }

private:
    explicit Attributes(SIZE_T size) : bytes_(size) {}
    std::vector<std::byte> bytes_;
    bool ready_ = false;
};

// Not in every compiler's windows.h.
constexpr DWORD_PTR in_job = 0x0002000D;       // PROC_THREAD_ATTRIBUTE_JOB_LIST
constexpr DWORD_PTR in_console = 0x00020016;   // PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE

std::u16string own_environment() {
    wchar_t* const own = GetEnvironmentStringsW();
    if (!own) return {};
    std::size_t size = 0;
    while (own[size] != L'\0') size += std::wstring_view{own + size}.size() + 1;
    auto out = from_wide({own, size});
    FreeEnvironmentStringsW(own);
    return out;
}

// Asked of the file itself: a link to a Store program (pwsh.exe) cannot be opened as a file can.
bool is_file(const std::u16string& path) {
    const DWORD found = GetFileAttributesW(wide(path).c_str());
    return found != INVALID_FILE_ATTRIBUTES && !(found & FILE_ATTRIBUTE_DIRECTORY);
}

std::u16string system_folder() {
    std::array<wchar_t, MAX_PATH> path{};
    const UINT size = GetSystemDirectoryW(path.data(), static_cast<UINT>(path.size()));
    return from_wide({path.data(), std::min<std::size_t>(size, path.size())});
}

struct Launch {
    std::u16string program, line, environment, folder;
};

struct Texts {
    std::vector<std::u16string> command;
    std::map<std::u16string, std::u16string> environment;
};

std::optional<Texts> texts_of(const PtyOptions& options) {
    Texts out;
    for (const auto& word : options.command) {
        const auto text = command::utf16(word);
        if (!text) return std::nullopt;
        out.command.push_back(*text);
    }
    for (const auto& [name, value] : options.environment) {
        const auto key = command::utf16(name), text = command::utf16(value);
        if (!key || !text) return std::nullopt;
        out.environment.insert_or_assign(*key, *text);
    }
    return out;
}

Result<Launch> launch_of(const PtyOptions& options) {
    const auto texts = texts_of(options);
    if (!texts || texts->command.empty()) return refused(std::errc::invalid_argument);
    const std::vector arguments(texts->command.begin() + 1, texts->command.end());
    Launch out;
    out.folder = std::filesystem::path{options.folder}.make_preferred().u16string();
    out.environment = command::environment_with(own_environment(), texts->environment);
    const auto places = command::program_files(texts->command.front(), out.folder, command::variable(out.environment, u"PATH"),
                                               command::variable(out.environment, u"PATHEXT"));
    const auto found = std::ranges::find_if(places, is_file);
    if (found == places.end()) return refused(std::errc::no_such_file_or_directory);
    if (!command::is_batch_file(*found)) {
        out.program = *found;
        out.line = command::command_line(*found, arguments);
        return out;
    }
    const auto line = command::batch_command_line(*found, arguments);
    if (!line) return refused(std::errc::invalid_argument);
    out.program = system_folder() + u"\\cmd.exe";
    out.line = *line;
    return out;
}

// A program started by one that ignores Ctrl+C would ignore it too, and an app started in a process
// group of its own does (CREATE_NEW_PROCESS_GROUP). Windows Terminal does the same for its shells.
void let_programs_hear_ctrl_c() { SetConsoleCtrlHandler(nullptr, FALSE); }

Result<Handle> start_program(const Launch& launch, const PseudoConsole& console, const Handle& job) {
    auto attributes = Attributes::make(2);
    if (!attributes) return std::unexpected(attributes.error());
    HANDLE jobs[]{job.get()};
    if (!attributes->set(in_console, console.get(), sizeof(void*)) || !attributes->set(in_job, jobs, sizeof jobs)) return last_error();

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof startup;
    startup.lpAttributeList = attributes->list();
    // No handles, and said so: else, when the app's own output goes to a file or a pipe, the
    // program's would go there too, and not to its console.
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;

    const auto program = wide(launch.program), folder = wide(launch.folder);
    auto line = wide(launch.line), environment = wide(launch.environment);
    PROCESS_INFORMATION process{};
    let_programs_hear_ctrl_c();
    if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
                        environment.data(), folder.empty() ? nullptr : folder.c_str(), &startup.StartupInfo, &process))
        return last_error();
    const Handle thread{process.hThread};
    return Handle{process.hProcess};
}

// How long a program told that its terminal closed may take. A shell's windows (an editor, a
// browser) live on when it ends in time, and are killed with it when it does not.
constexpr std::chrono::milliseconds time_to_end{1000};

} // namespace

struct Pty::Impl {
    Handle input, output;   // our ends
    Handle job;             // the program and all it starts, but for what asked not to be in it
    Handle process;
    Handle closing = make_event(), read_done = make_event(), write_done = make_event();
    std::atomic<bool> closed{false};
    mutable std::mutex mutex;
    std::condition_variable changed;
    PseudoConsole console;   // under `mutex`, as the two below
    std::optional<int> code;
    bool over = false;   // the program has ended and its console is closed
    std::thread waiter;

    Impl(PseudoConsole c, Handle in, Handle out, Handle j, Handle p)
        : input{std::move(in)}, output{std::move(out)}, job{std::move(j)}, process{std::move(p)}, console{std::move(c)} {
        waiter = std::thread{[this] { wait_for_end(); }};
    }
    ~Impl() {
        close();
        if (std::unique_lock lock{mutex}; !changed.wait_for(lock, time_to_end, [this] { return over; }))
            TerminateJobObject(job.get(), 1);
        waiter.join();
    }

    // The output of a console ends when it is closed, not with its program.
    void wait_for_end() {
        const HANDLE either[]{process.get(), closing.get()};
        if (WaitForMultipleObjects(2, either, FALSE, INFINITE) == WAIT_OBJECT_0) keep_code();
        close_console();
        WaitForSingleObject(process.get(), INFINITE);
        keep_code();
        {
            std::lock_guard lock{mutex};
            over = true;
        }
        changed.notify_all();
    }

    void keep_code() {
        DWORD ended = 0;
        const bool known = GetExitCodeProcess(process.get(), &ended);
        std::lock_guard lock{mutex};
        code = known ? static_cast<int>(ended) : -1;
    }

    // Outside the lock: it may wait for the reader, while the window asks for a new size.
    void close_console() {
        PseudoConsole gone;
        {
            std::lock_guard lock{mutex};
            gone = std::exchange(console, PseudoConsole{});
        }
    }

    void close() {
        if (closed.exchange(true)) return;
        SetEvent(closing.get());
        DisconnectNamedPipe(output.get());   // nobody reads any more: whoever still prints must not wait for it
    }

    // One read or write, waited for until it is done or close() is called; gives how much was moved.
    template <typename Start>
    std::expected<std::size_t, DWORD> moved(const Handle& pipe, const Handle& done, Start start) const {
        OVERLAPPED turn{};
        turn.hEvent = done.get();
        if (!start(&turn) && GetLastError() != ERROR_IO_PENDING) return std::unexpected(GetLastError());
        const HANDLE either[]{done.get(), closing.get()};
        if (WaitForMultipleObjects(2, either, FALSE, INFINITE) != WAIT_OBJECT_0) CancelIoEx(pipe.get(), &turn);
        DWORD count = 0;
        if (!GetOverlappedResult(pipe.get(), &turn, &count, TRUE)) return std::unexpected(GetLastError());
        return count;
    }
};

namespace {

DWORD at_once(std::size_t size) { return static_cast<DWORD>(std::min<std::size_t>(size, 1 << 20)); }

bool is_hung_up(DWORD error) {
    return error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA || error == ERROR_PIPE_NOT_CONNECTED || error == ERROR_OPERATION_ABORTED;
}

} // namespace

std::expected<Pty, std::error_code> Pty::start(const PtyOptions& options) {
    if (!console_functions()) return refused(std::errc::not_supported);
    const auto launch = launch_of(options);
    if (!launch) return std::unexpected(launch.error());

    auto input = make_pipe(PIPE_ACCESS_OUTBOUND), output = make_pipe(PIPE_ACCESS_INBOUND);
    if (!input || !output) return std::unexpected(!input ? input.error() : output.error());
    Handle job{CreateJobObjectW(nullptr, nullptr)};
    if (!job) return last_error();
    auto console = make_console(size_of(options.columns, options.rows), *input, *output);
    if (!console) return std::unexpected(console.error());
    auto process = start_program(*launch, *console, job);
    if (!process) {
        output->ours = Handle{};   // before the console goes: it would wait for a reader
        return std::unexpected(process.error());
    }
    // The console has its own copies of `theirs`; ours close here, so that the pipes break with it.
    return Pty{std::make_unique<Impl>(std::move(*console), std::move(input->ours), std::move(output->ours), std::move(job), std::move(*process))};
}

Pty::Pty(std::unique_ptr<Impl> impl) : impl_{std::move(impl)} {}
Pty::Pty(Pty&&) noexcept = default;
Pty& Pty::operator=(Pty&&) noexcept = default;
Pty::~Pty() = default;

std::expected<void, std::error_code> Pty::write(std::span<const std::byte> bytes) {
    while (!bytes.empty()) {
        if (impl_->closed) return refused(std::errc::broken_pipe);
        const auto sent = impl_->moved(impl_->input, impl_->write_done, [&](OVERLAPPED* turn) {
            return WriteFile(impl_->input.get(), bytes.data(), at_once(bytes.size()), nullptr, turn);
        });
        if (!sent) return is_hung_up(sent.error()) ? refused(std::errc::broken_pipe) : std::unexpected(error_of(sent.error()));
        bytes = bytes.subspan(*sent);
    }
    return {};
}

std::expected<std::size_t, std::error_code> Pty::read_some(std::span<std::byte> into) {
    if (into.empty()) return 0;
    while (!impl_->closed) {
        const auto got = impl_->moved(impl_->output, impl_->read_done, [&](OVERLAPPED* turn) {
            return ReadFile(impl_->output.get(), into.data(), at_once(into.size()), nullptr, turn);
        });
        if (!got) {
            if (is_hung_up(got.error())) return 0;
            return std::unexpected(error_of(got.error()));
        }
        if (*got > 0) return *got;   // an empty write reads as nothing, and is not the end
    }
    return 0;
}

void Pty::resize(std::uint16_t columns, std::uint16_t rows) {
    std::lock_guard lock{impl_->mutex};
    impl_->console.resize(size_of(columns, rows));
}

// simplify: Windows has no program "in front": all the shell started count, a window of its own (an
// editor) too. Which programs are attached to the console would tell them apart; only a program in
// that console can ask (GetConsoleProcessList).
bool Pty::busy() const {
    std::lock_guard lock{impl_->mutex};
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION programs{};
    if (impl_->code || !QueryInformationJobObject(impl_->job.get(), JobObjectBasicAccountingInformation, &programs, sizeof programs, nullptr)) return false;
    return programs.ActiveProcesses > 1;
}

std::optional<int> Pty::exit_code() const {
    std::lock_guard lock{impl_->mutex};
    return impl_->code;
}

void Pty::close() { impl_->close(); }

} // namespace prism::io
