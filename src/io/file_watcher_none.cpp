// No native file watching on this system: FileWatcher::watch without `poll` says so.
#include "file_watcher_backend.hpp"

namespace prism::io::file_watcher_detail {

std::shared_ptr<Backend> make_native(const Setup&, std::error_code& error) {
    error = std::make_error_code(std::errc::not_supported);
    return nullptr;
}

} // namespace prism::io::file_watcher_detail
