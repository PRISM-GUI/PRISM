#include <prism/nodes/dependency_order.hpp>
#include <prism/nodes/tidy.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace prism::nodes {

namespace tidy_detail {

constexpr float label_clearance = 24.f;   // both sides of a label together: some of its wire shows, and the arrow's head

using Neighbours = std::vector<std::vector<std::size_t>>;

struct Wiring {
    Neighbours ins, outs; // node index → the node indices wired into it, out of it
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> spans;   // of the wires over one column, either way round
    std::size_t span(std::size_t a, std::size_t b) const {
        if (spans.empty()) return 1;
        const auto at = spans.find(std::minmax(a, b));
        return at == spans.end() ? 1 : at->second;
    }
};

struct Columns {
    std::vector<std::vector<std::size_t>> cards; // column → node indices, top to bottom
    std::vector<std::size_t> wired;              // column → how many of its cards have wires
};

core::Size size_of(const std::map<NodeId, core::Size>& sizes, NodeId id) {
    const auto at = sizes.find(id);
    return at == sizes.end() ? core::Size{} : at->second;
}

bool has_wires(const Wiring& wiring, std::size_t node) {
    return !wiring.ins[node].empty() || !wiring.outs[node].empty();
}

Neighbours reversed(const Neighbours& neighbours) {
    Neighbours out(neighbours.size());
    for (std::size_t from = 0; from < neighbours.size(); ++from)
        for (const std::size_t to : neighbours[from]) out[to].push_back(from);
    return out;
}

// Depth-first from the nodes in order; an edge into a node still on the stack closes a cycle, so
// it is turned around. The stack is explicit: a chain of 100k cards must not run out of C++ frames.
Neighbours without_cycles(const Neighbours& outs) {
    enum class Mark : char { fresh, open, done };
    struct Frame {
        std::size_t node, next;   // next: the index in outs[node] still to look at
    };
    std::vector<Mark> mark(outs.size(), Mark::fresh);
    Neighbours out(outs.size());
    std::vector<Frame> stack;
    const auto open = [&](std::size_t node) {
        mark[node] = Mark::open;
        stack.push_back({node, 0});
    };
    for (std::size_t root = 0; root < outs.size(); ++root) {
        if (mark[root] != Mark::fresh) continue;
        open(root);
        while (!stack.empty()) {
            const auto [node, next] = stack.back();
            if (next == outs[node].size()) {
                mark[node] = Mark::done;
                stack.pop_back();
                continue;
            }
            ++stack.back().next;
            const std::size_t to = outs[node][next];
            if (mark[to] == Mark::open) {
                out[to].push_back(node);
                continue;
            }
            out[node].push_back(to);
            if (mark[to] == Mark::fresh) open(to);
        }
    }
    return out;
}

// The links that run forward and that no others imply, and those cut from a circle turned around.
Neighbours by_dependency(std::size_t count, const std::vector<Dependency>& links) {
    const auto ranks = dependency_ranks(count, links);
    const auto roles = dependency_roles(ranks, links);
    Neighbours out(count);
    for (std::size_t i = 0; i < links.size(); ++i) {
        const auto& [from, to, weight] = links[i];
        if (roles[i] == LinkRole::needed) out[from].push_back(to);
        if (roles[i] == LinkRole::backward) out[to].push_back(from);
    }
    return out;
}

Wiring read(const TidyInput& input) {
    std::map<NodeId, std::size_t> index;
    for (std::size_t i = 0; i < input.nodes.size(); ++i) index[input.nodes[i]] = i;

    Wiring out;
    Neighbours outs(input.nodes.size());
    std::vector<Dependency> uses;
    for (const TidyLink& link : input.links) {
        const auto from = index.find(link.from);
        const auto to = index.find(link.to);
        if (from == index.end() || to == index.end() || link.from == link.to) continue;
        outs[from->second].push_back(to->second);
        uses.push_back({from->second, to->second, link.weight});
        if (link.span <= 1) continue;
        auto& span = out.spans[std::minmax(from->second, to->second)];
        span = std::max(span, static_cast<std::size_t>(std::min(link.span, max_span)));
    }
    out.outs = input.dependencies ? by_dependency(input.nodes.size(), uses) : without_cycles(outs);
    out.ins = reversed(out.outs);
    return out;
}

// Kahn's order over the wires: a node's depth is a wire's span past its deepest source. The wiring is
// acyclic by now.
std::vector<std::size_t> depths(const Wiring& wiring) {
    std::vector<std::size_t> pending(wiring.ins.size());
    for (std::size_t i = 0; i < pending.size(); ++i) pending[i] = wiring.ins[i].size();

    std::vector<std::size_t> ready;
    for (std::size_t i = 0; i < pending.size(); ++i)
        if (pending[i] == 0) ready.push_back(i);

    std::vector<std::size_t> depth(wiring.ins.size(), 0);
    for (std::size_t next = 0; next < ready.size(); ++next) {
        const std::size_t from = ready[next];
        for (const std::size_t to : wiring.outs[from]) {
            depth[to] = std::max(depth[to], depth[from] + wiring.span(from, to));
            if (--pending[to] == 0) ready.push_back(to);
        }
    }
    return depth;
}

// simplify: the first pinned node (in `nodes` order) sets the shift of the whole drawing and the
// other pinned nodes just take their own column, even where that breaks a wire's direction; solve
// the pins together if two pinned nodes ever need to constrain each other.
std::vector<std::size_t> pinned_depths(const TidyInput& input, const Wiring& wiring) {
    const std::vector<std::size_t> depth = depths(wiring);
    const auto pin = [&](std::size_t i) {
        const auto at = input.pinned_column.find(input.nodes[i]);
        return at == input.pinned_column.end() ? std::nullopt : std::optional{at->second};
    };
    std::vector<int> column(depth.size());
    int shift = 0;
    bool anchored = false;
    for (std::size_t i = 0; i < depth.size(); ++i)
        if (const auto at = pin(i); at && !anchored) {
            shift = *at - static_cast<int>(depth[i]);
            anchored = true;
        }
    for (std::size_t i = 0; i < depth.size(); ++i)
        column[i] = pin(i).value_or(static_cast<int>(depth[i]) + shift);

    int first = 0;
    bool any = false;
    for (std::size_t i = 0; i < column.size(); ++i)
        if (has_wires(wiring, i) || pin(i)) {
            first = any ? std::min(first, column[i]) : column[i];
            any = true;
        }
    std::vector<std::size_t> out(column.size());
    for (std::size_t i = 0; i < column.size(); ++i)
        out[i] = static_cast<std::size_t>(std::max(column[i], first) - first);
    for (std::size_t i = 0; i < out.size(); ++i)
        if (!has_wires(wiring, i) && !pin(i)) out[i] = 0;
    return out;
}

Columns columns_of(const Wiring& wiring, const std::vector<std::size_t>& depth) {
    Columns out;
    const std::size_t count =
        depth.empty() ? 0 : *std::ranges::max_element(depth) + 1;
    out.cards.resize(count);
    out.wired.assign(count, 0);
    for (std::size_t i = 0; i < depth.size(); ++i)
        if (has_wires(wiring, i)) {
            out.cards[depth[i]].push_back(i);
            ++out.wired[depth[i]];
        }
    for (std::size_t i = 0; i < depth.size(); ++i)
        if (!has_wires(wiring, i)) out.cards[depth[i]].push_back(i);
    return out;
}

float median(std::vector<std::size_t> positions) {
    std::ranges::sort(positions);
    const std::size_t middle = positions.size() / 2;
    if (positions.size() % 2 == 1) return static_cast<float>(positions[middle]);
    return (static_cast<float>(positions[middle - 1]) + static_cast<float>(positions[middle])) / 2.f;
}

// Each card's place among `reference`; a card with no neighbour there keeps its own place.
// simplify: that own place is a rank here, not among `reference`, so such cards only hold their
// order against each other; take their key from the other neighbour column if that looks wrong.
std::vector<float> crossings_key(std::span<const std::size_t> column,
                                 const std::vector<std::size_t>& reference,
                                 const Neighbours& neighbours) {
    std::vector<float> out;
    for (std::size_t place = 0; place < column.size(); ++place) {
        std::vector<std::size_t> nearby;
        for (const std::size_t node : neighbours[column[place]]) {
            const auto at = std::ranges::find(reference, node);
            if (at != reference.end())
                nearby.push_back(static_cast<std::size_t>(std::distance(reference.begin(), at)));
        }
        out.push_back(nearby.empty() ? static_cast<float>(place) : median(nearby));
    }
    return out;
}

void order(std::span<std::size_t> column, const std::vector<std::size_t>& reference,
           const Neighbours& neighbours) {
    const std::vector<float> key = crossings_key(column, reference, neighbours);
    std::vector<std::pair<float, std::size_t>> cards;
    for (std::size_t place = 0; place < column.size(); ++place)
        cards.emplace_back(key[place], column[place]);
    std::ranges::stable_sort(cards, {}, [](const auto& card) { return card.first; });
    for (std::size_t place = 0; place < column.size(); ++place) column[place] = cards[place].second;
}

void reduce_crossings(Columns& columns, const Wiring& wiring) {
    // A card with no wires has no place to sort by, so it keeps its place at the column's end.
    const auto wired = [&](std::size_t c) {
        return std::span{columns.cards[c]}.first(columns.wired[c]);
    };
    for (int sweep = 0; sweep < 4; ++sweep) {
        if (sweep % 2 == 0) {
            for (std::size_t c = 1; c < columns.cards.size(); ++c)
                order(wired(c), columns.cards[c - 1], wiring.ins);
            continue;
        }
        for (std::size_t c = columns.cards.size() - 1; c > 0; --c)
            order(wired(c - 1), columns.cards[c], wiring.outs);
    }
}

// One cell of a set of cards: its widest and tallest card.
core::Size cell_of(std::span<const std::size_t> cards, std::span<const core::Size> sizes) {
    float w = 0.f, h = 0.f;
    for (const std::size_t node : cards) {
        w = std::max(w, sizes[node].w.raw());
        h = std::max(h, sizes[node].h.raw());
    }
    return core::Size{core::Width{w}, core::Height{h}};
}

// The cards that stay in column `c`: all of them, or with wrap_aspect only the linked ones (the
// others go to the grid under the drawing).
// simplify: a column of many linked cards (a symbol with 40 callers) still stacks as one tall
// column: wrapping it would send wires across the cards of its own sub-columns. Route wires
// through the gaps between rows first if that column needs wrapping.
std::span<const std::size_t> staying(const Columns& columns, std::size_t c, TidySpacing spacing) {
    const std::span<const std::size_t> all{columns.cards[c]};
    return spacing.wrap_aspect > 0.f ? all.first(columns.wired[c]) : all;
}

// The cards with no links, when wrap_aspect sends them to the grid.
std::vector<std::size_t> loose(const Columns& columns, TidySpacing spacing) {
    std::vector<std::size_t> out;
    if (spacing.wrap_aspect <= 0.f) return out;
    for (std::size_t c = 0; c < columns.cards.size(); ++c)
        out.insert(out.end(), columns.cards[c].begin() + static_cast<std::ptrdiff_t>(columns.wired[c]),
                   columns.cards[c].end());
    return out;
}

// The fewest columns that make a grid of `cards` no taller than wrap_aspect times its width.
std::size_t grid_columns(std::span<const std::size_t> cards, std::span<const core::Size> sizes,
                         TidySpacing spacing) {
    const core::Size cell = cell_of(cards, sizes);
    const float row = cell.h.raw() + spacing.row_gap;
    const float across = cell.w.raw() + spacing.column_gap;
    for (std::size_t count = 1; count < cards.size(); ++count) {
        const std::size_t rows = (cards.size() + count - 1) / count;
        if (static_cast<float>(rows) * row <= spacing.wrap_aspect * static_cast<float>(count) * across)
            return count;
    }
    return std::max<std::size_t>(cards.size(), 1);
}

// By column, how far its cards stay from those of the one before: column_gap, or more for the labels of the links
// between the two, which lie along them.
std::vector<float> gaps_of(const TidyInput& input, const Columns& columns, TidySpacing spacing) {
    std::vector<float> out(columns.cards.size(), spacing.column_gap);
    std::map<NodeId, std::size_t> column;
    for (std::size_t c = 0; c < columns.cards.size(); ++c)
        for (const std::size_t node : columns.cards[c]) column[input.nodes[node]] = c;
    const bool down = input.direction == TidyDirection::top_to_bottom;
    for (const TidyLink& link : input.links) {
        const float along = down ? link.label.h.raw() : link.label.w.raw();
        const auto from = column.find(link.from), to = column.find(link.to);
        if (along <= 0.f || from == column.end() || to == column.end()) continue;
        const auto [first, last] = std::minmax(from->second, to->second);
        if (last - first == 1) out[last] = std::max(out[last], std::min(along, max_label_room) + label_clearance);
    }
    return out;
}

std::vector<core::X> column_x(const Columns& columns, std::span<const core::Size> sizes,
                              TidySpacing spacing, std::span<const float> gaps) {
    std::vector<core::X> out(columns.cards.size());
    for (std::size_t c = 1; c < out.size(); ++c) {
        const float widest = cell_of(staying(columns, c - 1, spacing), sizes).w.raw();
        out[c] = out[c - 1] + core::DX{widest + gaps[c]};
    }
    return out;
}

// Stacks `cards` from `top` down at `x`.
void stack(std::span<const std::size_t> cards, core::X x, core::Y top,
              std::span<const core::Size> sizes, float gap, std::vector<core::Point>& out) {
    for (const std::size_t node : cards) {
        out[node] = core::Point{x, top};
        top = top + core::DY{sizes[node].h.raw() + gap};
    }
}

float middle(core::Point at, core::Size size) { return at.y.raw() + size.h.raw() / 2.f; }

// The y that puts the middle of card `node` at the mean of its neighbours' middles, its own y when
// it has none.
float wanted_y(std::size_t node, const Neighbours& neighbours, std::span<const core::Size> sizes,
               std::span<const core::Point> at) {
    if (neighbours[node].empty()) return at[node].y.raw();
    float sum = 0.f;
    for (const std::size_t other : neighbours[node]) sum += middle(at[other], sizes[other]);
    return sum / static_cast<float>(neighbours[node].size()) - sizes[node].h.raw() / 2.f;
}

// The non-decreasing values nearest to `wanted` in least squares: neighbours out of order are
// pooled at their mean (https://en.wikipedia.org/wiki/Isotonic_regression).
std::vector<float> nearest_in_order(std::span<const float> wanted) {
    struct Pool {
        float sum;
        std::size_t count;
        float mean() const { return sum / static_cast<float>(count); }
    };
    std::vector<Pool> pools;
    for (const float value : wanted) {
        pools.push_back({value, 1});
        while (pools.size() > 1 && pools[pools.size() - 2].mean() > pools.back().mean()) {
            const Pool last = pools.back();
            pools.pop_back();
            pools.back().sum += last.sum;
            pools.back().count += last.count;
        }
    }
    std::vector<float> out;
    for (const Pool& pool : pools) out.insert(out.end(), pool.count, pool.mean());
    return out;
}

// Moves the cards of a column toward their neighbours, in their order and `gap` apart at least:
// taking what is above each card off its y leaves only the order to keep.
void align(std::span<const std::size_t> column, const Neighbours& neighbours, std::span<const core::Size> sizes,
           float gap, std::vector<core::Point>& at) {
    std::vector<float> above, wanted;
    float used = 0.f;
    for (const std::size_t node : column) {
        above.push_back(used);
        wanted.push_back(wanted_y(node, neighbours, sizes, at) - used);
        used += sizes[node].h.raw() + gap;
    }
    const std::vector<float> placed = nearest_in_order(wanted);
    for (std::size_t i = 0; i < column.size(); ++i) at[column[i]].y = core::Y{placed[i] + above[i]};
}

// Straightens the wires: each column in turn moves toward the columns before it, then toward those
// after it. The cards with no wires follow their column's last wired one.
void align_columns(const Columns& columns, const Wiring& wiring, std::span<const core::Size> sizes,
                   TidySpacing spacing, std::vector<core::Point>& at) {
    const std::size_t count = columns.cards.size();
    const auto wired = [&](std::size_t c) { return std::span{columns.cards[c]}.first(columns.wired[c]); };
    for (int sweep = 0; sweep < 4; ++sweep) {
        for (std::size_t c = 1; c < count; ++c) align(wired(c), wiring.ins, sizes, spacing.row_gap, at);
        for (std::size_t c = count; c-- > 0;) align(wired(c), wiring.outs, sizes, spacing.row_gap, at);
    }
    for (std::size_t c = 0; c < count; ++c) {
        if (columns.wired[c] == 0) continue;
        const std::size_t last = wired(c).back();
        stack(staying(columns, c, spacing).subspan(columns.wired[c]), at[last].x,
              at[last].y + core::DY{sizes[last].h.raw() + spacing.row_gap}, sizes, spacing.row_gap, at);
    }
}

// Under the lowest card that stays in a column, a gap further.
core::Y bottom_of(const Columns& columns, std::span<const core::Size> sizes, TidySpacing spacing,
                  std::span<const core::Point> at) {
    core::Y out{};
    for (std::size_t c = 0; c < columns.cards.size(); ++c)
        for (const std::size_t node : staying(columns, c, spacing))
            out = std::max(out, at[node].y + core::DY{sizes[node].h.raw() + spacing.row_gap});
    return out;
}

// `cards` in a grid from `top`, a row at a time, so their order reads left to right, top down.
void grid(std::span<const std::size_t> cards, core::Y top, std::span<const core::Size> sizes,
          TidySpacing spacing, std::vector<core::Point>& out) {
    const std::size_t across = grid_columns(cards, sizes, spacing);
    const core::Size cell = cell_of(cards, sizes);
    for (std::size_t i = 0; i < cards.size(); ++i) {
        const float column = static_cast<float>(i % across), row = static_cast<float>(i / across);
        out[cards[i]] = core::Point{core::X{column * (cell.w.raw() + spacing.column_gap)},
                                    top + core::DY{row * (cell.h.raw() + spacing.row_gap)}};
    }
}

std::vector<core::Point> places(const Columns& columns, const Wiring& wiring, std::span<const core::Size> sizes,
                                TidySpacing spacing, std::span<const float> gaps) {
    const std::vector<core::X> x = column_x(columns, sizes, spacing, gaps);
    std::vector<core::Point> out(sizes.size());
    for (std::size_t c = 0; c < columns.cards.size(); ++c)
        stack(staying(columns, c, spacing), x[c], core::Y{}, sizes, spacing.row_gap, out);
    align_columns(columns, wiring, sizes, spacing, out);
    grid(loose(columns, spacing), bottom_of(columns, sizes, spacing, out), sizes, spacing, out);
    return out;
}

core::Point top_left(std::span<const core::Point> points) {
    core::Point out = points.front();
    for (const core::Point at : points)
        out = {core::X{std::min(out.x.raw(), at.x.raw())},
               core::Y{std::min(out.y.raw(), at.y.raw())}};
    return out;
}

// Moves the laid-out cards so their bounding box starts where the cards' did.
std::vector<core::Point> anchored(std::span<const core::Point> placed, core::Point origin) {
    const core::Point start = top_left(placed);
    const core::Offset shift{origin.x - start.x, origin.y - start.y};
    std::vector<core::Point> out;
    out.reserve(placed.size());
    for (const core::Point at : placed) out.push_back(at + shift);
    return out;
}

core::Size transposed(core::Size s) { return core::Size{core::Width{s.h.raw()}, core::Height{s.w.raw()}}; }

core::Point transposed(core::Point p) { return core::Point{core::X{p.y.raw()}, core::Y{p.x.raw()}}; }

// A plain layout of `input`, ignoring its groups. Top to bottom is the layout of the transposed cards,
// transposed back.
std::map<NodeId, core::Point> flat_layout(const TidyInput& input, TidySpacing spacing) {
    const Wiring wiring = read(input);
    Columns columns = columns_of(wiring, pinned_depths(input, wiring));
    reduce_crossings(columns, wiring);

    std::vector<core::Size> cards;
    const bool down = input.direction == TidyDirection::top_to_bottom;
    for (const NodeId id : input.nodes) cards.push_back(down ? transposed(size_of(input.sizes, id)) : size_of(input.sizes, id));
    const std::vector<core::Point> placed = anchored(places(columns, wiring, cards, spacing, gaps_of(input, columns, spacing)), core::Point{});

    std::map<NodeId, core::Point> out;
    for (std::size_t i = 0; i < input.nodes.size(); ++i) out[input.nodes[i]] = down ? transposed(placed[i]) : placed[i];
    return out;
}

// What a group's frame adds around its cards.
struct Margin {
    float left = 0.f, top = 0.f, right = 0.f, bottom = 0.f;
};
constexpr Margin group_margin{group_padding, group_padding + group_title_band, group_padding, group_padding};

// A laid-out group: its size, and where each card inside it (at any depth) sits from its corner.
struct Block {
    core::Size size;
    std::map<NodeId, core::Point> cards;
};

// The groups of every card, outermost first; a group not in parent_of ends the chain, as no group.
using Chains = std::map<NodeId, std::vector<GroupId>>;

Chains chains_of(const TidyInput& input) {
    Chains out;
    for (const NodeId card : input.nodes) {
        std::vector<GroupId> chain;
        const auto own = input.group_of.find(card);
        GroupId group = own == input.group_of.end() ? 0 : own->second;
        for (std::size_t depth = 0; group != 0 && depth <= input.parent_of.size(); ++depth) {
            const auto up = input.parent_of.find(group);
            if (up == input.parent_of.end()) {
                chain.clear();
                break;
            }
            chain.push_back(group);
            group = up->second;
        }
        if (group != 0) chain.clear();   // a parent cycle never reaches the top level: no group
        std::ranges::reverse(chain);
        out[card] = std::move(chain);
    }
    return out;
}

struct Scope {
    const TidyInput& input;
    TidySpacing spacing;
    Chains chains;
    NodeId group_base;   // a group's node id at its parent's level: group_base + group
};

// The member of `level` that holds `card`: the card itself, or the child group of `level` it is
// in; nothing when `card` is not inside `level` at all.
std::optional<NodeId> member_of(const Scope& scope, GroupId level, NodeId card) {
    const auto found = scope.chains.find(card);
    if (found == scope.chains.end()) return std::nullopt;
    std::span<const GroupId> below{found->second};
    if (level != 0) {
        const auto at = std::ranges::find(below, level);
        if (at == below.end()) return std::nullopt;
        below = below.subspan(static_cast<std::size_t>(at - below.begin()) + 1);
    }
    return below.empty() ? card : scope.group_base + below.front();
}

std::vector<NodeId> members_of(const Scope& scope, GroupId level) {
    std::vector<NodeId> out;
    std::set<NodeId> seen;
    for (const NodeId card : scope.input.nodes)
        if (const auto member = member_of(scope, level, card); member && seen.insert(*member).second)
            out.push_back(*member);
    return out;
}

// The links of the level: each end lifted to its member; a link inside one member is that member's.
std::vector<TidyLink> lift_links(const Scope& scope, GroupId level) {
    std::vector<TidyLink> out;
    for (const TidyLink& link : scope.input.links) {
        const auto from = member_of(scope, level, link.from), to = member_of(scope, level, link.to);
        if (from && to && *from != *to) out.push_back({*from, *to, link.weight, link.span, link.label});
    }
    return out;
}

// The group `level` laid out, along `direction` unless it says its own.
Block block_of(const Scope& scope, GroupId level, TidyDirection direction);

core::Size grown(core::Size s, const Margin& m) {
    return core::Size{core::Width{s.w.raw() + m.left + m.right}, core::Height{s.h.raw() + m.top + m.bottom}};
}

// The members' places and sizes' bounding box: where the cards of a level end.
core::Size extent_of(const std::map<NodeId, core::Point>& placed, const std::map<NodeId, core::Size>& sizes) {
    float w = 0.f, h = 0.f;
    for (const auto& [id, at] : placed) {
        w = std::max(w, at.x.raw() + sizes.at(id).w.raw());
        h = std::max(h, at.y.raw() + sizes.at(id).h.raw());
    }
    return core::Size{core::Width{w}, core::Height{h}};
}

bool is_group(const Scope& scope, NodeId member) { return !scope.chains.contains(member); }

// The blocks of the groups among `members`, by member id.
std::map<NodeId, Block> child_blocks(const Scope& scope, std::span<const NodeId> members, TidyDirection direction) {
    std::map<NodeId, Block> out;
    for (const NodeId member : members)
        if (is_group(scope, member)) out.emplace(member, block_of(scope, member - scope.group_base, direction));
    return out;
}

std::map<NodeId, core::Size> member_sizes(const Scope& scope, std::span<const NodeId> members,
                                          const std::map<NodeId, Block>& children) {
    std::map<NodeId, core::Size> out;
    for (const NodeId member : members)
        out[member] = is_group(scope, member) ? children.at(member).size : size_of(scope.input.sizes, member);
    return out;
}

// A card at `at` in its level, or a child block's cards from its corner at `at`.
void compose(std::map<NodeId, core::Point>& out, NodeId member, core::Point at, const std::map<NodeId, Block>& children) {
    const auto child = children.find(member);
    if (child == children.end()) {
        out[member] = at;
        return;
    }
    for (const auto& [card, offset] : child->second.cards)
        out[card] = at + core::Offset{offset.x - core::X{}, offset.y - core::Y{}};
}

Block block_of(const Scope& scope, GroupId level, TidyDirection direction) {
    const auto own = scope.input.direction_of.find(level);
    if (own != scope.input.direction_of.end()) direction = own->second;
    const std::vector<NodeId> members = members_of(scope, level);
    const std::map<NodeId, Block> children = child_blocks(scope, members, direction);
    const std::map<NodeId, core::Size> sizes = member_sizes(scope, members, children);
    TidyInput flat{.nodes = members, .links = lift_links(scope, level), .sizes = sizes, .direction = direction, .dependencies = scope.input.dependencies};
    for (const auto& [card, column] : scope.input.pinned_column)
        if (sizes.contains(card)) flat.pinned_column[card] = column;
    const auto placed = flat_layout(flat, scope.spacing);

    const Margin margin = level == 0 ? Margin{} : group_margin;
    const core::Offset inside{core::DX{margin.left}, core::DY{margin.top}};
    Block out{grown(extent_of(placed, sizes), margin), {}};
    for (const auto& [member, at] : placed) compose(out.cards, member, at + inside, children);
    return out;
}

} // namespace tidy_detail

