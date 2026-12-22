// No pseudo terminal on this system: Pty::start says so.
// simplify: Windows has one (ConPTY), not written yet.
#include <prism/io/pty.hpp>

namespace prism::io {

struct Pty::Impl {};

std::expected<Pty, std::error_code> Pty::start(const PtyOptions&) {
    return std::unexpected(std::make_error_code(std::errc::not_supported));
}

Pty::Pty(std::unique_ptr<Impl> impl) : impl_{std::move(impl)} {}
Pty::Pty(Pty&&) noexcept = default;
Pty& Pty::operator=(Pty&&) noexcept = default;
Pty::~Pty() = default;

std::expected<void, std::error_code> Pty::write(std::span<const std::byte>) {
    return std::unexpected(std::make_error_code(std::errc::not_supported));
}
std::expected<std::size_t, std::error_code> Pty::read_some(std::span<std::byte>) { return 0; }
void Pty::resize(std::uint16_t, std::uint16_t) {}
bool Pty::busy() const { return false; }
std::optional<int> Pty::exit_code() const { return std::nullopt; }
void Pty::close() {}

} // namespace prism::io
