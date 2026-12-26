#pragma once
#include <prism/core/types.hpp>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

// The text of a page shown as a picture (page_view.hpp): where each letter is, to select and copy it. A place in the text is
// a number: before the letter of that number.
namespace prism::widgets {

struct PageLetter {
    core::Rect box{};      // in the page's units; empty for one that shows nothing
    std::string text{};    // UTF-8
};

class PageText {
public:
    PageText() = default;
    explicit PageText(std::vector<PageLetter> letters) : letters_{std::move(letters)} {}   // in the order one reads them

    std::size_t size() const { return letters_.size(); }
    // Whether `at` is on a line of text, or `reach` beside it.
    bool holds(core::Point at, float reach) const;
    std::size_t place_at(core::Point at) const;   // the nearest
    std::pair<std::size_t, std::size_t> word_at(core::Point at) const;
    std::pair<std::size_t, std::size_t> line_at(core::Point at) const;
    std::string text(std::size_t from, std::size_t to) const;
    std::vector<core::Rect> boxes(std::size_t from, std::size_t to) const;   // one for each line

private:
    std::size_t nearest(core::Point at) const;   // size() when nothing is shown
    std::pair<std::size_t, std::size_t> around(std::size_t letter, bool (*same)(const PageLetter&, const PageLetter&)) const;

    std::vector<PageLetter> letters_{};
};

} // namespace prism::widgets
