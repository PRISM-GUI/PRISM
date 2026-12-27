#include <prism/app/code_names.hpp>

#include <prism/ui/widget_node.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <utility>

namespace prism::app {

const std::string* CodeNames::keep(std::string text) {
    std::lock_guard lock(mutex_);
    return &*texts_.insert(std::move(text)).first;
}

void CodeNames::name(const void* shown, Kind kind, std::string text) {
    const auto* kept = keep(std::move(text));
    std::lock_guard lock(mutex_);
    named(kind).insert_or_assign(shown, kept);
}

void CodeNames::name_unnamed(const void* shown, Kind kind, std::string text) {
    const auto* kept = keep(std::move(text));
    std::lock_guard lock(mutex_);
    named(kind).emplace(shown, kept);
}

const std::string* CodeNames::of(const void* shown, Kind kind) {
    std::lock_guard lock(mutex_);
    const auto& all = named(kind);
    const auto found = all.find(shown);
    return found == all.end() ? nullptr : found->second;
}

namespace {
const char* asked_file() {
    const char* const picture = std::getenv("PRISM_SCREENSHOT");
    const char* const list = std::getenv("PRISM_SCREENSHOT_WIDGETS");
    return picture && *picture && list && *list ? list : nullptr;
}

std::string as_json(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) < 0x20) out += fmt::format("\\u{:04x}", static_cast<int>(c));
        else out += c;
    }
    return out + '"';
}

struct Box {
    float left = 0.f, top = 0.f, right = 0.f, bottom = 0.f;
    [[nodiscard]] bool is_empty() const { return right <= left || bottom <= top; }
};

Box around_both(const Box& a, const Box& b) {
    if (a.is_empty() || b.is_empty()) return a.is_empty() ? b : a;
    return {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}

// A block with no layout of its own has the place of what it holds: the layout gives it none.
Box box_of(const ui::WidgetNode& node) {
    if (ui::is_hidden(node)) return {};
    if (node.arranged_extent == core::Size{} && !node.children.empty())
        return std::accumulate(node.children.begin(), node.children.end(), Box{},
                               [](const Box& all, const ui::WidgetNode& child) { return around_both(all, box_of(child)); });
    const auto rect = ui::laid_out_rect(node);
    const float x = rect.origin.x.raw(), y = rect.origin.y.raw();
    return {x, y, x + rect.extent.w.raw(), y + rect.extent.h.raw()};
}

Box common(const Box& a, const Box& b) {
    return {std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom)};
}

// `around`: what can be seen there; a scrolled area shows a part of what it holds. `above`: the title bar's height.
void list_widgets(const ui::WidgetNode& node, const Box& around, float above, std::string& out) {
    const Box seen = common(box_of(node), around);
    if (seen.is_empty()) return;
    if (node.in_code)
        out += fmt::format("{}\n  {{\"code\": {}, \"x\": {:.1f}, \"y\": {:.1f}, \"width\": {:.1f}, \"height\": {:.1f}}}", out.empty() ? "" : ",",
                           as_json(*node.in_code), seen.left, seen.top + above, seen.right - seen.left, seen.bottom - seen.top);
    for (const auto& child : node.children) list_widgets(child, seen, above, out);
}
} // namespace

#if defined(__unix__) || defined(__APPLE__) || defined(_WIN32)
CodeNames* code_names() {
    static CodeNames names;
    return asked_file() ? &names : nullptr;
}
#endif

std::string widget_list(const ui::WidgetNode& root, core::Height title_bar) {
    const float above = title_bar.raw();
    Box window = box_of(root);
    std::string widgets;
    window.top -= above;   // the menus may lie in the title bar
    list_widgets(root, window, above, widgets);
    return fmt::format("{{\"width\": {:.0f}, \"height\": {:.0f}, \"widgets\": [{}]}}\n", window.right, window.bottom + above, widgets);
}

void write_asked_widget_list(const ui::WidgetNode& root, core::Height title_bar) {
    const char* const file = asked_file();
    if (!file) return;
    const std::string text = widget_list(root, title_bar);
    std::FILE* const out = std::fopen(file, "wb");
    const bool is_written = out && std::fwrite(text.data(), 1, text.size(), out) == text.size();
    if (out) std::fclose(out);
    if (!is_written) std::fprintf(stderr, "prism: no list of the widgets in %s\n", file);
}

} // namespace prism::app
