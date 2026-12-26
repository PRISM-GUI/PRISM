#include <prism/text/editor.hpp>

#include <algorithm>
#include <optional>
#include <string_view>
#include <vector>

// Which bracket goes with which: the pair lit at the caret, and going from one to the other.
namespace prism::text {

namespace {

constexpr std::string_view opening = "([{", closing = ")]}";

Range one_byte(Position p) { return {p, {p.block, p.byte + 1}}; }

} // namespace

// The first place, from `from` on (itself too), where the `lowers` met outnumber the `raises` by `depth`.
// Those in comments and strings (`quoted`) count apart, within one comment or string that goes on over the lines.
// simplify: gives up after a fixed number of blocks and of bytes, as editors do on huge files.
std::optional<Position> Editor::bracket_ending(Position from, bool forward, std::string_view raises, std::string_view lowers,
                                               int depth, bool quoted) {
    constexpr std::size_t max_blocks = 5000, max_bytes = 200'000;
    Position q = from;
    for (std::size_t blocks = 0, bytes = 0; blocks < max_blocks && bytes < max_bytes; ++bytes) {
        const auto& s = doc_[q.block].text;
        if (q.byte < s.size() && (raises.contains(s[q.byte]) || lowers.contains(s[q.byte])) && view.in_comment_or_string(q) == quoted) {
            depth += raises.contains(s[q.byte]) ? 1 : -1;
            if (depth == 0) return q;
        }
        if (forward) {
            if (q.byte + 1 < s.size()) ++q.byte;
            else if (q.block + 1 < doc_.size() && (!quoted || view.continues(q.block + 1))) { q = {q.block + 1, 0}; ++blocks; }
            else break;
        } else {
            if (q.byte > 0) --q.byte;
            else if (q.block > 0 && (!quoted || view.continues(q.block))) { --q.block; q.byte = doc_[q.block].text.empty() ? 0 : doc_[q.block].text.size() - 1; ++blocks; }
            else break;
        }
    }
    return std::nullopt;
}

// The bracket at the caret (else just before it) and its match.
std::vector<Range> Editor::bracket_pair() {
    for (const Position p : {caret_, prev_char(caret_)}) {
        const auto& t = doc_[p.block].text;
        if (p.byte >= t.size()) continue;
        const auto opens = opening.find(t[p.byte]), closes = closing.find(t[p.byte]);
        if (opens == std::string_view::npos && closes == std::string_view::npos) continue;
        const bool forward = opens != std::string_view::npos;
        const std::string_view other = forward ? closing.substr(opens, 1) : opening.substr(closes, 1);
        if (const auto match = bracket_ending(p, forward, std::string_view(t).substr(p.byte, 1), other, 0, view.in_comment_or_string(p)))
            return {one_byte(p), one_byte(*match)};
        // no match for this one: the bracket before the caret may have one
    }
    return {};
}

// The innermost bracket open at the caret: of its own comment or string, else around that.
std::optional<Position> Editor::open_bracket() {
    if (caret_ == Position{0, 0}) return std::nullopt;
    const Position before = caret_.byte > 0 ? Position{caret_.block, caret_.byte - 1}
                                            : Position{caret_.block - 1, doc_[caret_.block - 1].text.size()};
    if (view.in_comment_or_string(before))
        if (const auto within = bracket_ending(before, false, closing, opening, 1, true)) return within;
    return bracket_ending(before, false, closing, opening, 1, false);
}

void Editor::go_to_bracket(bool select) {
    auto pair = bracket_pair();
    if (pair.empty()) {
        const auto open = open_bracket();
        if (!open) return;
        if (!select) return move(*open, false);
        caret_ = anchor_ = *open;
        pair = bracket_pair();
        if (pair.empty()) return tell_caret();
    }
    if (!select) return move(pair[1].begin, false);
    const auto [first, last] = std::minmax(pair[0], pair[1], [](const Range& a, const Range& b) { return a.begin < b.begin; });
    set_caret(first.begin);
    set_caret(last.end, true);
}

} // namespace prism::text
