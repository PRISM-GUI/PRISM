#include <prism/ui/text_input_hooks.hpp>

#include <algorithm>
#include <atomic>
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
using CaretCallback = std::function<void(std::string_view, std::size_t)>;

using ImageCallback = std::function<void(const input::PasteImage&)>;

struct SubmitEntry {
    std::uint64_t id = 0;
    std::shared_ptr<const SubmitCallback> cb;
};

struct KeyEntry {
    std::uint64_t id = 0;
    std::shared_ptr<const KeyCallback> cb;
    HookedKeys keys = HookedKeys::ArrowsAndPages;
};

struct CaretEntry {
    std::uint64_t id = 0;
    std::shared_ptr<const CaretCallback> cb;
};

struct ImageEntry {
    std::uint64_t id = 0;
    std::shared_ptr<const ImageCallback> cb;
};

struct FocusEntry {
    std::uint64_t id = 0;
    std::shared_ptr<const FocusCallback> cb;
};

struct PlacedCaret {
    std::string text;
    std::size_t caret = 0;
};

// Callbacks sit behind shared_ptr so emitting copies no std::function: a copy of one wrapping a
// Python object would change its reference count, maybe without the GIL.
struct Registry {
    std::mutex mutex;
    std::uint64_t next_id = 0;
    std::unordered_map<const void*, std::vector<SubmitEntry>> submits;
    std::unordered_map<const void*, std::vector<KeyEntry>> keys;
    std::unordered_map<const void*, std::vector<CaretEntry>> carets;
    std::unordered_map<const void*, std::vector<ImageEntry>> images;
    std::unordered_map<const void*, std::vector<FocusEntry>> focuses;
    std::unordered_map<const void*, FocusAsk> focus_waits;   // asked while no widget showed the field
    std::unordered_map<const void*, PlacedCaret> placed;
};

Registry& registry() {
    static Registry instance;
    return instance;
}

template <typename Map>
core::Connection registered(const void* field, Map& map, auto callback, auto... more) {
    using Entry = typename Map::mapped_type::value_type;
    const auto id = [&] {
        std::lock_guard<std::mutex> lock(registry().mutex);
        const auto id = registry().next_id++;
        map[field].push_back(Entry{id, std::make_shared<const std::decay_t<decltype(callback)>>(std::move(callback)), more...});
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

core::Connection on_text_key(const void* field, KeyCallback cb, HookedKeys keys) {
    return registered(field, registry().keys, std::move(cb), keys);
}

core::Connection on_text_caret(const void* field, CaretCallback cb) {
    return registered(field, registry().carets, std::move(cb));
}

void text_caret_moved(const void* field, std::string_view text, std::size_t caret) {
    std::vector<CaretEntry> copy;
    {
        std::lock_guard<std::mutex> lock(registry().mutex);
        registry().placed.erase(field);
        auto it = registry().carets.find(field);
        if (it == registry().carets.end()) return;
        copy = it->second;
    }
    for (const auto& e : copy) (*e.cb)(text, caret);
}

FocusAsk next_focus_ask() {
    static std::atomic<FocusAsk> last{0};
    return ++last;
}

void focus_text(const void* field) {
    const FocusAsk ask = next_focus_ask();
    std::vector<FocusEntry> copy;
    {
        std::lock_guard<std::mutex> lock(registry().mutex);
        auto it = registry().focuses.find(field);
        if (it == registry().focuses.end()) {
            registry().focus_waits.insert_or_assign(field, ask);
            return;
        }
        copy = it->second;
    }
    for (const auto& e : copy) (*e.cb)(ask);
}

core::Connection on_text_focus(const void* field, FocusCallback cb) {
    const auto waited = [&] {
        std::lock_guard<std::mutex> lock(registry().mutex);
        return registry().focus_waits.extract(field);
    }();
    if (waited) cb(waited.mapped());
    return registered(field, registry().focuses, std::move(cb));
}

void place_text_caret(const void* field, std::string text, std::size_t caret) {
    std::lock_guard<std::mutex> lock(registry().mutex);
    registry().placed[field] = PlacedCaret{std::move(text), caret};
}

std::optional<std::size_t> placed_text_caret(const void* field, std::string_view text) {
    std::lock_guard<std::mutex> lock(registry().mutex);
    auto it = registry().placed.find(field);
    if (it == registry().placed.end() || it->second.text != text) return std::nullopt;
    return it->second.caret;
}

bool text_submit(const void* field, std::string_view text) {
    std::vector<SubmitEntry> copy;
    {
        std::lock_guard<std::mutex> lock(registry().mutex);
        auto it = registry().submits.find(field);
        if (it == registry().submits.end()) return false;
        copy = it->second;
    }
    const std::string submitted{text};   // `text` is the field's own: a hook may set the field
    for (const auto& e : copy) (*e.cb)(submitted);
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

bool has_text_key_hook(const void* field, const input::KeyPress& kp) {
    if (text_key_name(kp).empty()) return false;
    const bool page = kp.key == input::keys::page_up || kp.key == input::keys::page_down;
    std::lock_guard<std::mutex> lock(registry().mutex);
    const auto it = registry().keys.find(field);
    return it != registry().keys.end()
        && std::ranges::any_of(it->second, [page](const KeyEntry& e) { return !page || e.keys == HookedKeys::ArrowsAndPages; });
}

core::Connection on_paste_image(const void* field, ImageCallback cb) {
    return registered(field, registry().images, std::move(cb));
}

bool image_pasted(const void* field, const input::PasteImage& image) {
    std::vector<ImageEntry> copy;
    {
        std::lock_guard<std::mutex> lock(registry().mutex);
        auto it = registry().images.find(field);
        if (it == registry().images.end()) return false;
        copy = it->second;
    }
    for (const auto& e : copy) (*e.cb)(image);
    return true;
}

std::string_view text_key_name(const input::KeyPress& kp) {
    return key_name_of(kp.key);
}

} // namespace prism::ui
