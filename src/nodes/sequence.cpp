#include <prism/nodes/sequence.hpp>

#include <algorithm>
#include <ranges>

namespace prism::nodes {

namespace {

using Kind = SequenceStep::Kind;

constexpr float character = 6.4f;   // of the labels' size, a little more than most take
constexpr float head_gap = 40.f;
constexpr float label_room = 28.f;  // a label's pill, and the arrow's head past it
constexpr float tail = 18.f;        // the lifelines, under the last step

float guessed_width(const std::string& text) { return character * static_cast<float>(text.size()); }

float note_width(const std::string& text) {
    float widest = 0.f;
    for (const auto& line : note_lines(text)) widest = std::max(widest, guessed_width(line));
    return widest + 2.f * note_pad;
}

float height_of(const SequenceStep& step) {
    switch (step.kind) {
    case Kind::message: return step.from == step.to ? self_drop + self_height + 8.f : message_drop + 6.f;
    case Kind::note: return static_cast<float>(note_lines(step.text).size()) * note_line + 2.f * note_pad + note_gap;
    case Kind::frame: return 34.f;
    case Kind::section: return 28.f;
    case Kind::end: return 14.f;
    }
    return 0.f;
}

// How far apart the centres of two heads must be; `left` and `right` are their places in the row.
struct Need {
    std::size_t left, right;
    float apart;
};

std::vector<Need> needs_of(const SequenceStep& step, const std::map<std::uint32_t, std::size_t>& place) {
    const auto from = place.find(step.from), to = place.find(step.to);
    if (from == place.end() || to == place.end()) return {};
    const auto [left, right] = std::minmax(from->second, to->second);
    if (step.kind == Kind::message) {
        if (left != right) return {{left, right, guessed_width(step.text) + label_room}};
        return {{left, left + 1, self_width + guessed_width(step.text) + label_room}};
    }
    if (step.kind != Kind::note) return {};
    const float width = note_width(step.text) + 2.f * note_gap;
    if (step.side == NoteSide::right) return {{right, right + 1, width}};
    if (step.side == NoteSide::left) return left > 0 ? std::vector<Need>{{left - 1, left, width}} : std::vector<Need>{};
    if (left != right) return {{left, right, width - 2.f * frame_pad}};
    std::vector<Need> both{{left, left + 1, width / 2.f + note_gap}};
    if (left > 0) both.push_back({left - 1, left, width / 2.f + note_gap});
    return both;
}

} // namespace

std::vector<std::string> note_lines(const std::string& text) {
    std::vector<std::string> out;
    for (const auto line : std::views::split(text, '\n')) out.emplace_back(line.begin(), line.end());
    if (out.empty()) out.emplace_back();
    return out;
}

SequenceRows sequence_rows(const std::vector<SequenceStep>& steps) {
    SequenceRows out;
    float at = 6.f;
    for (const auto& step : steps) {
        out.top.push_back(at);
        out.height.push_back(height_of(step));
        at += out.height.back();
    }
    out.total = at + tail;
    return out;
}

std::map<std::uint32_t, core::Point> sequence_heads(const std::vector<std::uint32_t>& cards,
                                                    const std::map<std::uint32_t, core::Size>& sizes,
                                                    const std::vector<SequenceStep>& steps) {
    std::map<std::uint32_t, std::size_t> place;
    for (std::size_t i = 0; i < cards.size(); ++i) place.emplace(cards[i], i);
    std::vector<Need> needs;
    for (const auto& step : steps) std::ranges::copy(needs_of(step, place), std::back_inserter(needs));
    const auto half = [&](std::size_t i) {
        const auto size = sizes.find(cards[i]);
        return size == sizes.end() ? 0.f : size->second.w.raw() / 2.f;
    };
    std::vector<float> centre(cards.size());
    std::map<std::uint32_t, core::Point> out;
    for (std::size_t i = 0; i < cards.size(); ++i) {
        centre[i] = i == 0 ? half(0) : centre[i - 1] + half(i - 1) + head_gap + half(i);
        for (const auto& need : needs)
            if (need.right == i) centre[i] = std::max(centre[i], centre[need.left] + need.apart);
        out.emplace(cards[i], core::Point{core::X{centre[i] - half(i)}, core::Y{0.f}});
    }
    return out;
}

} // namespace prism::nodes
