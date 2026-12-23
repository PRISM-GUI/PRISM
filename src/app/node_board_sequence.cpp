#include "node_board_parts.hpp"

#include <prism/nodes/sequence.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/ui/text_metrics.hpp>

#include <algorithm>
#include <map>
#include <optional>
#include <ranges>

namespace prism::app::node_board_detail {

namespace {

using Kind = nodes::SequenceStep::Kind;

constexpr float title_size = 11.f;
constexpr float title_pad = 6.f;
constexpr float faint = 0.35f;

struct Span {
    float left, right;
    void hold(Span other) { left = std::min(left, other.left); right = std::max(right, other.right); }
};

core::Rect rect(float left, float top, float right, float bottom) {
    return {core::Point{core::X{left}, core::Y{top}}, core::Size{core::Width{right - left}, core::Height{bottom - top}}};
}

float right_of(const core::Rect& r) { return r.origin.x.raw() + r.extent.w.raw(); }

Color with_alpha(Color c, float by) {
    c.a = static_cast<std::uint8_t>(static_cast<float>(c.a) * by + 0.5f);
    return c;
}

core::Rect note_box(const nodes::SequenceStep& step, float from, float to, float top, float scale, const ui::TextMeasurer* measurer) {
    const auto lines = nodes::note_lines(step.text);
    float text = 0.f;
    for (const auto& line : lines) text = std::max(text, ui::text_width(measurer, line, nodes::note_text_size * scale));
    const float pad = nodes::note_pad * scale, gap = nodes::note_gap * scale;
    const float height = static_cast<float>(lines.size()) * nodes::note_line * scale + 2.f * pad;
    const auto [left, right] = std::minmax(from, to);
    const float width = text + 2.f * pad;
    if (step.side == nodes::NoteSide::right) return rect(right + gap, top, right + gap + width, top + height);
    if (step.side == nodes::NoteSide::left) return rect(left - gap - width, top, left - gap, top + height);
    const float middle = (left + right) / 2.f, reach = std::max(width, right - left + 2.f * nodes::frame_pad * scale) / 2.f;
    return rect(middle - reach, top, middle + reach, top + height);
}

// The frames being read: a step widens the innermost one, and a frame that ends widens the one round it.
class OpenFrames {
public:
    OpenFrames(Span all, float scale, const ui::TextMeasurer* measurer) : all_(all), scale_(scale), measurer_(measurer) {}

    void hold(Span span) {
        if (open_.empty()) return;
        auto& held = open_.back().span;
        if (held) held->hold(span);
        else held = span;
    }
    void open(std::string title, float top) { open_.push_back({{.box = {}, .title = std::move(title), .sections = {}}, top, {}}); }
    void section(std::string title, float y) {
        if (!open_.empty()) open_.back().frame.sections.push_back({y, std::move(title)});
    }
    void close(float bottom, std::vector<SequenceShape::Frame>& out) {
        if (open_.empty()) return;
        auto last = std::move(open_.back());
        open_.pop_back();
        Span span = last.span.value_or(all_);
        const float pad = nodes::frame_pad * scale_;
        span = {span.left - pad, std::max(span.right + pad, span.left - pad + widest_title(last.frame))};
        last.frame.box = rect(span.left, last.top, span.right, bottom);
        out.push_back(std::move(last.frame));
        hold(span);
    }
    bool any() const { return !open_.empty(); }

private:
    struct Open {
        SequenceShape::Frame frame;
        float top;
        std::optional<Span> span;
    };
    float widest_title(const SequenceShape::Frame& frame) const {
        const auto width = [&](const std::string& s) { return ui::text_width(measurer_, s, title_size * scale_) + 4.f * title_pad * scale_; };
        float out = width(frame.title);
        for (const auto& [y, title] : frame.sections) out = std::max(out, width(title));
        return out;
    }
    std::vector<Open> open_;
    Span all_;
    float scale_;
    const ui::TextMeasurer* measurer_;
};

} // namespace

SequenceShape sequence_shape(const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, float scale, const ui::TextMeasurer* measurer) {
    std::map<nodes::CardId, float> centre;
    SequenceShape out;
    float under = 0.f;
    for (const auto& [id, card] : parts.cards) {
        const auto r = rect_of(card);
        if (!r) continue;
        const float bottom = r->origin.y.raw() + r->extent.h.raw();
        under = centre.empty() ? bottom : std::max(under, bottom);
        centre.emplace(id, r->origin.x.raw() + r->extent.w.raw() / 2.f);
    }
    if (centre.empty()) return out;
    const auto& steps = nodes::DiagramBoard::steps(*parts.diagram);
    const auto rows = nodes::sequence_rows(steps);
    for (const auto& [id, card] : parts.cards)
        if (const auto r = rect_of(card))
            out.lifelines.push_back({core::Point{core::X{centre.at(id)}, r->origin.y + core::DY{r->extent.h.raw()}},
                                     core::Point{core::X{centre.at(id)}, core::Y{under + rows.total * scale}}});
    const auto [first, last] = std::ranges::minmax(centre | std::views::values);
    OpenFrames frames{{first, last}, scale, measurer};
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const auto& step = steps[i];
        const float top = under + rows.top[i] * scale, bottom = top + rows.height[i] * scale;
        if (step.kind == Kind::frame) frames.open(step.text, top + 4.f * scale);
        else if (step.kind == Kind::section) frames.section(step.text, top + 4.f * scale);
        else if (step.kind == Kind::end) frames.close(bottom - 6.f * scale, out.frames);
        const auto from = centre.find(step.from), to = centre.find(step.to);
        if (from == centre.end() || to == centre.end()) continue;
        if (step.kind == Kind::note) {
            out.notes.push_back({note_box(step, from->second, to->second, top + nodes::note_gap / 2.f * scale, scale, measurer), nodes::note_lines(step.text)});
            frames.hold({out.notes.back().box.origin.x.raw(), right_of(out.notes.back().box)});
        } else if (step.kind == Kind::message && step.from == step.to) {
            const float x = from->second, y = top + nodes::self_drop * scale;
            const float out_x = x + nodes::self_width * scale, back_y = y + nodes::self_height * scale;
            out.messages.push_back({step.link, {{core::X{x}, core::Y{y}}, {core::X{out_x}, core::Y{y}}, {core::X{out_x}, core::Y{back_y}}, {core::X{x}, core::Y{back_y}}}, true});
            frames.hold({x, out_x + (ui::text_width(measurer, step.text, title_size * scale) + 4.f * title_pad * scale)});
        } else if (step.kind == Kind::message) {
            const core::Y y{top + nodes::message_drop * scale};
            out.messages.push_back({step.link, {{core::X{from->second}, y}, {core::X{to->second}, y}}, false});
            const auto [left, right] = std::minmax(from->second, to->second);
            frames.hold({left, right});
        }
    }
    while (frames.any()) frames.close(under + rows.total * scale, out.frames);
    std::ranges::reverse(out.frames);   // the outer ones first: they are drawn under
    return out;
}

