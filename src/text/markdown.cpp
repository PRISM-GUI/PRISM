#include <prism/text/markdown.hpp>

#include "html_page.hpp"

#include <cmark-gfm-core-extensions.h>
#include <cmark-gfm.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace prism::text {

namespace {

std::string_view type_name(cmark_node* n) { return cmark_node_get_type_string(n); }

std::string literal(cmark_node* n) {
    const char* s = cmark_node_get_literal(n);
    return s ? s : "";
}

// Calls `take` on what is below `n`, in order, without recursion: a document nests as deep as it likes.
// True from it: nothing below that one.
void each_below(cmark_node* n, auto take) {
    std::unique_ptr<cmark_iter, decltype(&cmark_iter_free)> it{cmark_iter_new(n), &cmark_iter_free};
    for (auto event = cmark_iter_next(it.get()); event != CMARK_EVENT_DONE; event = cmark_iter_next(it.get())) {
        cmark_node* c = cmark_iter_get_node(it.get());
        if (event == CMARK_EVENT_ENTER && c != n && take(c) && cmark_node_first_child(c))
            cmark_iter_reset(it.get(), c, CMARK_EVENT_EXIT);
    }
}

// Appends a node that holds no other. False for one that does.
bool words(cmark_node* c, Block& b, html::Styles& styles) {
    const std::size_t from = b.text.size();
    switch (cmark_node_get_type(c)) {
    case CMARK_NODE_TEXT: b.text += literal(c); return true;
    case CMARK_NODE_HTML_INLINE: html::inline_tag(literal(c), b, styles); return true;
    case CMARK_NODE_SOFTBREAK: b.text += ' '; return true;
    case CMARK_NODE_LINEBREAK: b.text += '\n'; return true;
    case CMARK_NODE_FOOTNOTE_REFERENCE: b.text += "[" + literal(c) + "]"; return true;
    case CMARK_NODE_CODE: b.text += literal(c); html::mark(b, from, Style::code); return true;
    default: return false;
    }
}

void words_below(cmark_node* n, Block& b, html::Styles& styles) {
    each_below(n, [&](cmark_node* c) { return words(c, b, styles); });
}

// The inline content of `n` appended to the block: its text, and its styles as spans. A line break is
// a '\n': html::Page makes a block of each line.
void inlines(cmark_node* n, Block& b, html::Styles& styles, std::size_t depth = 0) {
    if (depth > html::deepest) return words_below(n, b, styles);
    const auto within = [&](cmark_node* c, std::size_t from, Style s, std::string target = {}) {
        inlines(c, b, styles, depth + 1);
        html::mark(b, from, s, std::move(target));
    };
    for (cmark_node* c = cmark_node_first_child(n); c; c = cmark_node_next(c)) {
        if (words(c, b, styles)) continue;
        const std::size_t from = b.text.size();
        switch (cmark_node_get_type(c)) {
        case CMARK_NODE_EMPH: within(c, from, Style::emphasis); break;
        case CMARK_NODE_STRONG: within(c, from, Style::strong); break;
        case CMARK_NODE_LINK: within(c, from, Style::link, cmark_node_get_url(c)); break;
        case CMARK_NODE_IMAGE: {
            Block alt;
            html::Twins unused;
            html::Styles none{unused};
            words_below(c, alt, none);
            styles.images.add(b, std::move(alt.text), cmark_node_get_url(c));
            break;
        }
        default:
            if (type_name(c) == "strikethrough") within(c, from, Style::strike);
            else inlines(c, b, styles, depth + 1);
        }
    }
}

// The source line a node starts on, from 0 (cmark counts from 1).
int line_of(cmark_node* n) { return cmark_node_get_start_line(n) - 1; }

// Where a block sits: inside list items (depth), inside a quote (its own depth), and the marker its
// first paragraph takes when it opens a list item.
struct Place {
    int depth = -1;
    std::optional<int> quote{};
    bool loose = false;
    BlockKind item_kind = BlockKind::bullet;
    std::string marker{};
};

// "[!NOTE] text", GitHub's alerts: the length of the mark, 0 for none, and its name as shown.
std::pair<std::size_t, std::string> alert(std::string_view text) {
    static constexpr std::array<std::string_view, 5> names{"Note", "Tip", "Important", "Warning", "Caution"};
    const auto same = [](char a, char b) { return (a | 0x20) == (b | 0x20); };
    for (const auto name : names)
        if (text.starts_with("[!") && text.size() > name.size() + 2 && text[name.size() + 2] == ']'
            && std::ranges::equal(text.substr(2, name.size()), name, same))
            return {name.size() + 3, std::string{name}};
    return {0, {}};
}

// The side each column of a table was written for, |:--:| or |--:|, as Block::info has them; empty: all left.
std::string sides_of(cmark_node* table) {
    const auto* marks = cmark_gfm_extensions_get_table_alignments(table);
    std::string out;
    for (int c = 0; marks && c < cmark_gfm_extensions_get_table_columns(table); ++c) out += marks[c] == 'c' || marks[c] == 'r' ? static_cast<char>(marks[c]) : 'l';
    return out.find_first_not_of('l') == std::string::npos ? std::string{} : out;
}

struct Walker {
    html::Page page;
    int footnotes = 0;
    std::size_t depth = 0;

