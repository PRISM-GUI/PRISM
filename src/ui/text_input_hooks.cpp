#include <prism/ui/text_input_hooks.hpp>

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prism::ui {
namespace {
using SubmitCallback = std::function<void(std::string_view)>;
using KeyCallback = std::function<bool(const input::KeyPress&)>;

struct SubmitEntry {
    std::uint64_t id = 0;
    std::shared_ptr<const SubmitCallback> cb;
};

struct KeyEntry {
    std::uint64_t id = 0;
    std::shared_ptr<const KeyCallback> cb;
};

// Callbacks sit behind shared_ptr so emitting copies no std::function: a copy of one wrapping a
// Python object would change its reference count, maybe without the GIL.
struct Registry {
    std::mutex mutex;
    std::uint64_t next_id = 0;
    std::unordered_map<const void*, std::vector<SubmitEntry>> submits;
    std::unordered_map<const void*, std::vector<KeyEntry>> keys;
};

Registry& registry() {
    static Registry instance;
    return instance;
}

template <typename Map>
core::Connection registered(const void* field, Map& map, auto callback) {
    using Entry = typename Map::mapped_type::value_type;
    const auto id = [&] {
        std::lock_guard<std::mutex> lock(registry().mutex);
        const auto id = registry().next_id++;
        map[field].push_back(Entry{id, std::make_shared<const std::decay_t<decltype(callback)>>(std::move(callback))});
        return id;
    }();
    auto detach = std::make_shared<std::function<void()>>([field, id, &map] {
        auto& r = registry();
        std::lock_guard<std::mutex> lock(r.mutex);
        auto it = map.find(field);
        if (it == map.end()) return;
        std::erase_if(it->second, [id](const auto& e) { return e.id == id; });
        if (it->second.empty()) map.erase(it);
    });
    return core::Connection{std::move(detach)};
}

std::string_view key_name_of(std::int32_t key) {
    switch (key) {
    case input::keys::up: return "Up";
    case input::keys::down: return "Down";
    case input::keys::page_up: return "PageUp";
    case input::keys::page_down: return "PageDown";
    default: return {};
    }
}
} // namespace

core::Connection on_text_submit(const void* field, SubmitCallback cb) {
    return registered(field, registry().submits, std::move(cb));
}

core::Connection on_text_key(const void* field, KeyCallback cb) {
    return registered(field, registry().keys, std::move(cb));
}

bool text_submit(const void* field, std::string_view text) {
    std::vector<SubmitEntry> copy;
    {
        std::lock_guard<std::mutex> lock(registry().mutex);
        auto it = registry().submits.find(field);
        if (it == registry().submits.end()) return false;
        copy = it->second;
    }
    for (const auto& e : copy) (*e.cb)(text);
    return true;
}

bool text_key(const void* field, const input::KeyPress& kp) {
    std::vector<KeyEntry> copy;
    {
        std::lock_guard<std::mutex> lock(registry().mutex);
        auto it = registry().keys.find(field);
        if (it == registry().keys.end()) return false;
        copy = it->second;
    }
    for (const auto& e : copy)
        if ((*e.cb)(kp)) return true;
    return false;
}

bool has_text_key_hook(const void* field) {
    std::lock_guard<std::mutex> lock(registry().mutex);
    return registry().keys.contains(field);
}

std::string_view text_key_name(const input::KeyPress& kp) {
    return key_name_of(kp.key);
}

} // namespace prism::ui
