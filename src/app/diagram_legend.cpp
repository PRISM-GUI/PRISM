#include "node_board_parts.hpp"

#include <prism/app/widget_tree.hpp>
#include <prism/ui/text_metrics.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace prism::app {

namespace {

constexpr float text_size = 12.f;
constexpr float pad = 8.f;
constexpr float row_gap = 4.f;
constexpr float sample_width = 22.f;   // the stroke of a link's row
constexpr float swatch = 10.f;         // the square of a family
constexpr float sample_gap = 8.f;
constexpr float family_gap = 14.f;     // between two families, on one row
constexpr float inset = 12.f;          // from the board's corner
constexpr float least_board = 80.f;    // what must stay over the legend for it to show

struct Rows {
    std::vector<std::pair<nodes::Emphasis, std::string>> links;
    std::vector<std::pair<std::string, std::string>> families;
    [[nodiscard]] bool empty() const { return links.empty() && families.empty(); }
};

// What the legend explains and the diagram shows.
Rows rows_of(const nodes::Diagram& diagram) {
    Rows rows = {diagram.legend().links, diagram.legend().families};
    if (rows.empty()) return rows;
    const auto cards = diagram.cards();
    const auto& links = nodes::DiagramBoard::links(diagram);
    std::erase_if(rows.links, [&](const auto& row) {
        return std::ranges::none_of(links, [&](const nodes::LinkRecord& l) {
                   return l.opt.style != nodes::LinkStyle::hidden && node_board_detail::own_emphasis(diagram, l) == row.first;
               })
            && (row.first == nodes::Emphasis::normal
                || std::ranges::none_of(cards, [&](nodes::CardId c) { return diagram.card(c).emphasis == row.first; }));
    });
    std::erase_if(rows.families, [&](const auto& row) {
        return std::ranges::none_of(cards, [&](nodes::CardId c) { return diagram.card(c).family == row.first; });
    });
    return rows;
}

float row_height(const ui::Theme& t) { return ui::line_height(t.measurer, text_size); }

float families_width(const Rows& rows, const ui::Theme& t) {
    float width = 0.f;
    for (const auto& [family, text] : rows.families)
        width += (width > 0.f ? family_gap : 0.f) + swatch + sample_gap / 2.f + ui::text_width(t.measurer, text, text_size);
    return width;
}

core::Size size_of(const Rows& rows, const ui::Theme& t) {
    if (rows.empty()) return {};
    float width = families_width(rows, t);
    for (const auto& [emphasis, text] : rows.links)
        width = std::max(width, sample_width + sample_gap + ui::text_width(t.measurer, text, text_size));
    const auto count = static_cast<float>(rows.links.size() + (rows.families.empty() ? 0 : 1));
    return {core::Width{width + 2.f * pad}, core::Height{count * row_height(t) + (count - 1.f) * row_gap + 2.f * pad}};
}

void draw_rows(render::DrawList& dl, const Rows& rows, core::Point at, const ui::Theme& t) {
    if (rows.empty()) return;
    dl.rounded_rect({at, size_of(rows, t)}, t.surface, 6.f);
    const float height = row_height(t);
    core::Point p = at + core::Offset{core::DX{pad}, core::DY{pad}};
    for (const auto& [emphasis, text] : rows.links) {
        const core::Y middle = p.y + core::DY{height / 2.f};
        dl.line({p.x, middle}, {p.x + core::DX{sample_width}, middle}, node_board_detail::link_color(emphasis, t), 2.f);
        dl.text(text, {p.x + core::DX{sample_width + sample_gap}, p.y}, text_size, t.text);
        p.y += core::DY{height + row_gap};
    }
    for (const auto& [family, text] : rows.families) {
        const core::Rect square{{p.x, p.y + core::DY{(height - swatch) / 2.f}}, {core::Width{swatch}, core::Height{swatch}}};
        dl.rounded_rect(square, ui::node_family_color(t, family), 2.f);
        p.x += core::DX{swatch + sample_gap / 2.f};
        dl.text(text, p, text_size, t.text);
        p.x += core::DX{ui::text_width(t.measurer, text, text_size) + family_gap};
    }
}

} // namespace

core::Size legend_size(const nodes::Diagram& diagram, const ui::Theme& theme) {
    const core::Size size = size_of(rows_of(diagram), theme);
    if (size.h.raw() == 0.f) return {};
    return {core::Width{size.w.raw() + 2.f * inset}, core::Height{size.h.raw() + 2.f * inset}};
}

float node_board_detail::legend_strip(const NodeBoardParts& parts, core::Size board) {
    if (!parts.diagram) return 0.f;
    const core::Size size = legend_size(*parts.diagram, parts.tree->theme());
    const bool room = size.w.raw() <= board.w.raw() && board.h.raw() - size.h.raw() >= least_board;
    return room ? size.h.raw() : 0.f;
}

void node_board_detail::draw_board_legend(render::DrawList& dl, const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, const ui::Theme& t) {
    const auto board = rect_of(parts.background_id);
    if (!board) return;
    const float strip = legend_strip(parts, board->extent);
    if (strip > 0.f) draw_rows(dl, rows_of(*parts.diagram), {core::X{inset}, core::Y{board->extent.h.raw() - strip + inset}}, t);
}

} // namespace prism::app
