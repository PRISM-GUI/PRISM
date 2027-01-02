#include <prism/ui/widget_node.hpp>

namespace prism::ui::widget_node_detail {

void wire_on_change(Node& n, core::hub_detail::ReceiverList& changed) {
    n.on_change = [&changed](std::function<void()> cb) { return changed.connect_any(std::move(cb)); };
}

void record_fallback_box(WidgetNode& node) {
    node.draws.clear();
    node.overlay_draws.clear();
    const auto& vs = node_vs(node);
    auto bg = vs.hovered ? Color::rgba(70, 70, 80)
                         : Color::rgba(50, 50, 60);
    auto sz = node_allocated(node);
    node.draws.filled_rect(Rect{Point{X{0}, Y{0}}, sz}, bg);
}

} // namespace prism::ui::widget_node_detail

namespace prism::ui {

void adopt(WidgetNode& parent, WidgetNode& child) {
    child.mark->up = parent.mark.get();
    if (child.dirty || child.relayout) flag_up(parent.mark.get());
    if (child.mark->builds || builds_children(child)) {
        child.mark->builds = true;
        for (auto* m = child.mark->up; m && !m->builds; m = m->up) m->builds = true;
    }
    for (auto& c : child.children) adopt(child, c);
}

std::pair<ItemIndex, ItemIndex> compute_visible_range(
    ItemCount item_count, Height item_height, DY scroll_offset,
    Height viewport_h, ItemCount overscan) {
    if (item_count.raw() == 0 || item_height.raw() <= 0.f)
        return {ItemIndex{0}, ItemIndex{0}};

    // A viewport squeezed below nothing, or a scroll offset past the last row (clamped against
    // that viewport), must still give start <= end <= count: callers reserve end - start.
    const auto at_least_0 = [](float v) { return std::isfinite(v) ? std::max(0.f, v) : 0.f; };
    const float h = item_height.raw();
    const float scroll = at_least_0(scroll_offset.raw());
    const float count = static_cast<float>(item_count.raw());
    const auto first_visible = static_cast<size_t>(std::min(scroll / h, count));
    const auto last_visible = static_cast<size_t>(std::min(std::ceil((scroll + at_least_0(viewport_h.raw())) / h), count));

    size_t end = std::min(last_visible + overscan.raw(), item_count.raw());
    size_t start = std::min(first_visible >= overscan.raw() ? first_visible - overscan.raw() : 0, end);

    return {ItemIndex{start}, ItemIndex{end}};
}

void make_disableable(WidgetNode& wn, std::function<bool()> on) {
    wn.enabled = std::move(on);
    if (wn.record)
        wn.record = [inner = std::move(wn.record), on = wn.enabled](WidgetNode& n) {
            inner(n);
            if (!on()) fade(n.draws, disabled_alpha);
        };
    if (!wn.enabled()) fade(wn.draws, disabled_alpha);   // it usually recorded once already
}

void make_disableable(WidgetNode& wn, const std::vector<Enabler>& enablers) {
    std::vector<std::function<bool()>> gets;
    for (const auto& e : enablers) gets.push_back(e.get);
    make_disableable(wn, [gets = std::move(gets)] { return std::ranges::all_of(gets, [](const auto& g) { return g(); }); });
}

void make_visible_while(WidgetNode& wn, const std::vector<Enabler>& flags) {
    std::vector<std::function<bool()>> gets;
    for (const auto& e : flags) gets.push_back(e.get);
    wn.visible = [gets = std::move(gets)] { return std::ranges::all_of(gets, [](const auto& g) { return g(); }); };
}

} // namespace prism::ui
