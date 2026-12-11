#include <prism/nodes/diagram.hpp>

// Graph::emplace builds a card's view hook, which needs the complete ViewBuilder (and so WidgetTree).
#include <prism/app/widget_tree.hpp>
#include <prism/ui/delegate.hpp>

#include <algorithm>
#include <limits>

namespace prism::nodes {

namespace {

// A card's body: the subtitle, when it has one. No ports.
struct CardBody {
    core::Field<ui::Label<>> subtitle;
    explicit CardBody(std::string text)
        : subtitle(ui::Label<>{.value = std::move(text), .wrap = false, .flat = true}) {}
    std::vector<Port*> ports() { return {}; }
    void view(app::ViewBuilder& vb) {
        if (!subtitle.get().value.empty()) vb.widget(subtitle);
    }
};

core::Point top_left(const std::map<CardId, core::Point>& at) {
    core::Point out{core::X{std::numeric_limits<float>::max()}, core::Y{std::numeric_limits<float>::max()}};
    for (const auto& [id, p] : at) out = {std::min(out.x, p.x), std::min(out.y, p.y)};
    return out;
}

} // namespace

Diagram::Diagram() = default;
Diagram::~Diagram() = default;

CardId Diagram::add(CardOptions opt) {
    const CardId id = graph_.emplace<CardBody>({.title = opt.title, .family = opt.family, .at = opt.at, .tooltip = opt.tooltip}, opt.subtitle);
    cards_.emplace(id, std::move(opt));
    return id;
}

void Diagram::link(CardId from, CardId to, int weight) {
    if (!cards_.contains(from) || !cards_.contains(to)) return;
    weight = std::max(weight, 1);
    for (auto& l : links_)
        if (l.from == from && l.to == to) {
            if (l.weight == weight) return;
            l.weight = weight;
            graph_.layout.set(graph_.layout.get() + 1);
            return;
        }
    links_.push_back({from, to, weight});
    graph_.layout.set(graph_.layout.get() + 1);
}

int Diagram::weight(CardId from, CardId to) const {
    for (const auto& l : links_)
        if (l.from == from && l.to == to) return l.weight;
    return 0;
}

void Diagram::clear() {
    for (const auto id : graph_.nodes()) graph_.remove(id);
    cards_.clear();
    links_.clear();
    pinned_.clear();
    graph_.layout.set(graph_.layout.get() + 1);
}

std::vector<CardId> Diagram::cards() const { return graph_.nodes(); }

void Diagram::tidy(std::map<CardId, int> pinned_column) {
    pinned_ = std::move(pinned_column);
    graph_.request_tidy();
}

std::map<CardId, core::Point> Diagram::tidy_places(const std::map<CardId, core::Size>& sizes) const {
    // A folder of files that do not import each other would be one long column: a grid instead.
    const auto placed = tidy_layout(TidyInput{graph_.nodes(), links_, sizes, pinned_},
                                    TidySpacing{.wrap_aspect = 1.f});
    std::map<CardId, core::Point> now;
    for (const auto id : graph_.nodes()) now.emplace(id, graph_.position(id));
    const core::Offset shift = top_left(now) - core::Point{};
    std::map<CardId, core::Point> out;
    for (const auto& [id, p] : placed) out.emplace(id, p + shift);
    return out;
}

void Diagram::pressed(CardId id, int clicks) const {
    if (clicks >= 2) return activate(id);
    const auto call = on_click;   // a copy: the callback may reassign on_click or rebuild the diagram
    if (call) call(id);
}

void Diagram::activate(CardId id) const {
    const auto call = on_activate;
    if (call) call(id);
}

} // namespace prism::nodes
