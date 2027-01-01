#pragma once

#include <prism/render/draw_list.hpp>
#include <prism/text/document.hpp>
#include <prism/ui/context.hpp>
#include <prism/ui/text_metrics.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// One block of a document laid out into lines of styled runs (doc/design/text-stack.md): what a
// text view draws, hit-tests and puts a caret in. A pure function of the block, the spans computed
// for it (a highlighter's, the search matches) and the style: a view caches the result per block.
namespace prism::text {

// How a run of text looks: what a Style becomes under a theme, on a block of some kind.
struct Look {
    render::FontStyle font{};
    float size = 14.f;
    render::Color color{};
    std::optional<render::Color> background{};
    bool underline = false;
    bool strike = false;
    bool on_terminal = false;   // the background is a terminal's colour: the text keeps clear of it
    bool operator==(const Look&) const = default;
};

inline constexpr float paragraph_gap = 0.4f;   // below a paragraph of prose, in text sizes

struct LayoutStyle {
    const ui::TextMeasurer* measurer = nullptr;   // null: the monospace estimate
    const ui::Theme* theme = nullptr;             // null: the default (dark) theme
    float size = 14.f;                            // body text
    float width = 0.f;                            // the column; 0 or less: no wrapping
    render::FontRole family = render::FontRole::Ui;   // Ui: prose, spaced paragraphs. Mono: code
    bool wrap = true;
    const Pictures* pictures = nullptr;           // the document's
    const DarkImages* dark_images = nullptr;      // the document's
    int tab = 4;                                  // columns between two tab stops
};

struct Run {
    std::size_t begin = 0, end = 0;   // bytes of the block's text
    float x = 0.f, width = 0.f;
    Look look{};
    std::shared_ptr<const render::Image> image{};   // drawn over the whole run instead of its words
    float image_height = 0.f;
    float image_below = 0.f;          // how far its bottom is under the text's; negative: above
    bool first_of_many = false;       // the image is the first one of an animation
    std::shared_ptr<render::MovingPicture> moving{};   // drawn instead of the image
    bool tab = false;                 // a tab: the space to the next stop, nothing drawn
};

struct Line {
    std::size_t begin = 0, end = 0;   // a wrapped line keeps its hanging spaces
    float y = 0.f, height = 0.f;      // from the block's top
    float below = 0.f;                // of the height, what is under the text's bottom: the room of a picture
    float x = 0.f;                    // where it starts: 0, or its cell's column
    std::size_t cell = 0;             // of a table's row: the lines of a cell follow each other, then those of the next
    std::vector<Run> runs{};
};

// What an image span shows on this theme; null until the program has given it.
[[nodiscard]] const Picture* picture_of(const Span& s, const LayoutStyle& st);

struct BlockLayout {
    std::vector<Line> lines{};        // at least one, even for an empty block
    float height = 0.f;               // the lines and the space around them
    float after = 0.f;                // of the height, the space below that is not the block's: no background, no rule
    float indent = 0.f;               // the text's left margin (quotes, list items)
    float margin = 0.f;               // of the indent, what the list items around take: the background starts after it
    std::string marker{};             // drawn in the margin: a bullet, "3."
    std::optional<render::Color> background;   // a code block's
    std::optional<render::Color> shade;        // a toned block's (Block::tone): under its margin too, and joined to
                                               // the next block's when that has the same tone
    bool quote_bar = false;
    bool rule = false;                // a horizontal rule, drawn across the line
    std::vector<float> columns{};     // a table row's cells: where each starts (after the indent)
    bool header_rule = false;         // a table's header row, a page's title: a rule under it
    // Of a block in a bubble (Block::bubble): the box as wide as its text needs, from the text area's left; the view
    // widens it to the widest of its bubble's blocks and moves it to its side (View::place_bubble).
    float bubble_natural = 0.f;       // what this block's text needs, the box's sides in
    float bubble_x = 0.f, bubble_w = 0.f;
    float time_w = 0.f;               // the last block's time, in the box's bottom right corner
    float inset = 0.f;                // of a toned block or a bubble: its text's room from the box's sides
    float ground = 0.f;               // of a code block or a table's row in a box: where its background or its lines end, above the box's bottom room
    std::shared_ptr<const Block> shown{};   // the block laid out, when it is another than the document's: with hints in it
};

// Of the text's size: a box's text off its sides (a toned block's, a bubble's), a bubble's off its top and bottom,
// a box's corners, a bubble's time.
inline constexpr float box_inset = 0.6f, bubble_pad = 0.4f, box_radius = 0.6f, bubble_time_scale = 0.8f;

[[nodiscard]] BlockLayout layout_block(const Block& block, std::span<const Span> computed, const LayoutStyle& style);

// The x of a byte within a laid out line, and the byte nearest an x (a click, a caret moving down).
[[nodiscard]] float x_of(const Block& block, const Line& line, std::size_t byte, const LayoutStyle& style);
[[nodiscard]] std::size_t byte_at(const Block& block, const Line& line, float x, const LayoutStyle& style);

} // namespace prism::text
