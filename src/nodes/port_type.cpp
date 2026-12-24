#include <prism/nodes/port.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <fmt/format.h>
#include <map>
#include <mutex>
#include <optional>
#include <utility>

namespace prism::nodes {

namespace {

struct Entry {
    TypeKey key;
    std::string cpp_type;   // empty until a type asks for the key
    std::size_t slot;
    std::function<std::string(const std::any&)> formatter;
};

using KeyMap = std::map<std::string, Entry, std::less<>>;
using Node = KeyMap::value_type;

struct Registry {
    std::mutex mutex;
    KeyMap keys;
    std::vector<Node*> by_key;
};

Registry& registry() {
    static Registry r;
    return r;
}

Node* node_at(Registry& r, TypeKey key) {
    return key >= 1 && key <= r.by_key.size() ? r.by_key[key - 1] : nullptr;
}

std::optional<std::size_t> builtin_slot(std::string_view name) {
    constexpr std::array<std::pair<std::string_view, std::size_t>, 5> slots{{
        {"waveform", 0},
        {"number", 1},
        {"boolean", 2},
        {"integer", 3},
        {"text", 4},
    }};
    for (const auto& [type, slot] : slots) {
        if (type == name) return slot;
    }
    return std::nullopt;
}

// The byte offset just past `count` code points of `text`, so a cut never splits a character.
std::size_t utf8_prefix(const std::string& text, std::size_t count) {
    std::size_t at = 0;
    for (std::size_t seen = 0; seen < count && at < text.size(); ++seen) {
        const auto lead = static_cast<unsigned char>(text[at]);
        at += lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    }
    return std::min(at, text.size());
}

std::string quote_and_cut(const std::string& text) {
    constexpr std::size_t shown = 24;
    const std::size_t cut = utf8_prefix(text, shown);
    if (cut == text.size()) return '"' + text + '"';
    return '"' + text.substr(0, cut) + "…";
}

std::string waveform_text(const std::vector<double>& samples) {
    double peak = 0.0;
    for (const double sample : samples) {
        peak = std::max(peak, std::abs(sample));
    }
    return fmt::format("{} samples · peak {:.2f}", samples.size(), peak);
}

// A value of another type shows the fallback: a probe never throws.
template <class T, class Fn>
std::function<std::string(const std::any&)> guarded(std::string fallback, Fn fn) {
    return [fallback = std::move(fallback), fn](const std::any& v) -> std::string {
        const auto* value = std::any_cast<T>(&v);
        return value ? fn(*value) : fallback;
    };
}

std::function<std::string(const std::any&)> builtin_formatter(std::string_view name) {
    const std::string fallback{name};
    if (name == "number") return guarded<double>(fallback, [](double n) { return fmt::format("{:.3g}", n); });
    if (name == "integer") return guarded<int>(fallback, [](int n) { return fmt::format("{}", n); });
    if (name == "boolean") return guarded<bool>(fallback, [](bool b) { return std::string(b ? "true" : "false"); });
    if (name == "text") return guarded<std::string>(fallback, quote_and_cut);
    if (name == "waveform") return guarded<std::vector<double>>(fallback, waveform_text);
    return {};
}

TypeKey register_type(Registry& r, std::string_view name) {
    const std::size_t slot = builtin_slot(name).value_or(wire_slots - 1);

    const auto key = static_cast<TypeKey>(r.by_key.size() + 1);
    auto it = r.keys.emplace(std::string(name), Entry{key, {}, slot, builtin_formatter(name)}).first;
    r.by_key.push_back(&*it);
    return key;
}

Node& node_named(Registry& r, std::string_view name) {
    const auto it = r.keys.find(name);
    return it != r.keys.end() ? *it : *node_at(r, register_type(r, name));
}

// What the second C++ type of one name is kept under; shown as `name`, which ends at the NUL.
std::string clashing_name(std::string_view name, std::string_view cpp_type) {
    return std::string(name) + '\0' + std::string(cpp_type);
}

std::string_view shown_name(const Node& node) { return std::string_view(node.first).substr(0, node.first.find('\0')); }

} // namespace

TypeKey type_key(std::string_view name) {
    auto& r = registry();
    std::lock_guard lock(r.mutex);
    return node_named(r, name).second.key;
}

// The types are compared by name: a Python extension has type_info objects of its own.
TypeKey type_key(std::string_view name, const std::type_info& type) {
    auto& r = registry();
    std::lock_guard lock(r.mutex);
    auto& entry = node_named(r, name).second;
    if (entry.cpp_type.empty()) entry.cpp_type = type.name();
    if (entry.cpp_type == type.name()) return entry.key;
    return node_named(r, clashing_name(name, type.name())).second.key;
}

std::string_view type_name(TypeKey key) {
    auto& r = registry();
    std::lock_guard lock(r.mutex);
    const Node* node = node_at(r, key);
    return node ? shown_name(*node) : std::string_view{};
}

std::size_t wire_slot(TypeKey key) {
    auto& r = registry();
    std::lock_guard lock(r.mutex);
    const Node* node = node_at(r, key);
    return node ? node->second.slot : 0;
}

void set_formatter(TypeKey key, std::function<std::string(const std::any&)> formatter) {
    auto& r = registry();
    std::lock_guard lock(r.mutex);
    if (Node* node = node_at(r, key)) node->second.formatter = std::move(formatter);
}

void set_default_formatter(TypeKey key, std::function<std::string(const std::any&)> formatter) {
    auto& r = registry();
    std::lock_guard lock(r.mutex);
    Node* node = node_at(r, key);
    if (node && !node->second.formatter) node->second.formatter = std::move(formatter);
}

std::string format_value(TypeKey key, const std::any& value) {
    auto& r = registry();
    std::function<std::string(const std::any&)> formatter;
    std::string name;
    {
        std::lock_guard lock(r.mutex);
        const Node* node = node_at(r, key);
        if (!node) return {};
        name = shown_name(*node);
        formatter = node->second.formatter;
    }
    // The formatter runs outside the mutex: it is app code and may call back into this registry.
    return formatter && value.has_value() ? formatter(value) : name;
}

} // namespace prism::nodes
