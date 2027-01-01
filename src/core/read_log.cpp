#include <prism/core/read_log.hpp>

#include <algorithm>

namespace prism::core::read_log_detail {

namespace {
Read* find_read(std::vector<Read>& reads, const void* address) {
    const auto found = std::find_if(reads.begin(), reads.end(),
                                    [&](const Read& read) { return read.address == address; });
    return found == reads.end() ? nullptr : &*found;
}
} // namespace

void note_read_of(const void* address, hub_detail::ReceiverList& changed) {
    Log* log = watching();
    if (log == nullptr || find_read(log->reads, address) != nullptr) return;
    if (Read* old = find_read(log->kept, address)) {
        log->reads.push_back(std::move(*old));
        return;
    }
    Connection connection;
    if (log->on_change) connection = changed.connect_any(log->on_change);
    log->reads.push_back({address, std::move(connection)});
}

} // namespace prism::core::read_log_detail
