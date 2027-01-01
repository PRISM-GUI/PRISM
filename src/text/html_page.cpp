#include "html_page.hpp"

#include "html_tokens.hpp"

#include <cmark-gfm.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>

namespace prism::text::html {

namespace {

constexpr std::size_t longest_address = 2048;

struct StyledTag {
    std::string_view name;
    Style style;
};
constexpr std::array styled{
    StyledTag{"b", Style::strong}, StyledTag{"strong", Style::strong}, StyledTag{"summary", Style::strong},
    StyledTag{"dt", Style::strong}, StyledTag{"i", Style::emphasis}, StyledTag{"em", Style::emphasis},
    StyledTag{"cite", Style::emphasis}, StyledTag{"var", Style::emphasis}, StyledTag{"code", Style::code},
    StyledTag{"kbd", Style::code}, StyledTag{"samp", Style::code}, StyledTag{"tt", Style::code},
    StyledTag{"s", Style::strike}, StyledTag{"del", Style::strike}, StyledTag{"strike", Style::strike},
    StyledTag{"u", Style::underline}, StyledTag{"ins", Style::underline}, StyledTag{"a", Style::link},
};
// Known, and nothing to show for them but what they hold.
constexpr std::array<std::string_view, 14> plain{"span", "font", "sub", "sup", "small", "big", "mark", "q", "abbr", "time",
                                                 "input", "wbr", "bdo", "ruby"};
constexpr std::array<std::string_view, 21> blocks_of_text{
    "p", "div", "center", "section", "article", "header", "footer", "main", "nav", "aside", "figure", "figcaption",
    "details", "summary", "dl", "dt", "dd", "address", "hgroup", "body", "html"};
constexpr std::array<std::string_view, 11> of_lists_and_tables{"ul", "ol", "li", "table", "thead", "tbody", "tfoot", "tr",
                                                               "td", "th", "caption"};
constexpr std::array<std::string_view, 7> hidden{"script", "style", "title", "head", "template", "noscript", "svg"};

bool is_in(const auto& names, std::string_view name) { return std::ranges::find(names, name) != names.end(); }

std::optional<Style> style_of(std::string_view name) {
    const auto found = std::ranges::find(styled, name, &StyledTag::name);
    return found == styled.end() ? std::nullopt : std::optional{found->style};
}

int heading_of(std::string_view name) {
    return name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6' ? name[1] - '0' : 0;
}

bool is_block(std::string_view name) {
    return is_in(blocks_of_text, name) || is_in(of_lists_and_tables, name) || is_in(hidden, name) || heading_of(name) != 0
        || name == "blockquote" || name == "pre" || name == "hr";
}

// cmark knows every entity HTML has: it reads this one.
std::string entity(std::string_view s) {
    std::unique_ptr<cmark_node, decltype(&cmark_node_free)> root{cmark_parse_document(s.data(), s.size(), CMARK_OPT_DEFAULT),
                                                                &cmark_node_free};
    cmark_node* paragraph = cmark_node_first_child(root.get());
    cmark_node* text = paragraph ? cmark_node_first_child(paragraph) : nullptr;
    const char* read = text ? cmark_node_get_literal(text) : nullptr;
    return read ? read : std::string{s};
}

std::string without_entities(std::string_view s) {
    constexpr std::size_t longest = 34;
    std::string out;
    while (!s.empty()) {
        const std::size_t at = std::min(s.find('&'), s.size());
        out += s.substr(0, at);
        s.remove_prefix(at);
        const std::size_t end = s.substr(0, longest).find(';');
        const std::size_t length = s.empty() ? 0 : end == std::string_view::npos ? 1 : end + 1;
        out += length > 1 ? entity(s.substr(0, length)) : std::string{s.substr(0, length)};
        s.remove_prefix(length);
    }
    return out;
}

// Spans are in the order of their ends: only the last ones can go past the text.
void trim_end(Block& b) {
    b.text.resize(b.text.find_last_not_of(' ') + 1);
    auto past = b.spans.end();
    while (past != b.spans.begin() && std::prev(past)->end > b.text.size()) (--past)->end = b.text.size();
    b.spans.erase(std::remove_if(past, b.spans.end(), [](const Span& s) { return s.begin >= s.end; }), b.spans.end());
}

struct Range {
    std::size_t from = 0, to = 0;
};

// The lines of a text without the spaces around them; none for an empty one.
std::vector<Range> lines_of(std::string_view text) {
    std::vector<Range> out;
    for (std::size_t from = 0, end = 0; from <= text.size(); from = end + 1) {
        end = std::min(text.find('\n', from), text.size());
        const std::string_view line = text.substr(from, end - from);
        const std::size_t first = line.find_first_not_of(' ');
        if (first != std::string_view::npos) out.push_back({from + first, from + line.find_last_not_of(' ') + 1});
    }
    return out;
}

// A block for each line, the marker of a list's item on the first.
std::vector<Block> split(const Block& b) {
    const auto ranges = lines_of(b.text);
    std::vector<Block> out;
    for (const Range r : ranges)
        out.push_back({.text = b.text.substr(r.from, r.to - r.from), .kind = b.kind, .level = b.level,
                       .info = out.empty() ? b.info : std::string{}, .source_line = b.source_line, .inside = b.inside,
                       .loose = b.loose, .align = b.align, .tone = b.tone, .bubble = b.bubble});
    for (const Span& s : b.spans)
        for (auto r = std::ranges::upper_bound(ranges, s.begin, {}, &Range::to); r != ranges.end() && r->from < s.end; ++r)
            out[static_cast<std::size_t>(r - ranges.begin())].spans.push_back(
                {std::max(s.begin, r->from) - r->from, std::min(s.end, r->to) - r->from, s.style, s.target, s.size});
    return out;
}

// As a browser does: spaces and line ends are one space, none at a line's start.
void add_words(Block& b, std::string_view s) {
    for (const char c : s) {
        const bool space = c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f';
        if (!space) b.text += c;
        else if (!b.text.empty() && b.text.back() != ' ' && b.text.back() != '\n' && b.text.back() != '\t') b.text += ' ';
    }
}

// A size as an attribute says it, 300 or 300px; a percentage is a share of the column. 0 for another.
float length(std::string_view s) { return s.ends_with('%') ? 0.f : std::clamp(static_cast<float>(std::atoi(std::string{s}.c_str())), 0.f, 10000.f); }
float share(std::string_view s) { return s.ends_with('%') ? std::clamp(static_cast<float>(std::atoi(std::string{s}.c_str())), 0.f, 100.f) / 100.f : 0.f; }

// The tones a block's background may have (data-tone), by the names a tab's mark and a tree's icon take.
std::optional<ui::Tone> tone_of(std::string_view said) {
    using enum ui::Tone;
    for (const auto& [name, tone] : {std::pair{"muted", muted}, {"error", error}, {"warning", warning}, {"info", info},
                                     {"added", added}, {"modified", modified}, {"deleted", deleted}, {"normal", normal}})
        if (said == name) return tone;
    return std::nullopt;
}

std::optional<Align> align_of(std::string_view said) {
    if (said == "center") return Align::centre;
    if (said == "right") return Align::right;
    return said == "left" ? std::optional{Align::left} : std::nullopt;
}

// A <div data-bubble="right" data-max-width="75%" data-time="14:02">'s bubble; none without data-bubble.
// The width: a share of the view's ("75%"), or in its units ("420", "420px").
Bubble bubble_of(const Token& t) {
    if (t.bubble != "left" && t.bubble != "right") return {};
    Bubble b{.side = t.bubble == "left" ? BubbleSide::left : BubbleSide::right, .time = without_entities(t.time)};
    if (const float s = share(t.max_width); s > 0.f) b.max_width = s;
    else if (const float l = length(t.max_width); l > 0.f) b.max_width = l;
    return b;
}

char letter_of(Align a) { return a == Align::centre ? 'c' : a == Align::right ? 'r' : 'l'; }

// The tags that stand within a line. False for another.
bool styled_or_plain(const Token& t, Block& b, Styles& styles) {
    const bool opens = t.kind == Token::Kind::open;
    if (t.name == "br") {
        b.text += '\n';
    } else if (t.name == "img") {
        styles.images.add(b, without_entities(t.alt), without_entities(t.src), {length(t.width), length(t.height), share(t.width)});
    } else if (t.name == "picture" || t.name == "source") {
        styles.images.source(t);
    } else if (style_of(t.name)) {
        if (opens) styles.open(t.name, b, without_entities(t.href));
        else styles.close(t.name, b);
    } else {
        return is_in(plain, t.name);
    }
    return true;
}

} // namespace

const char* bullet(int depth) {
    static constexpr const char* marks[] = {"\xE2\x80\xA2", "\xE2\x97\xA6", "\xE2\x96\xAA"};   // • ◦ ▪
    return marks[depth % 3];
}

void mark(Block& b, std::size_t from, Style s, std::string target) {
    if (target.size() > longest_address) return;
    if (b.text.size() > from) b.spans.push_back({from, b.text.size(), s, std::move(target)});
}

void image(Block& b, std::string words, std::string address, ImageSize size) {
    const std::size_t from = b.text.size();
    if (words.empty() && address.size() <= longest_address) words = address.substr(address.rfind('/') + 1);
    std::ranges::replace_if(words, [](char c) { return c == '\n' || c == '\t' || c == '\r'; }, ' ');
    b.text += words;
    if (address.empty() || address.size() > longest_address) return mark(b, from, Style::emphasis);
    mark(b, from, Style::image, std::move(address));
    if (b.text.size() > from) b.spans.back().size = size;
}

void Twins::source(const Token& t) {
    if (t.name == "picture") {
        dark_.clear();
        light_.clear();
        return;
    }
    constexpr std::string_view asks = "prefers-color-scheme:";
    const std::size_t at = t.media.find(asks);
    if (at == std::string::npos) return;   // one for a format or a width: <img> is as good
    std::string_view theme = std::string_view(t.media).substr(at + asks.size());
    theme.remove_prefix(std::min(theme.find_first_not_of(' '), theme.size()));
    (theme.starts_with("dark") ? dark_ : light_) = without_entities(t.srcset.substr(0, t.srcset.find_first_of(" ,")));
}

void Twins::add(Block& b, std::string words, std::string address, ImageSize size) {
    if (joined(b, address)) return;
    if (!light_.empty()) address = std::exchange(light_, {});
    if (!dark_.empty() && !address.empty() && dark_.size() <= longest_address) found[address] = std::exchange(dark_, {});
    image(b, std::move(words), std::move(address), size);
}

// Whether the image just before was the other of two, for a dark and a light theme: it then has both.
bool Twins::joined(Block& b, const std::string& address) {
    constexpr std::string_view for_dark = "#gh-dark-mode-only", for_light = "#gh-light-mode-only";
    const bool dark = address.ends_with(for_dark);
    if ((!dark && !address.ends_with(for_light)) || address.size() > longest_address || b.spans.empty()) return false;
    Span& before = b.spans.back();
    if (before.style != Style::image || !before.target.ends_with(dark ? for_light : for_dark)) return false;
    if (b.text.find_first_not_of(" \n", before.end) != std::string::npos) return false;
    const std::string other = before.target;
    b.text.resize(before.end);   // nothing shows between two images that are one
    if (!dark) before.target = address;
    found[dark ? other : address] = dark ? address : other;
    return true;
}

Block part(const Block& b, std::size_t from, std::size_t to) {
    Block out = b;
    out.text = b.text.substr(from, to - from);
    out.spans.clear();
    for (const Span& s : b.spans)
        if (s.begin < to && s.end > from)
            out.spans.push_back({std::max(s.begin, from) - from, std::min(s.end, to) - from, s.style, s.target, s.size});
    return out;
}

void Styles::open(const std::string& name, Block& b, std::string target) {
    if (name == "a") close(name, b);
    if (open_.size() < deepest) open_.push_back({name, b.text.size(), std::move(target)});
}

void Styles::close(const std::string& name, Block& b) {
    const auto last = std::ranges::find(open_.rbegin(), open_.rend(), name, &Open::name);
    if (last == open_.rend()) return;
    mark_open(*last, b);
    open_.erase(std::next(last).base());
}

void Styles::end(Block& b) {
    for (Open& o : open_) {
        mark_open(o, b);
        o.from = 0;
    }
}

void Styles::mark_open(const Open& o, Block& b) {
    const Style style = *style_of(o.name);
    if (style != Style::link || !o.target.empty()) mark(b, o.from, style, o.target);
}

void inline_tag(std::string_view tag, Block& b, Styles& styles) {
    for (const Token& t : tokens(tag))
        if (t.kind == Token::Kind::text || !(styled_or_plain(t, b, styles) || is_block(t.name))) b.text += t.text;
}

void Page::html(std::string_view source, int first_line) {
    int line = first_line;
    std::size_t counted = 0;
    for (const Token& t : tokens(source)) {
        line += static_cast<int>(std::ranges::count(source.substr(counted, t.at - counted), '\n'));
        counted = t.at;
        if (!hidden_until_.empty()) {
            if (t.kind == Token::Kind::close && t.name == hidden_until_) hidden_until_.clear();
        } else if (t.kind == Token::Kind::text) {
            text(t.text, line);
        } else if (in_code_ ? t.name == "pre" : is_block(t.name)) {
            block_tag(t, t.kind == Token::Kind::open);
        } else if (!in_code_ && !styled_or_plain(t, line_, styles_)) {
            text(t.text, line);
        }
    }
}

void Page::text(std::string_view s, int line) {
    if (line_.text.empty()) line_.source_line = line + static_cast<int>(std::ranges::count(s.substr(0, s.find_first_not_of(" \t\r\n")), '\n'));
    if (in_code_) line_.text += without_entities(s);
    else add_words(line_, without_entities(s));
}

void Page::block_tag(const Token& t, bool opens) {
    if (is_in(hidden, t.name)) {
        if (opens && t.name != "head") hidden_until_ = t.name;
        return;
    }
    if (is_in(of_lists_and_tables, t.name)) {
        if (t.name == "ul" || t.name == "ol" || t.name == "li") list_tag(t, opens);
        else table_tag(t, opens);
        return;
    }
    if (t.name == "pre" && !opens) return end_code();
    if (!opens && style_of(t.name)) styles_.close(t.name, line_);
    end_line();
    align(t, opens);
    if (opens && style_of(t.name)) styles_.open(t.name, line_, {});
    if ((t.name == "details" || t.name == "summary") && !in_row_) details_tag(t, opens);
    if (const int level = heading_of(t.name)) heading_ = opens ? level : 0;
    if (t.name == "blockquote") quotes_ = std::max(quotes_ + (opens ? 1 : -1), 0);
    if (t.name == "hr" && !in_row_) out_.push_back(Block{.kind = BlockKind::rule});
    if (t.name == "pre" && !in_row_) in_code_ = true;
}

// The line before the tag has ended: the last block is the summary's when that closes.
void Page::details_tag(const Token& t, bool opens) {
    if (t.name == "details") {
        if (!opens) end_details();
        else if (details_.size() < deepest) details_.push_back({.first = out_.size(), .is_open = t.is_open, .id = t.id});
    } else if (!opens && !details_.empty() && !details_.back().head && out_.size() > details_.back().first) {
        details_.back().head = out_.size() - 1;
    }
}

// As a browser does, one without a summary says "Details".
void Page::end_details() {
    if (details_.empty()) return;
    if (!details_.back().head) {
        const std::size_t first = details_.back().first;
        insert(first, Block{.text = "Details", .spans = {{0, 7, Style::strong}}, .tone = tone_here(), .bubble = bubble_here()});
        details_.back().first = first;
        details_.back().head = first;
    }
    const Details d = details_.back();
    details_.pop_back();
    sections_.push_back({.head = *d.head, .count = out_.size() - *d.head - 1, .closed = !d.is_open, .key = d.id});
}

void Page::insert(std::size_t at, Block b) {
    out_.insert(out_.begin() + static_cast<std::ptrdiff_t>(at), std::move(b));
    const auto moved = [at](std::size_t i) { return i >= at ? i + 1 : i; };
    for (Section& s : sections_) s.head = moved(s.head);
    for (Details& d : details_) {
        d.first = moved(d.first);
        if (d.head) d.head = moved(*d.head);
    }
    for (Aligned& e : aligned_)
        if (e.first > at) ++e.first;   // one that begins at `at` begins with the new block
}

// Each open element that may say where its text goes; one that does not is as the one around it.
void Page::align(const Token& t, bool opens) {
    if (opens && t.name == "p") align({.kind = Token::Kind::close, .text = {}, .name = "p"}, false);   // it ends the one before
    if (opens) {
        const Align around = aligned_.empty() ? Align::left : aligned_.back().to;
        const Align here = t.name == "center" ? Align::centre : align_of(t.align).value_or(around);
        const ui::Tone toned = tone_of(t.tone).value_or(aligned_.empty() ? ui::Tone::normal : aligned_.back().tone);
        if (in_row_ && !line_.info.empty() && (t.name == "center" || !t.align.empty())) line_.info.back() = letter_of(here);
        Bubble bubble = bubble_of(t);
        const bool opens_bubble = bubble.side != BubbleSide::none;
        if (!opens_bubble && !aligned_.empty()) bubble = aligned_.back().bubble;
        if (aligned_.size() < deepest) aligned_.push_back({t.name, here, toned, opens_bubble ? std::move(bubble) : Bubble{.side = bubble.side, .max_width = bubble.max_width}, opens_bubble, out_.size()});
        return;
    }
    const auto last = std::ranges::find(aligned_.rbegin(), aligned_.rend(), t.name, &Aligned::name);
    if (last == aligned_.rend()) return;
    for (auto closed = std::next(last).base(); closed != aligned_.end(); ++closed)
        if (closed->opens_bubble && out_.size() > closed->first) end_bubble(*closed);
    aligned_.erase(std::next(last).base(), aligned_.end());
}

// The bubble's blocks are written: its first starts its box, its last ends it and holds its time.
void Page::end_bubble(const Aligned& opened) {
    out_[opened.first].bubble.starts = true;
    Bubble& last = out_.back().bubble;
    last.ends = true;
    last.time = opened.bubble.time;
}

void Page::list_tag(const Token& t, bool opens) {
    end_line();
    if (t.name != "li") {
        if (opens && lists_.size() < deepest) lists_.push_back({.ordered = t.name == "ol"});
        else if (!opens && !lists_.empty()) lists_.pop_back();
        marker_.clear();
    } else if (opens && !lists_.empty()) {
        List& list = lists_.back();
        marker_ = list.ordered ? std::to_string(list.next++) + "." : bullet(static_cast<int>(lists_.size()) - 1);
    }
}

void Page::table_tag(const Token& t, bool opens) {
    if (t.name == "td" || t.name == "th") {
        if (!opens || !in_row_) return;
        trim_end(line_);
        if (cells_++ > 0) line_.text += '\t';
        line_.info += letter_of(align_of(t.align).value_or(row_align_));
        if (t.name == "th") ++header_cells_;
        return;
    }
    end_row();
    end_line();
    if (t.name == "tr" && opens) {
        in_row_ = true;
        row_align_ = align_of(t.align).value_or(Align::left);
    }
}

void Page::end_row() {
    if (!in_row_) return;
    in_row_ = false;
    styles_.end(line_);
    trim_end(line_);
    line_.kind = BlockKind::table_row;
    if (line_.info.find_first_not_of('l') == std::string::npos) line_.info.clear();
    line_.level = cells_ > 0 && header_cells_ == cells_ ? 1 : 0;
    if (line_.text.find_first_not_of(" \t\n") != std::string::npos) add(std::exchange(line_, {}));
    line_ = {};
    cells_ = header_cells_ = 0;
}

// What was written is a block of its own; in a table's row, only words apart from what follows.
void Page::end_line() {
    if (in_row_) return add_words(line_, " ");
    styles_.end(line_);
    Block done = std::exchange(line_, {});
    trim_end(done);
    if (done.text.find_first_not_of(" \n") == std::string::npos) return;
    in_place(done);
    add(std::move(done));
}

void Page::end_code() {
    if (!in_code_) return;
    in_code_ = false;
    const Block done = std::exchange(line_, {});
    std::string_view text = done.text;
    if (text.starts_with('\n')) text.remove_prefix(1);
    code(text, {}, done.source_line, static_cast<int>(lists_.size()));
}

void Page::in_place(Block& b) {
    if (heading_ > 0) {
        b.kind = BlockKind::heading;
        b.level = heading_;
    } else if (!lists_.empty()) {
        b.kind = lists_.back().ordered ? BlockKind::ordered : BlockKind::bullet;
        b.level = static_cast<int>(lists_.size()) - 1;
        b.info = std::exchange(marker_, {});
    } else if (quotes_ > 0) {
        b.kind = BlockKind::quote;
    }
}

void Page::paragraph(Block b) {
    if (in_row_) {
        end_line();
        const std::size_t shift = line_.text.size();
        line_.text += b.text;
        for (Span& s : b.spans) line_.spans.push_back({s.begin + shift, s.end + shift, s.style, std::move(s.target), s.size});
        return;
    }
    end_line();
    in_place(b);
    add(std::move(b));
}

void Page::add(Block b) {
    if (!in_row_) end_line();
    if (b.kind == BlockKind::paragraph || b.kind == BlockKind::heading) b.align = aligned_.empty() ? Align::left : aligned_.back().to;
    b.tone = tone_here();
    b.bubble = bubble_here();
    if (b.kind == BlockKind::table_row) std::ranges::replace(b.text, '\n', ' ');
    if (!b.text.contains('\n')) return out_.push_back(std::move(b));
    std::ranges::move(split(b), std::back_inserter(out_));
}

ui::Tone Page::tone_here() const { return aligned_.empty() ? ui::Tone::normal : aligned_.back().tone; }

Bubble Page::bubble_here() const {
    if (aligned_.empty()) return {};
    const Bubble& b = aligned_.back().bubble;
    return {.side = b.side, .max_width = b.max_width};
}

void Page::code(std::string_view text, const std::string& language, int first_line, int inside) {
    if (!in_row_) end_line();
    if (text.ends_with('\n')) text.remove_suffix(1);
    for (std::size_t from = 0, end = 0; from <= text.size(); from = end + 1) {
        end = std::min(text.find('\n', from), text.size());
        out_.push_back(Block{.text = std::string{text.substr(from, end - from)}, .kind = BlockKind::code, .info = language,
                             .source_line = first_line++, .inside = inside, .tone = tone_here(), .bubble = bubble_here()});
    }
}

Document Page::document() && {
    end_code();
    end_row();
    end_line();
    while (!details_.empty()) end_details();
    size_tables(out_);
    space_groups(out_);
    Document made{std::move(out_)};
    made.set_sections(std::move(sections_));
    made.set_dark_images(std::move(images.found));
    return made;
}

} // namespace prism::text::html