    // Quotes and lists one in the other; past `deepest`, their blocks alone.
    void children(cmark_node* n, Place place) {
        if (depth >= html::deepest) {
            each_below(n, [&](cmark_node* c) {
                const auto type = cmark_node_get_type(c);
                const bool holds = type == CMARK_NODE_BLOCK_QUOTE || type == CMARK_NODE_LIST || type == CMARK_NODE_ITEM
                                || type_name(c) == "tasklist";
                if (!holds) block(c, place);
                return !holds;
            });
            return;
        }
        ++depth;
        for (cmark_node* c = cmark_node_first_child(n); c; c = cmark_node_next(c)) {
            block(c, place);
            place.marker.clear();   // only the first block of an item carries its marker
        }
        --depth;
    }

    void block(cmark_node* n, const Place& place) {
        switch (cmark_node_get_type(n)) {
        case CMARK_NODE_PARAGRAPH: paragraph(n, place); break;
        case CMARK_NODE_HEADING: {
            Block b{.kind = BlockKind::heading, .level = cmark_node_get_heading_level(n), .source_line = line_of(n),
                    .inside = place.depth + 1};
            all_inlines(n, b);
            page.add(std::move(b));
            break;
        }
        case CMARK_NODE_CODE_BLOCK: code(literal(n), cmark_node_get_fence_info(n), first_code_line(n), place.depth + 1); break;
        case CMARK_NODE_HTML_BLOCK: page.html(literal(n), line_of(n)); break;
        case CMARK_NODE_THEMATIC_BREAK: 
            page.add(Block{.kind = BlockKind::rule, .source_line = line_of(n), .inside = place.depth + 1});
            break;
        case CMARK_NODE_BLOCK_QUOTE: {
            Place inner = place;
            inner.quote = place.depth;
            const std::size_t first = page.size();
            children(n, inner);
            title_alert(first);
            break;
        }
        case CMARK_NODE_FOOTNOTE_DEFINITION:
            children(n, {.depth = 0, .item_kind = BlockKind::ordered, .marker = std::to_string(++footnotes) + "."});
            break;
        case CMARK_NODE_LIST: list(n, place); break;
        default:
            if (type_name(n) == "table") table(n, place.depth + 1);
            else children(n, place);
        }
    }

    void all_inlines(cmark_node* n, Block& b) {
        html::Styles styles{page.images};
        inlines(n, b, styles);
        styles.end(b);
    }

    void title_alert(std::size_t first) {
        if (first >= page.size()) return;
        Block& b = page[first];
        auto [length, name] = alert(b.text);
        if (length == 0) return;
        Block rest = html::part(b, std::min(length + 1, b.text.size()), b.text.size());
        const std::size_t end = name.size();
        b.text = std::move(name);
        b.spans = {{0, end, Style::strong}};
        if (!rest.text.empty()) page.insert(first + 1, std::move(rest));
    }

