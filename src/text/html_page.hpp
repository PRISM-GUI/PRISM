#pragma once

#include <prism/text/document.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::text::html {

struct Token;

inline constexpr std::size_t deepest = 32;   // elements or styles one in the other; more is not a document

[[nodiscard]] const char* bullet(int depth);   // an unordered list's marker

// Styles the text from `from` on. A link's address too long to be one is dropped: each line it covers has a copy.
void mark(Block& b, std::size_t from, Style s, std::string target = {});

// An image's words, or its file's name when it has none, and its address over them.
void image(Block& b, std::string words, std::string address, ImageSize size = {});

// The bytes [from, to) of a block's text, with its spans, as a block of the same kind.
[[nodiscard]] Block part(const Block& b, std::size_t from, std::size_t to);

// The twins of a document's images, as they are read: a <picture>'s sources for a dark and a light theme, and
// GitHub's older way, two images one after the other whose addresses end with #gh-light-mode-only and
// #gh-dark-mode-only.
class Twins {
public:
    void source(const Token& t);       // <picture>, <source media="(prefers-color-scheme: dark)" srcset="...">
    void add(Block& b, std::string words, std::string address, ImageSize size = {});   // the image that ends either

    DarkImages found;

private:
    [[nodiscard]] bool joined(Block& b, const std::string& address);
    std::string dark_, light_;         // of the <picture> open
};

// The inline tags open now, <b> or <a href>, each since a byte of the block being written.
class Styles {
public:
    explicit Styles(Twins& twins) : images(twins) {}
    Twins& images;
    void open(const std::string& name, Block& b, std::string target);   // a link ends the one before
    void close(const std::string& name, Block& b);
    void end(Block& b);        // the block ends: all are marked, and go on in the next from its start

private:
    struct Open {
        std::string name;
        std::size_t from = 0;
        std::string target{};
    };
    static void mark_open(const Open& o, Block& b);
    std::vector<Open> open_;
};

// A tag within a line of Markdown. One that is no HTML stays as text: std::vector<int>.
void inline_tag(std::string_view tag, Block& b, Styles& styles);

// A document's blocks as they are made, from Markdown's nodes and from the HTML between them, whose
// elements may hold Markdown: <details>, a blank line, a list, </details>.
class Page {
public:
    Page() = default;
    Page(const Page&) = delete;
    Page& operator=(const Page&) = delete;
    Twins images;
    void html(std::string_view source, int first_line);
    void paragraph(Block b);   // Markdown's: in the HTML cell, item or quote it stands in
    void add(Block b);         // a finished block: one per line of its text
    void code(std::string_view text, const std::string& language, int first_line, int inside = 0);

    [[nodiscard]] std::size_t size() const { return out_.size(); }
    Block& operator[](std::size_t i) { return out_[i]; }
    void insert(std::size_t at, Block b);
    [[nodiscard]] Document document() &&;

private:
    struct List {
        bool ordered = false;
        int next = 1;
    };
    struct Aligned {
        std::string name;
        Align to = Align::left;
        ui::Tone tone = ui::Tone::normal;   // data-tone, or the one around
        Bubble bubble{};                    // data-bubble, or the one around (its meta only where it opens)
        bool opens_bubble = false;
        std::size_t first = 0;              // the blocks written when it opened: its own come after
    };
    struct Details {
        std::size_t first = 0;               // its first block
        std::optional<std::size_t> head{};   // its summary's last, once written
        bool is_open = false;
        std::string id{};
    };
    void details_tag(const Token& t, bool opens);
    void end_details();
    void align(const Token& t, bool opens);
    [[nodiscard]] ui::Tone tone_here() const;   // of the innermost element that says one
    [[nodiscard]] Bubble bubble_here() const;   // the same, without its meta
    void end_bubble(const Aligned& opened);
    void block_tag(const Token& t, bool opens);
    void list_tag(const Token& t, bool opens);
    void table_tag(const Token& t, bool opens);
    void text(std::string_view s, int line);
    void end_line();
    void end_row();
    void end_code();
    void in_place(Block& b);

    std::vector<Block> out_;
    Block line_;                 // being written: a line of text, or a row of a table
    Styles styles_{images};
    std::vector<List> lists_;
    std::vector<Aligned> aligned_;
    std::vector<Details> details_;   // those open, one in the other
    std::vector<Section> sections_;
    std::string marker_;         // the next line's, once <li> has come
    std::string hidden_until_;   // the tag whose end shows again: script
    int heading_ = 0, quotes_ = 0;
    int cells_ = 0, header_cells_ = 0;
    Align row_align_ = Align::left;   // its <tr>'s
    bool in_row_ = false, in_code_ = false;
};

} // namespace prism::text::html
