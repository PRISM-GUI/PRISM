#include <prism/widgets/page_text.hpp>

#include <algorithm>
#include <limits>

namespace prism::widgets {
using namespace prism::core;

namespace {
bool is_shown(const PageLetter& letter) { return letter.box.extent.w.raw() > 0.f && letter.box.extent.h.raw() > 0.f; }
bool ends_line(const PageLetter& letter) { return letter.text.find('\n') != std::string::npos; }

float outside(float at, float from, float length) { return std::max({from - at, at - from - length, 0.f}); }
float beside(const Rect& box, Point at) { return outside(at.x.raw(), box.origin.x.raw(), box.extent.w.raw()); }
float above_or_below(const Rect& box, Point at) { return outside(at.y.raw(), box.origin.y.raw(), box.extent.h.raw()); }

bool on_one_line(const Rect& a, const Rect& b) {
    const float top = std::max(a.origin.y.raw(), b.origin.y.raw());
    const float bottom = std::min(a.origin.y.raw() + a.extent.h.raw(), b.origin.y.raw() + b.extent.h.raw());
    return 2.f * (bottom - top) > std::min(a.extent.h.raw(), b.extent.h.raw());
}

Rect both(const Rect& a, const Rect& b) {
    const float left = std::min(a.origin.x.raw(), b.origin.x.raw()), top = std::min(a.origin.y.raw(), b.origin.y.raw());
    const float right = std::max(a.origin.x.raw() + a.extent.w.raw(), b.origin.x.raw() + b.extent.w.raw());
    const float bottom = std::max(a.origin.y.raw() + a.extent.h.raw(), b.origin.y.raw() + b.extent.h.raw());
    return {Point{X{left}, Y{top}}, Size{Width{right - left}, Height{bottom - top}}};
}

// Of a word: what is no space nor sign of ASCII.
bool is_of_word(const PageLetter& letter) {
    return !letter.text.empty() && std::ranges::all_of(letter.text, [](char c) {
        const auto u = static_cast<unsigned char>(c);
        return u >= 0x80 || (u >= '0' && u <= '9') || ((u | 0x20) >= 'a' && (u | 0x20) <= 'z') || u == '_';
    });
}
} // namespace

std::size_t PageText::nearest(Point at) const {
    std::size_t best = letters_.size();
    float least = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < letters_.size(); ++i) {
        if (!is_shown(letters_[i])) continue;
        const float away = beside(letters_[i].box, at) + 4.f * above_or_below(letters_[i].box, at);   // on this line rather than on the next
        if (away < least) least = away, best = i;
    }
    return best;
}

bool PageText::holds(Point at, float reach) const {
    const std::size_t letter = nearest(at);
    if (letter == letters_.size()) return false;
    const Rect& box = letters_[letter].box;
    return beside(box, at) <= reach && above_or_below(box, at) <= reach / 2.f;
}

std::size_t PageText::place_at(Point at) const {
    const std::size_t letter = nearest(at);
    if (letter == letters_.size()) return 0;
    return letter + (at.x.raw() > letters_[letter].box.center().x.raw() ? 1 : 0);
}

std::pair<std::size_t, std::size_t> PageText::around(std::size_t letter, bool (*same)(const PageLetter&, const PageLetter&)) const {
    if (letter == letters_.size()) return {0, 0};
    std::size_t from = letter, to = letter + 1;
    while (from > 0 && same(letters_[from - 1], letters_[from])) --from;
    while (to < letters_.size() && same(letters_[to - 1], letters_[to])) ++to;
    return {from, to};
}

std::pair<std::size_t, std::size_t> PageText::word_at(Point at) const {
    return around(nearest(at), [](const PageLetter& a, const PageLetter& b) { return is_of_word(a) && is_of_word(b); });
}

std::pair<std::size_t, std::size_t> PageText::line_at(Point at) const {
    return around(nearest(at), [](const PageLetter& a, const PageLetter&) { return !ends_line(a); });
}

std::string PageText::text(std::size_t from, std::size_t to) const {
    std::string all;
    for (std::size_t i = from; i < std::min(to, letters_.size()); ++i) all += letters_[i].text;
    return all;
}

std::vector<Rect> PageText::boxes(std::size_t from, std::size_t to) const {
    std::vector<Rect> lines;
    for (std::size_t i = from; i < std::min(to, letters_.size()); ++i) {
        const Rect& box = letters_[i].box;
        if (!is_shown(letters_[i])) continue;
        const bool follows = !lines.empty() && on_one_line(lines.back(), box) && box.origin.x.raw() >= lines.back().origin.x.raw();
        if (follows) lines.back() = both(lines.back(), box);
        else lines.push_back(box);
    }
    return lines;
}

} // namespace prism::widgets
