#include "rich_text.hpp"

#include "utf16.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <tuple>
#include <utility>

namespace prism::crdt::rich_detail {

const ycpp::Any* find_entry(const ycpp::AnyMap& map, std::string_view key) {
    for (const auto& [name, value] : map.entries)
        if (std::string_view(name) == key) return &value;
    return nullptr;
}

namespace {

using prism::text::Block;
using prism::text::BlockKind;
using prism::text::Span;
using prism::text::Style;
using ycpp::Any;
using ycpp::AnyKind;
using ycpp::AnyMap;

// The five styles a shared text carries, and the attribute each of them travels as.
struct Inline {
    Style style;
    std::string_view key;
};
constexpr Inline inlines[] = {
    {Style::strong, "bold"}, {Style::emphasis, "italic"}, {Style::code, "code"},
    {Style::strike, "strike"}, {Style::link, "link"},
};

// A block's kind travels on the newline that ends it, under one of these.
constexpr std::string_view block_keys[] = {"header",  "blockquote", "list", "indent",
                                           "code-block", "hr",      "table-row"};

// The glyphs a bullet's info holds, by depth (src/text/markdown.cpp picks the same three): display
// only, so a text arrives with them rebuilt rather than sent. Repeated here rather than shared from
// the Markdown parser, since a header for three strings would be the bigger thing.
std::string bullet_mark(int depth) {
    static constexpr const char* marks[] = {"\xE2\x80\xA2", "\xE2\x97\xA6", "\xE2\x96\xAA"};   // • ◦ ▪
    return marks[depth < 0 ? 0 : depth % 3];
}
constexpr std::string_view checked_mark = "\xE2\x96\xA0";     // ■
constexpr std::string_view unchecked_mark = "\xE2\x96\xA1";   // □

bool flagged(const AnyMap& map, std::string_view key) {
    const Any* value = find_entry(map, key);
    return value != nullptr && value->kind() == AnyKind::boolean && value->as_bool();
}

std::optional<std::int64_t> whole_number(const AnyMap& map, std::string_view key) {
    const Any* value = find_entry(map, key);
    if (value == nullptr) return std::nullopt;
    if (value->kind() == AnyKind::integer) return value->as_integer();
    if (value->kind() == AnyKind::real) return static_cast<std::int64_t>(value->as_real());
    return std::nullopt;
}

// An attribute either this code maps to a style or a block kind, or one it does not and so carries
// along untouched.
bool known(std::string_view key) {
    for (const Inline& inline_style : inlines)
        if (inline_style.key == key) return true;
    for (std::string_view block_key : block_keys)
        if (block_key == key) return true;
    return false;
}

void add(AnyMap& map, std::string_view key, Any value) {
    map.entries.emplace_back(std::pmr::string(key), std::move(value));
}

// The spans one run of text covers: a true for each style it flags, the link target for a link. A
// value of the wrong type says nothing, which leaves a peer nothing to break.
void read_inline(const AnyMap& attributes, std::size_t begin, std::size_t end, std::vector<Span>& spans) {
    if (begin >= end) return;
    for (const auto& [name, value] : attributes.entries) {
        const Inline* found = nullptr;
        for (const Inline& inline_style : inlines)
            if (inline_style.key == std::string_view(name)) found = &inline_style;
        if (found == nullptr) continue;
        if (found->style == Style::link) {
            if (value.kind() == AnyKind::string)
                spans.push_back({begin, end, Style::link, std::string(value.as_string())});
        } else if (value.kind() == AnyKind::boolean && value.as_bool()) {
            spans.push_back({begin, end, found->style, {}});
        }
    }
}

// What one run's attributes say of one inline style: a link's target, a flag, or nothing.
std::optional<std::string> inline_value(const AnyMap& attributes, const Inline& style) {
    const Any* value = find_entry(attributes, style.key);
    if (value == nullptr) return std::nullopt;
    if (style.style == Style::link) {
        if (value->kind() != AnyKind::string) return std::nullopt;
        return std::string(value->as_string());
    }
    if (value->kind() != AnyKind::boolean || !value->as_bool()) return std::nullopt;
    return std::string{};
}

// What the newline ending a block says of it: the first attribute that names a kind wins, so a
// header over a list reads as a heading, as it does in Quill.
void read_kind(const AnyMap& attributes, Block& block) {
    if (flagged(attributes, "hr")) {
        block.kind = BlockKind::rule;
        return;
    }
    if (const Any* code = find_entry(attributes, "code-block")) {
        if (code->kind() == AnyKind::string) {
            block.kind = BlockKind::code;
            block.info = std::string(code->as_string());
            return;
        }
        if (code->kind() == AnyKind::boolean && code->as_bool()) {
            block.kind = BlockKind::code;
            return;
        }
    }
    if (const Any* row = find_entry(attributes, "table-row"); row != nullptr && row->kind() == AnyKind::string) {
        const std::string_view where = row->as_string();
        if (where == "header") {
            block.kind = BlockKind::table_row;
            block.level = 1;
            return;
        }
        if (where == "body") {
            block.kind = BlockKind::table_row;
            return;
        }
    }
    if (const std::optional<std::int64_t> header = whole_number(attributes, "header");
        header.has_value() && *header >= 1 && *header <= 6) {
        block.kind = BlockKind::heading;
        block.level = static_cast<int>(*header);
        return;
    }
    if (flagged(attributes, "blockquote")) {
        block.kind = BlockKind::quote;
        return;
    }
    const Any* list = find_entry(attributes, "list");
    if (list == nullptr || list->kind() != AnyKind::string) return;
    const std::string_view kind = list->as_string();
    if (kind != "bullet" && kind != "ordered" && kind != "checked" && kind != "unchecked") return;
    int level = 0;
    if (const std::optional<std::int64_t> indent = whole_number(attributes, "indent");
        indent.has_value() && *indent >= 0 && *indent <= 9)
        level = static_cast<int>(*indent);
    block.kind = kind == "ordered" ? BlockKind::ordered : BlockKind::bullet;
    block.level = level;
    if (kind == "checked") block.info = std::string(checked_mark);
    if (kind == "unchecked") block.info = std::string(unchecked_mark);
}

// The ordered items of one depth number themselves in a row; the marker a bullet shows likewise
// (a task's ■ or □ is its own, already set).
void number_items(std::vector<Block>& blocks) {
    std::map<int, int> counts;
    for (Block& block : blocks) {
        if (block.kind == BlockKind::ordered) {
            block.info = std::to_string(++counts[block.level]) + ".";
            continue;
        }
        std::erase_if(counts, [&block](const auto& entry) { return entry.first >= block.level; });
        if (block.kind == BlockKind::bullet && block.info.empty()) block.info = bullet_mark(block.level);
    }
}

std::vector<Span> sorted_spans(std::vector<Span> spans) {
    std::ranges::sort(spans, [](const Span& x, const Span& y) {
        return std::tie(x.begin, x.end, x.style, x.target) < std::tie(y.begin, y.end, y.style, y.target);
    });
    return spans;
}

// The attributes one block's bytes [begin, end) carry, with a null for each known style it does not
// apply: the map a format call writes, and so also what two versions of a block compare by.
AnyMap inline_map(const Block& block, std::size_t begin, std::size_t end) {
    AnyMap map;
    for (const Inline& inline_style : inlines) {
        const Span* covering = nullptr;
        for (const Span& span : block.spans)
            if (span.style == inline_style.style && span.begin <= begin && end <= span.end) {
                covering = &span;
                break;
            }
        if (covering == nullptr)
            add(map, inline_style.key, Any(nullptr));
        else if (inline_style.style == Style::link)
            add(map, inline_style.key, Any(std::string_view(covering->target)));
        else
            add(map, inline_style.key, Any(true));
    }
    return map;
}

std::optional<Any> block_value(const Block& block, std::string_view key) {
    if (key == "header") {
        if (block.kind != BlockKind::heading || block.level < 1 || block.level > 6) return std::nullopt;
        return Any(static_cast<std::int64_t>(block.level));
    }
    if (key == "blockquote")
        return block.kind == BlockKind::quote ? std::optional<Any>(Any(true)) : std::nullopt;
    if (key == "list") {
        if (block.kind == BlockKind::ordered) return Any(std::string_view("ordered"));
        if (block.kind != BlockKind::bullet) return std::nullopt;
        if (block.info == checked_mark) return Any(std::string_view("checked"));
        if (block.info == unchecked_mark) return Any(std::string_view("unchecked"));
        return Any(std::string_view("bullet"));
    }
    if (key == "indent") {
        if ((block.kind != BlockKind::bullet && block.kind != BlockKind::ordered) || block.level <= 0)
            return std::nullopt;
        return Any(static_cast<std::int64_t>(block.level));
    }
    if (key == "code-block") {
        if (block.kind != BlockKind::code) return std::nullopt;
        if (block.info.empty()) return Any(true);
        return Any(std::string_view(block.info));
    }
    if (key == "hr") return block.kind == BlockKind::rule ? std::optional<Any>(Any(true)) : std::nullopt;
    if (key == "table-row") {
        if (block.kind != BlockKind::table_row) return std::nullopt;
        return Any(std::string_view(block.level >= 1 ? "header" : "body"));
    }
    return std::nullopt;
}

} // namespace

std::string_view run_text(const ycpp::TextRun& run) {
    if (run.text.empty() && (run.insert.has_value() || run.type.has_value())) return "\xEF\xBF\xBC";
    return run.text;
}

bool same_format(const Block& a, const Block& b) {
    return a.text == b.text && a.kind == b.kind && a.level == b.level && a.info == b.info &&
           sorted_spans(a.spans) == sorted_spans(b.spans);
}

bool same_inline(const ycpp::AnyMap& a, const ycpp::AnyMap& b) {
    for (const Inline& style : inlines)
        if (inline_value(a, style) != inline_value(b, style)) return false;
    return true;
}

std::span<const Style> inline_styles() {
    static const std::array<Style, std::size(inlines)> styles = [] {
        std::array<Style, std::size(inlines)> all{};
        for (std::size_t i = 0; i < std::size(inlines); ++i) all[i] = inlines[i].style;
        return all;
    }();
    return styles;
}

std::vector<Block> blocks_in(const std::vector<ycpp::TextRun>& runs) {
    std::vector<Block> blocks;
    Block block;
    std::size_t mark = 0;   // the bytes of `block` so far
    for (const ycpp::TextRun& run : runs) {
        const std::string_view text = run_text(run);
        std::size_t start = 0;
        for (std::size_t nl; (nl = text.find('\n', start)) != std::string_view::npos; start = nl + 1) {
            block.text.append(text, start, nl - start);
            read_inline(run.attributes, mark, block.text.size(), block.spans);
            mark = block.text.size();
            read_kind(run.attributes, block);
            blocks.push_back(std::move(block));
            block = Block{};
            mark = 0;
        }
        block.text.append(text.substr(start));
        read_inline(run.attributes, mark, block.text.size(), block.spans);
        mark = block.text.size();
    }
    if (blocks.empty() || !block.text.empty() || !block.spans.empty()) blocks.push_back(std::move(block));
    number_items(blocks);
    return blocks;
}

AnyMap insert_attributes(const Block& block, std::size_t begin,
                         const std::vector<ycpp::TextRun>& runs, std::size_t index) {
    AnyMap map;
    // What is in force where the text lands: the attributes of the run at `index`, or of the last
    // one when the insert goes at the end. Only the keys this code does not map travel: a block's
    // own attributes and the five styles below are the Document's to say.
    const AnyMap* in_force = nullptr;
    std::size_t at = 0;
    for (const ycpp::TextRun& run : runs) {
        in_force = &run.attributes;
        const std::string_view text = run_text(run);
        const std::size_t units = utf16::units(text, text.size());
        if (index < at + units) break;
        at += units;
    }
    if (in_force != nullptr)
        for (const auto& [name, value] : in_force->entries)
            if (!known(name)) map.entries.emplace_back(name, value);
    // The spans covering the first inserted byte say the rest.
    for (const Span& span : block.spans) {
        if (span.begin > begin || begin >= span.end) continue;
        for (const Inline& inline_style : inlines) {
            if (inline_style.style != span.style) continue;
            if (span.style == Style::link)
                add(map, inline_style.key, Any(std::string_view(span.target)));
            else
                add(map, inline_style.key, Any(true));
        }
    }
    return map;
}

AnyMap newline_of(const Block& block) {
    AnyMap map;
    for (std::string_view key : block_keys)
        add(map, key, block_value(block, key).value_or(Any(nullptr)));
    return map;
}

std::vector<Piece> pieces(const Block& before, const Block& after) {
    std::vector<Piece> out;
    if (before.text != after.text) return out;
    std::vector<std::size_t> bounds{0, after.text.size()};
    for (const Block* block : {&before, &after})
        for (const Span& span : block->spans) {
            bounds.push_back(std::min(span.begin, after.text.size()));
            bounds.push_back(std::min(span.end, after.text.size()));
        }
    std::ranges::sort(bounds);
    bounds.erase(std::unique(bounds.begin(), bounds.end()), bounds.end());
    for (std::size_t i = 0; i + 1 < bounds.size(); ++i) {
        const std::size_t begin = bounds[i], end = bounds[i + 1];
        if (begin >= end) continue;
        AnyMap wanted = inline_map(after, begin, end);
        if (wanted == inline_map(before, begin, end)) continue;
        out.push_back({begin, end, std::move(wanted)});
    }
    return out;
}

std::vector<std::size_t> unit_offsets(std::string_view text) {
    std::vector<std::size_t> offsets(text.size() + 1, 0);
    std::size_t units = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        offsets[i] = units;
        const auto byte = static_cast<unsigned char>(text[i]);
        if ((byte & 0xC0) == 0x80) continue;   // a continuation byte adds nothing
        units += (byte & 0xF8) == 0xF0 ? 2 : 1;   // a four-byte sequence is two units
    }
    offsets[text.size()] = units;
    return offsets;
}

} // namespace prism::crdt::rich_detail