    void paragraph(cmark_node* n, const Place& place) {
        Block b{.source_line = line_of(n)};
        all_inlines(n, b);
        if (place.depth < 0 && !place.quote) return page.paragraph(std::move(b));
        if (place.quote == place.depth) {
            b.kind = BlockKind::quote;
            b.inside = place.depth + 1;
        } else {
            b.loose = place.loose;
            b.kind = place.item_kind;
            b.level = place.depth;
            b.info = place.marker;   // empty for an item's later paragraphs: indented, no marker
        }
        page.add(std::move(b));
    }

    // A code block's first line of code: after its opening fence, if it has one.
    static int first_code_line(cmark_node* n) {
        int length = 0, offset = 0;
        char fence = 0;
        return line_of(n) + (cmark_node_get_fenced(n, &length, &offset, &fence) ? 1 : 0);
    }

    void code(const std::string& text, const char* info, int first_line, int inside) {
        page.code(text, info ? info : "", first_line, inside);
    }

    void list(cmark_node* n, const Place& place) {
        const bool ordered = cmark_node_get_list_type(n) == CMARK_ORDERED_LIST;
        int number = cmark_node_get_list_start(n);
        for (cmark_node* item = cmark_node_first_child(n); item; item = cmark_node_next(item), ++number) {
            Place inner = place;
            inner.depth = place.depth + 1;
            inner.loose = !cmark_node_get_list_tight(n);
            inner.item_kind = ordered ? BlockKind::ordered : BlockKind::bullet;
            if (type_name(item) == "tasklist")
                // ■ and □: the bundled mono font has them (☑ and ☐ are in neither bundled font)
                inner.marker = cmark_gfm_extensions_get_tasklist_item_checked(item) ? "\xE2\x96\xA0" : "\xE2\x96\xA1";
            else
                inner.marker = ordered ? std::to_string(number) + "." : html::bullet(inner.depth);
            // An item with no paragraph of its own first (empty, or opening on a nested list) is
            // still a line with its marker.
            cmark_node* first = cmark_node_first_child(item);
            if (!first || cmark_node_get_type(first) != CMARK_NODE_PARAGRAPH) {
                page.add(Block{.kind = inner.item_kind, .level = inner.depth, .info = inner.marker,
                                    .source_line = line_of(item), .loose = inner.loose});
                inner.marker.clear();
            }
            children(item, inner);
        }
    }

    void table(cmark_node* n, int inside) {
        const std::string sides = sides_of(n);
        for (cmark_node* row = cmark_node_first_child(n); row; row = cmark_node_next(row)) {
            Block b{.kind = BlockKind::table_row, .level = cmark_gfm_extensions_get_table_row_is_header(row) ? 1 : 0,
                    .info = sides, .source_line = line_of(row), .inside = inside};
            for (cmark_node* cell = cmark_node_first_child(row); cell; cell = cmark_node_next(cell)) {
                if (cell != cmark_node_first_child(row)) b.text += '\t';
                all_inlines(cell, b);
            }
            page.add(std::move(b));
        }
    }
};

} // namespace

Document markdown(std::string_view source) {
    cmark_gfm_core_extensions_ensure_registered();
    std::unique_ptr<cmark_parser, decltype(&cmark_parser_free)> parser{cmark_parser_new(CMARK_OPT_FOOTNOTES),
                                                                      &cmark_parser_free};
    for (const char* name : {"table", "strikethrough", "autolink", "tasklist"})
        if (cmark_syntax_extension* ext = cmark_find_syntax_extension(name))
            cmark_parser_attach_syntax_extension(parser.get(), ext);
    cmark_parser_feed(parser.get(), source.data(), source.size());
    std::unique_ptr<cmark_node, decltype(&cmark_node_free)> root{cmark_parser_finish(parser.get()), &cmark_node_free};
    Walker walker;
    walker.children(root.get(), {});
    return std::move(walker.page).document();
}

} // namespace prism::text