std::map<NodeId, core::Point> tidy_layout(const TidyInput& input, TidySpacing spacing) {
    if (input.nodes.empty()) return {};
    const NodeId base = *std::ranges::max_element(input.nodes) + 1;
    const tidy_detail::Scope scope{input, spacing, tidy_detail::chains_of(input), base};
    return tidy_detail::block_of(scope, 0, input.direction).cards;
}

std::map<NodeId, core::Point> tidy_layout(const Graph& graph,
                                          const std::map<NodeId, core::Size>& sizes,
                                          TidySpacing spacing) {
    TidyInput input{.nodes = graph.nodes(), .links = {}, .sizes = sizes, .pinned_column = {}};
    for (const EdgeId edge : graph.edges()) {
        const EdgeInfo& info = *graph.edge(edge);
        input.links.push_back({info.from.node, info.to.node});
    }
    std::map<NodeId, core::Point> out = tidy_layout(input, spacing);
    if (out.empty()) return out;

    std::vector<core::Point> at;
    for (const NodeId id : input.nodes) at.push_back(graph.position(id));
    const core::Point origin = tidy_detail::top_left(at);
    const core::Offset shift{origin.x - core::X{}, origin.y - core::Y{}};
    for (auto& [id, place] : out) place = place + shift;
    return out;
}

} // namespace prism::nodes
