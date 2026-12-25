#include <prism/nodes/diagram.hpp>

// Graph::emplace builds a card's view hook, which needs the complete ViewBuilder (and so WidgetTree).
#include <prism/app/widget_tree.hpp>
#include <prism/ui/delegate.hpp>

#include <algorithm>
#include <deque>
#include <limits>
#include <stdexcept>

namespace prism::nodes {

namespace {

ui::Label<> flat_label(std::string text) { return {.value = std::move(text), .wrap = false, .flat = true}; }

// A card's body: the subtitle, when it has one, then its lines. No ports.
struct CardBody {
    core::Field<ui::Label<>> subtitle;
    std::deque<core::Field<ui::Label<>>> lines;   // a deque: the widgets point at them
    CardBody(std::string text, const std::vector<std::string>& more) : subtitle(flat_label(std::move(text))) {
        for (const auto& line : more) lines.emplace_back(flat_label(line));
    }
    std::vector<Port*> ports() { return {}; }
    void view(app::ViewBuilder& vb) {
        if (!subtitle.get().value.empty()) vb.widget(subtitle);
        for (auto& line : lines) vb.widget(line);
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
    const CardId id = graph_.emplace<CardBody>({.title = opt.title, .family = opt.family, .at = opt.at, .tooltip = opt.tooltip, .shape = opt.shape, .title_only = opt.title_only()},
                                              opt.subtitle, opt.lines);
    cards_.emplace(id, std::move(opt));
    return id;
}

GroupId Diagram::add_group(std::string title, GroupId parent, std::optional<TidyDirection> direction) {
    const GroupId id = static_cast<GroupId>(groups_.size() + 1);
    groups_.emplace(id, GroupRecord{std::move(title), groups_.contains(parent) ? parent : 0, direction});
    changed();
    return id;
}

void Diagram::link(CardId from, CardId to, int weight) {
    if (!cards_.contains(from) || !cards_.contains(to)) return;
    roles_.reset();
    weight = std::max(weight, 1);
    const auto mine = std::ranges::find_if(links_, [&](const LinkRecord& l) { return l.by_link && l.from == from && l.to == to; });
    if (mine == links_.end())
        links_.push_back({next_link_++, from, to, weight, {}, true});
    else if (mine->weight == weight)
        return;
    else
        mine->weight = weight;
    changed();
}

LinkId Diagram::connect(CardId from, CardId to, LinkOptions opt) {
    if (!cards_.contains(from) || !cards_.contains(to)) return 0;
    roles_.reset();
    links_.push_back({next_link_, from, to, 1, std::move(opt), false});
    add_step({.link = next_link_, .from = from, .to = to, .text = links_.back().opt.label});
    return next_link_++;
}

void Diagram::copy_from(const Diagram& from) {
    if (&from == this) return;
    clear();
    std::map<CardId, CardId> cards;
    for (const CardId id : from.cards()) {
        auto opt = from.card(id);
        opt.at = from.position(id);
        cards.emplace(id, add(std::move(opt)));
    }
    groups_ = from.groups_;   // their ids are what the cards name
    std::map<LinkId, LinkId> ids;
    for (auto link : from.links_) {
        ids.emplace(link.id, next_link_);
        link = {next_link_++, cards.at(link.from), cards.at(link.to), link.weight, link.opt, link.by_link};
        links_.push_back(std::move(link));
    }
    for (auto step : from.steps_) {
        if (const auto id = ids.find(step.link); id != ids.end()) step.link = id->second;
        if (const auto id = cards.find(step.from); id != cards.end()) step.from = id->second;
        if (const auto id = cards.find(step.to); id != cards.end()) step.to = id->second;
        steps_.push_back(std::move(step));
    }
    sequence_ = from.sequence_;
    dependencies_ = from.dependencies_;
    roles_.reset();
    direction_ = from.direction_;
    legend_ = from.legend_;
    if (from.graph_.tidy_requested()) {   // not done yet: no board has shown it
        std::map<CardId, int> pinned;
        for (const auto& [id, column] : from.pinned_)
            if (const auto mine = cards.find(id); mine != cards.end()) pinned.emplace(mine->second, column);
        tidy(std::move(pinned));
    }
    changed();
}

void Diagram::changed() {
    ++revision_;
    graph_.layout.set(graph_.layout.get() + 1);
}

void Diagram::add_step(SequenceStep step) {
    steps_.push_back(std::move(step));
    changed();
}

void Diagram::set_sequence(bool on) {
    if (on == sequence_) return;
    sequence_ = on;
    changed();
}

void Diagram::set_legend(Legend legend) {
    if (legend == legend_) return;
    legend_ = std::move(legend);
    changed();
}

void Diagram::set_dependencies(bool on) {
    if (on == dependencies_) return;
    dependencies_ = on;
    roles_.reset();
    changed();
}

const std::map<LinkId, LinkRole>& Diagram::link_roles() const {
    if (roles_) return *roles_;
    roles_.emplace();
    if (!dependencies_) return *roles_;
    std::map<CardId, std::size_t> index;
    for (const CardId id : graph_.nodes()) index.emplace(id, index.size());
    std::vector<Dependency> uses;
    for (const auto& l : links_) uses.push_back({index.at(l.from), index.at(l.to), l.weight});
    const auto roles = dependency_roles(dependency_ranks(index.size(), uses), uses);
    for (std::size_t i = 0; i < links_.size(); ++i) roles_->emplace(links_[i].id, roles[i]);
    return *roles_;
}

void Diagram::add_note(std::string text, CardId from, CardId to, NoteSide side) {
    add_step({.kind = SequenceStep::Kind::note, .from = from, .to = to, .text = std::move(text), .side = side});
}

void Diagram::open_frame(std::string title) { add_step({.kind = SequenceStep::Kind::frame, .text = std::move(title)}); }
void Diagram::add_section(std::string title) { add_step({.kind = SequenceStep::Kind::section, .text = std::move(title)}); }
void Diagram::close_frame() { add_step({.kind = SequenceStep::Kind::end}); }

const LinkOptions& Diagram::link_options(LinkId id) const {
    const auto it = std::ranges::find(links_, id, &LinkRecord::id);
    if (it == links_.end()) throw std::out_of_range("Diagram::link_options: unknown link");
    return it->opt;
}

std::vector<LinkId> Diagram::links_between(CardId from, CardId to) const {
    std::vector<LinkId> out;
    for (const auto& l : links_)
        if (l.from == from && l.to == to) out.push_back(l.id);
    return out;
}

int Diagram::weight(CardId from, CardId to) const {
    const auto pair = [&](const LinkRecord& l) { return l.from == from && l.to == to; };
    const auto mine = std::ranges::find_if(links_, [&](const LinkRecord& l) { return l.by_link && pair(l); });
    if (mine != links_.end()) return mine->weight;
    const auto any = std::ranges::find_if(links_, pair);
    return any == links_.end() ? 0 : any->weight;
}

void Diagram::select(CardId id) {
    if (!cards_.contains(id)) return;
    selected_card_ = id;
    selected_.reset();
    changed();
}

void Diagram::set_card_emphasis(CardId id, Emphasis emphasis) {
    const auto it = cards_.find(id);
    if (it == cards_.end() || it->second.emphasis == emphasis) return;
    it->second.emphasis = emphasis;
    changed();
}

void Diagram::set_link_emphasis(LinkId id, Emphasis emphasis) {
    const auto it = std::ranges::find(links_, id, &LinkRecord::id);
    if (it == links_.end() || it->opt.emphasis == emphasis) return;
    it->opt.emphasis = emphasis;
    changed();
}

std::vector<TidyLink> Diagram::tidy_links(const LabelSize& label_size) const {
    std::vector<TidyLink> out;
    for (const auto& l : links_) out.push_back({l.from, l.to, l.weight, l.opt.span, l.opt.label.empty() ? core::Size{} : label_size(l.opt.label)});
    return out;
}

std::vector<GroupId> Diagram::groups_around(CardId id) const {
    std::vector<GroupId> out;
    for (auto at = groups_.find(cards_.at(id).group); at != groups_.end(); at = groups_.find(at->second.parent)) out.push_back(at->first);
    return out;
}

TidyDirection Diagram::direction_between(CardId from, CardId to) const {
    const auto around = groups_around(from), other = groups_around(to);
    auto shared = std::ranges::find_if(around, [&](GroupId g) { return std::ranges::contains(other, g); });
    shared = std::find_if(shared, around.end(), [&](GroupId g) { return groups_.at(g).direction.has_value(); });
    return shared == around.end() ? direction_ : *groups_.at(*shared).direction;
}

void Diagram::set_direction(TidyDirection direction) {
    if (direction == direction_) return;
    direction_ = direction;
    changed();
}

void Diagram::clear() {
    for (const auto id : graph_.nodes()) graph_.remove(id);
    cards_.clear();
    links_.clear();
    roles_.reset();
    groups_.clear();
    steps_.clear();
    selected_.reset();
    selected_card_.reset();
    pinned_.clear();
    changed();
}

std::vector<CardId> Diagram::cards() const { return graph_.nodes(); }

void Diagram::tidy(std::map<CardId, int> pinned_column) {
    pinned_ = std::move(pinned_column);
    graph_.request_tidy();
}

std::map<CardId, core::Point> Diagram::tidy_places(const std::map<CardId, core::Size>& sizes, const LabelSize& label_size) const {
    // A folder of files that do not import each other would be one long column: a grid instead.
    TidyInput input{graph_.nodes(), tidy_links(label_size), sizes, pinned_, direction_};
    input.dependencies = dependencies_;
    for (const auto& [id, card] : cards_) input.group_of[id] = card.group;
    for (const auto& [id, group] : groups_) input.parent_of[id] = group.parent;
    for (const auto& [id, group] : groups_)
        if (group.direction) input.direction_of[id] = *group.direction;
    const auto placed = sequence_ ? sequence_heads(input.nodes, sizes, steps_) : tidy_layout(input, TidySpacing{.wrap_aspect = 1.f});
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

void Diagram::link_pressed(LinkId id) const {
    const auto call = on_link_click;
    if (call) call(id);
}

void Diagram::activate(CardId id) const {
    const auto call = on_activate;
    if (call) call(id);
}

} // namespace prism::nodes