std::vector<core::Rect> sequence_rects(const SequenceShape& shape) {
    std::vector<core::Rect> out;
    for (const auto& [from, to] : shape.lifelines) out.push_back(rect(from.x.raw(), from.y.raw(), to.x.raw(), to.y.raw()));
    for (const auto& note : shape.notes) out.push_back(note.box);
    for (const auto& frame : shape.frames) out.push_back(frame.box);
    return out;
}

void draw_sequence_back(render::DrawList& dl, const SequenceShape& shape, float scale, const ui::Theme& t) {
    const Color line = with_alpha(t.text_muted, faint);
    for (const auto& frame : shape.frames) {
        dl.rounded_rect(frame.box, with_alpha(t.text_muted, 0.06f), 6.f * scale);
        dl.rounded_rect(frame.box, line, 6.f * scale, 1.f);
        for (const auto& [y, title] : frame.sections)
            dl.line({frame.box.origin.x, core::Y{y}}, {core::X{right_of(frame.box)}, core::Y{y}}, line, 1.f);
    }
    for (const auto& [from, to] : shape.lifelines) dl.line(from, to, line, std::max(1.f, scale));
}

// On a patch of the board's colour, so a lifeline does not strike a title through.
void draw_sequence_front(render::DrawList& dl, const SequenceShape& shape, float scale, const ui::Theme& t) {
    const float size = title_size * scale, pad = title_pad * scale;
    const auto title_at = [&](const std::string& title, core::Point corner) {
        if (title.empty()) return;
        const core::Point at = corner + core::Offset{core::DX{pad}, core::DY{pad}};
        dl.rounded_rect({core::Point{at.x - core::DX{pad / 2.f}, at.y},
                         core::Size{core::Width{ui::text_width(t.measurer, title, size) + pad}, core::Height{ui::line_height(t.measurer, size)}}},
                        t.node_board_bg, 3.f * scale);
        dl.text(title, at, size, t.text_muted);
    };
    for (const auto& frame : shape.frames) {
        title_at(frame.title, frame.box.origin);
        for (const auto& [y, title] : frame.sections) title_at(title, {frame.box.origin.x, core::Y{y}});
    }
    for (const auto& note : shape.notes) {
        dl.rounded_rect(note.box, t.surface, 4.f * scale);
        dl.rounded_rect(note.box, with_alpha(t.accent, 0.6f), 4.f * scale, 1.f);
        core::Point at = note.box.origin + core::Offset{core::DX{nodes::note_pad * scale}, core::DY{nodes::note_pad * scale}};
        for (const auto& line : note.lines) {
            dl.text(line, at, nodes::note_text_size * scale, t.text);
            at = at + core::Offset{core::DX{0.f}, core::DY{nodes::note_line * scale}};
        }
    }
}

} // namespace prism::app::node_board_detail
