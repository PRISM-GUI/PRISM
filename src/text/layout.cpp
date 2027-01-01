#include <prism/text/layout.hpp>

#include <prism/core/utf8.hpp>
#include <prism/ui/text_segmentation.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace prism::text {

namespace {

const ui::Theme& theme_of(const LayoutStyle& st) {
    static const ui::Theme fallback{};
    return st.theme ? *st.theme : fallback;
}

bool prose(const LayoutStyle& st) { return st.family == render::FontRole::Ui; }

float heading_scale(int level) {
    constexpr std::array<float, 6> scale{2.f, 1.6f, 1.3f, 1.15f, 1.f, 0.9f};
    return scale[static_cast<std::size_t>(std::clamp(level, 1, 6) - 1)];
}

// The look of plain text in this block.
Look base_look(const Block& b, const LayoutStyle& st) {
    const auto& t = theme_of(st);
    Look l{.font = {st.family}, .size = st.size, .color = t.text};
    switch (b.kind) {
    case BlockKind::heading: l.font.bold = true; l.size = st.size * heading_scale(b.level); break;
    case BlockKind::code: l.font.family = render::FontRole::Mono; break;
    case BlockKind::table_row: l.font.bold = b.level == 1; break;
    default: break;
    }
    return l;
}

void apply(Look& l, Style s, const ui::Theme& t) {
    switch (s) {
    case Style::strong: l.font.bold = true; break;
    case Style::image:
    case Style::emphasis: l.font.italic = true; break;
    case Style::code: l.font.family = render::FontRole::Mono; l.background = t.code_bg; break;
    case Style::strike: l.strike = true; break;
    case Style::link: l.color = t.link; l.underline = true; break;
    case Style::keyword: l.color = t.syntax_keyword; break;
    case Style::type: l.color = t.syntax_type; break;
    case Style::string: l.color = t.syntax_string; break;
    case Style::number: l.color = t.syntax_number; break;
    case Style::comment: l.color = t.syntax_comment; l.font.italic = true; break;
    case Style::preprocessor: l.color = t.syntax_preprocessor; break;
    case Style::function: l.color = t.syntax_function; break;
    case Style::parameter: l.font.italic = true; break;   // no colour more: arguments are everywhere
    case Style::property: l.color = t.syntax_property; break;
    case Style::variable: l.color = t.syntax_variable; break;
    case Style::operator_: l.color = t.syntax_operator; break;
    case Style::match: l.background = t.text_match; break;
    case Style::current_match: l.background = t.text_selection; break;
    case Style::error: case Style::warning: l.underline = true; break;
    case Style::inserted: l.background = t.text_inserted; break;
    case Style::deleted: l.background = t.text_deleted; l.strike = true; break;
    case Style::removed_line: l.background = t.text_deleted; break;
    case Style::dim: l.color = t.text_muted; break;
    case Style::underline: l.underline = true; break;
    case Style::suggested: l.color = t.text_placeholder; break;
    case Style::hint: l.color = t.text_muted; l.size *= 0.85f; break;
    default:
        if (const auto i = terminal_index(s)) l.color = t.terminal[static_cast<std::size_t>(*i)];
        if (const auto i = terminal_background_index(s)) {
            l.background = t.terminal[static_cast<std::size_t>(*i)];
            l.on_terminal = true;
        }
    }
}

// Text that says its background and not its own colour, or one close to it, as a theme may make them: black or white.
render::Color readable_on(render::Color text, render::Color background) {
    const auto light = [](render::Color c) { return (299 * c.r + 587 * c.g + 114 * c.b) / 1000; };
    constexpr int apart = 90;
    if (std::abs(light(text) - light(background)) >= apart) return text;
    return light(background) > 127 ? render::Color::rgba(0, 0, 0) : render::Color::rgba(255, 255, 255);
}

// The block cut where its styles change, each piece with its look.
struct Piece {
    std::size_t begin, end;
    Look look;
    const Picture* picture = nullptr;
    ImageSize wanted{};
    float width = 0.f, height = 0.f;   // the picture's, once `fitted`
    float below = 0.f;                 // how far its bottom is under the text's
    bool tab = false;
    bool hint = false;   // an inlay hint: a line does not end in it, nor right after it
};

// The image spans with a picture.
std::vector<const Span*> pictured_spans(const Block& b, const LayoutStyle& st) {
    std::vector<const Span*> out;
    for (const Span& s : b.spans)
        if (picture_of(s, st)) out.push_back(&s);
    return out;
}

// The one that bytes [begin, end) are part of.
const Span* pictured(std::span<const Span* const> pictures, std::size_t begin, std::size_t end) {
    const auto found = std::ranges::find_if(pictures, [&](const Span* s) { return s->begin <= begin && end <= s->end; });
    return found == pictures.end() ? nullptr : *found;
}

// A line of more bytes than this, as a minified file's only one: its letters are counted rather than measured, and
// without wrapping it is drawn piece by piece, no longer than a window's picture of a text can be.
constexpr std::size_t long_line = 1000, long_line_piece = 256;

void cut_long_line(std::vector<std::size_t>& cuts, const std::string& text) {
    for (std::size_t at = long_line_piece; at < text.size(); at += long_line_piece)
        cuts.push_back(ui::next_grapheme(text, core::utf8::snap(text, at)));
}

// A character is never cut in two: a number has a colour in code, and the emoji 1\uFE0F\u20E3 begins with one.
std::size_t whole_character(std::string_view text, std::size_t cut) {
    if (cut == 0 || cut >= text.size() || (static_cast<unsigned char>(text[cut]) & 0x80U) == 0) return cut;
    return std::max(cut, ui::next_grapheme(text, ui::prev_grapheme(text, cut)));
}

// Goes through a text's spans piece after piece, and gives those that cover the piece, in the order they were given.
class Covering {
public:
    explicit Covering(std::vector<const Span*> spans) : spans_(std::move(spans)), by_begin_(spans_.size()) {
        std::iota(by_begin_.begin(), by_begin_.end(), std::size_t{0});
        std::ranges::stable_sort(by_begin_, {}, [&](std::size_t k) { return spans_[k]->begin; });
    }
    template <typename F>
    void each(std::size_t begin, std::size_t end, F&& f) {
        for (; next_ < by_begin_.size() && spans_[by_begin_[next_]]->begin <= begin; ++next_)
            open_.insert(std::ranges::lower_bound(open_, by_begin_[next_]), by_begin_[next_]);
        std::erase_if(open_, [&](std::size_t k) { return spans_[k]->end < end; });
        for (const std::size_t k : open_) f(*spans_[k]);
    }

private:
    std::vector<const Span*> spans_;
    std::vector<std::size_t> by_begin_, open_;
    std::size_t next_ = 0;
};

std::vector<std::size_t> cuts_of(const Block& b, std::span<const Span* const> spans, std::span<const Span* const> pictures,
                                 const LayoutStyle& st) {
    const std::size_t n = b.text.size();
    std::vector<std::size_t> cuts{0, n};
    for (const Span* s : spans) {
        cuts.push_back(whole_character(b.text, std::min(s->begin, n)));
        cuts.push_back(whole_character(b.text, std::min(s->end, n)));
    }
    if (n > long_line && b.kind != BlockKind::table_row && !(st.wrap && st.width > 0.f)) cut_long_line(cuts, b.text);
    if (b.kind != BlockKind::table_row)
        for (std::size_t at = b.text.find('\t'); at != std::string::npos; at = b.text.find('\t', at + 1)) {
            cuts.push_back(at);
            cuts.push_back(at + 1);
        }
    std::ranges::sort(cuts);
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    std::erase_if(cuts, [&](std::size_t c) {   // a picture is one piece, whatever is marked within its words
        const Span* s = pictured(pictures, c, c);
        return s && s->begin < c && c < s->end;
    });
    return cuts;
}

std::vector<Piece> pieces_of(const Block& b, std::span<const Span> computed, const LayoutStyle& st) {
    std::vector<const Span*> spans;
    for (auto some : {std::span<const Span>(b.spans), computed})
        for (const auto& s : some) spans.push_back(&s);
    const auto pictures = pictured_spans(b, st);
    const std::vector<std::size_t> cuts = cuts_of(b, spans, pictures, st);
    const Look base = base_look(b, st);
    const auto& t = theme_of(st);
    Covering covering{std::move(spans)};
    std::vector<Piece> out;
    for (std::size_t k = 0; k + 1 < cuts.size(); ++k) {
        Piece p{cuts[k], cuts[k + 1], base};
        p.tab = b.kind != BlockKind::table_row && b.text[p.begin] == '\t';
        covering.each(p.begin, p.end, [&](const Span& s) {
            apply(p.look, s.style, t);
            p.hint = p.hint || s.style == Style::hint;
        });
        if (p.look.on_terminal) p.look.color = readable_on(p.look.color, *p.look.background);
        if (const Span* s = pictured(pictures, p.begin, p.end)) {
            p.picture = picture_of(*s, st);
            p.wanted = s->size;
            p.look.background.reset();
            p.look.underline = p.look.strike = p.tab = false;
        }
        out.push_back(p);
    }
    if (out.empty()) out.push_back({0, 0, base});
    return out;
}

float natural_width(const Picture& p, const ImageSize& wanted) {
    const float w = static_cast<float>(p.image->width()) / p.scale;
    const float h = static_cast<float>(p.image->height()) / p.scale;
    return wanted.width > 0.f ? wanted.width : wanted.height > 0.f ? w * wanted.height / h : w;
}

// simplify: of a line's height, what is under the line its letters stand on: 0.20 to 0.23 in the faces PRISM comes with.
// A measurer that says a face's own would do better.
constexpr float descent_share = 0.21f;

float line_height_of(const Look& l, const LayoutStyle& st) { return ui::line_height(st.measurer, l.size, l.font); }

// The pictures' sizes in a column `avail` wide (0: unbounded): as asked, else their own, their shape kept
// when only one side is said, and never wider than the column.
std::vector<Piece> fitted(std::vector<Piece> pieces, float avail, const LayoutStyle& st) {
    for (Piece& p : pieces) {
        if (!p.picture) continue;
        const float w = static_cast<float>(p.picture->image->width()) / p.picture->scale;
        const float h = static_cast<float>(p.picture->image->height()) / p.picture->scale;
        p.width = p.wanted.share > 0.f && avail > 0.f ? p.wanted.share * avail : natural_width(*p.picture, p.wanted);
        p.height = p.wanted.height > 0.f ? p.wanted.height : h * p.width / w;
        if (avail > 0.f && p.width > avail) {
            p.height *= avail / p.width;
            p.width = avail;
        }
        if (p.picture->depth) p.below = *p.picture->depth * p.height / h - descent_share * line_height_of(p.look, st);
    }
    return pieces;
}

// From x, counted from the line's start, to the next tab stop; a word that ends within half a column of one goes
// on to the one after.
float tab_width(const Piece& p, float x, const LayoutStyle& st) {
    const float column = ui::text_width(st.measurer, " ", p.look.size, p.look.font);
    const float stop = column * static_cast<float>(std::max(1, st.tab));
    if (stop <= 0.f) return 0.f;
    return (std::floor((x + 0.5f * column) / stop) + 1.f) * stop - x;
}

// In a face whose letters are all as wide, the width of one.
std::optional<float> letter_width(const Look& l, const LayoutStyle& st) {
    static const std::string thin(64, 'i'), wide(64, 'M');
    if (l.font.family != render::FontRole::Mono) return std::nullopt;
    const float w = ui::text_width(st.measurer, thin, l.size, l.font);
    if (w <= 0.f || w != ui::text_width(st.measurer, wide, l.size, l.font)) return std::nullopt;
    return w / static_cast<float>(thin.size());
}

bool plain_letters(std::string_view s) {
    return std::ranges::all_of(s, [](char c) { return c >= ' ' && c <= '~'; });
}

float words_width(const Block& b, std::size_t from, std::size_t to, const Look& l, const LayoutStyle& st) {
    const auto words = std::string_view(b.text).substr(from, to - from);
    if (b.text.size() > long_line && plain_letters(words))
        if (const auto w = letter_width(l, st)) return *w * static_cast<float>(words.size());
    return ui::text_width(st.measurer, words, l.size, l.font);
}

// `x`: where it starts, from the line's start.
float measure(const Block& b, const Piece& p, std::size_t from, std::size_t to, const LayoutStyle& st, float x) {
    const std::size_t a = std::max(from, p.begin), z = std::min(to, p.end);
    if (a >= z) return 0.f;
    if (p.tab) return tab_width(p, x, st);
    if (p.picture) return p.width * static_cast<float>(z - a) / static_cast<float>(p.end - p.begin);
    return words_width(b, a, z, p.look, st);
}

// The first piece that ends at `from` or after.
std::vector<Piece>::const_iterator piece_at(const std::vector<Piece>& pieces, std::size_t from) {
    return std::ranges::lower_bound(pieces, from, {}, &Piece::end);
}

// The width of bytes [from, to): each piece in its own face.
float measure(const Block& b, const std::vector<Piece>& pieces, std::size_t from, std::size_t to, const LayoutStyle& st) {
    float w = 0.f;
    for (auto p = piece_at(pieces, from); p != pieces.end() && p->begin < to; ++p) w += measure(b, *p, from, to, st, w);
    return w;
}

std::size_t trim_spaces(const std::string& s, std::size_t from, std::size_t to) {
    while (to > from && ui::is_wrap_space(s[to - 1])) --to;
    return to;
}

// The most bytes a line can hold: no letter is narrower than a tenth of its size. All of them with a picture, whose
// words take no room.
std::size_t most_bytes(const std::vector<Piece>& pieces, float avail, const LayoutStyle& st) {
    if (std::ranges::any_of(pieces, [](const Piece& p) { return p.picture != nullptr; })) return std::string::npos;
    constexpr float narrowest = 0.1f, bytes_a_letter = 4.f;
    return static_cast<std::size_t>(bytes_a_letter * std::max(1.f, avail / (narrowest * st.size)));
}

// Greedy wrapping of the bytes [start, n): each line takes the most words that fit; its spaces hang past the edge. A word
// longer than the whole line is cut between characters.
std::vector<std::pair<std::size_t, std::size_t>> wrap(const Block& b, const std::vector<Piece>& pieces, std::size_t start,
                                                      std::size_t n, float avail, const LayoutStyle& st) {
    if (!st.wrap || avail <= 0.f || start == n) return {{start, n}};
    auto can_start = ui::line_break_opportunities(b.text);
    for (const Piece& p : pieces)   // a line starts before a picture, not within its words
        if (p.picture)
            for (std::size_t k = p.begin; k < p.end; ++k) can_start[k] = k == p.begin;
        else if (p.hint)
            for (std::size_t k = p.begin + 1; k <= p.end && k < can_start.size(); ++k) can_start[k] = false;
    const std::size_t most = most_bytes(pieces, avail, st);
    std::vector<std::pair<std::size_t, std::size_t>> lines;
    while (start < n) {
        std::size_t fit = start;
        for (std::size_t q = start + 1; q <= n && q - start <= most; ++q) {
            if (q < n && !can_start[q]) continue;
            if (measure(b, pieces, start, trim_spaces(b.text, start, q), st) > avail) break;
            fit = q;
        }
        if (fit == start) {   // one word wider than the line: as many characters as fit, at least one
            fit = ui::next_grapheme(b.text, start);
            for (std::size_t q = ui::next_grapheme(b.text, fit); q <= n && fit < n; q = ui::next_grapheme(b.text, q)) {
                if (measure(b, pieces, start, q, st) > avail) break;
                fit = q;
                if (q == n) break;
            }
            for (auto p = piece_at(pieces, fit); p != pieces.end() && p->begin < fit; ++p)   // every line holds a place of the text, for the caret
                if (p->hint && fit <= p->end) fit = p->end < n ? ui::next_grapheme(b.text, p->end) : n;
        }
        lines.push_back({start, fit});
        start = fit;
    }
    return lines;
}

Line place(const Block& b, const std::vector<Piece>& pieces, std::size_t from, std::size_t to, const LayoutStyle& st,
           float x = 0.f) {
    Line line{.begin = from, .end = to, .x = x};
    float above = 0.f;   // the text's bottom
    for (auto at = piece_at(pieces, from); at != pieces.end() && at->begin <= to; ++at) {
        const Piece& p = *at;
        if (p.end <= from || p.begin >= to) {
            if (from == to && p.begin <= from && p.end >= to) above = std::max(above, line_height_of(p.look, st));
            continue;
        }
        Run r{std::max(from, p.begin), std::min(to, p.end), x, 0.f, p.look};
        r.width = measure(b, p, r.begin, r.end, st, x - line.x);
        r.tab = p.tab;
        if (p.picture) {
            r.image = p.picture->image;
            r.first_of_many = p.picture->first_of_many;
            r.moving = p.picture->moving;
            r.image_height = p.height;
            r.image_below = p.below;
            line.below = std::max(line.below, p.below);
        }
        x += r.width;
        above = std::max(above, p.picture ? p.height - p.below : line_height_of(p.hint ? base_look(b, st) : p.look, st));
        line.runs.push_back(r);
    }
    if (above == 0.f) above = line_height_of(pieces.front().look, st);
    line.height = above + line.below;
    return line;
}

// Where the bytes [from, to) start for them to stand at this side of `avail`.
float left_of(Align align, const Block& b, const std::vector<Piece>& pieces, std::size_t from, std::size_t to, float avail,
              const LayoutStyle& st) {
    if (align == Align::left) return 0.f;
    const float rest = std::max(0.f, avail - measure(b, pieces, from, trim_spaces(b.text, from, to), st));
    return align == Align::centre ? 0.5f * rest : rest;
}

Align side_of_cell(const Block& row, std::size_t cell) {
    const char side = cell < row.info.size() ? row.info[cell] : 'l';
    return side == 'c' ? Align::centre : side == 'r' ? Align::right : Align::left;
}

// As on GitHub: a page's two highest headings stand on a line; not one in a list or a quote.
bool has_rule(const Block& b, const LayoutStyle& st) {
    return prose(st) && b.kind == BlockKind::heading && b.level <= 2 && b.inside == 0;
}

// The margin and marker a block's kind gives it, and the space above and below it.
void frame(BlockLayout& out, const Block& b, const LayoutStyle& st, float& above, float& below) {
    const auto& t = theme_of(st);
    const float em = st.size;
    above = below = 0.f;
    const auto items = [&](int n) {   // at most half the column: a list nested without end keeps room for its text
        const float wanted = 1.5f * em * static_cast<float>(n);
        return st.width > 0.f ? std::min(wanted, 0.5f * st.width) : wanted;
    };
    switch (b.kind) {
    case BlockKind::heading:
        above = 0.6f * em;
        below = 0.3f * em;
        out.header_rule = has_rule(b, st);
        break;
    case BlockKind::quote: out.indent = 1.2f * em; out.quote_bar = true; break;
    case BlockKind::bullet:
    case BlockKind::ordered: 
        out.indent = items(b.level + 1);
        out.marker = b.info;
        if (b.loose) below = paragraph_gap * em;
        return;
    case BlockKind::code: out.background = t.code_bg; out.indent = 0.6f * em; break;
    case BlockKind::rule: out.rule = true; above = below = 0.5f * em; break;
    case BlockKind::paragraph: if (prose(st)) below = paragraph_gap * em; break;
    case BlockKind::table_row: above = below = 0.2f * em; out.header_rule = b.level == 1; break;
    }
    out.margin = items(b.inside);
    out.indent += out.margin;
}

// Of a column's cells, the pictures that take the most room side by side: 0 before they are there.
float widest_images(const Column& column, const LayoutStyle& st) {
    float widest = 0.f;
    for (const auto& cell : column.images) {
        float w = 0.f;
        for (const Span& s : cell)
            if (const auto* p = picture_of(s, st)) w += natural_width(*p, s.size);
        widest = std::max(widest, w);
    }
    return widest;
}

// The width of each of `n` columns, the gap after its text included. As wide as their widest cell when that fits
// `avail`; else the narrow ones keep that and the others share the rest, which their cells wrap in. Equal
// ones for a row whose table was not measured (Block::columns).
std::vector<float> column_widths(const Block& b, std::size_t n, float avail, const LayoutStyle& st) {
    if (!b.columns || b.columns->size() < n) return std::vector(n, avail > 0.f ? avail / static_cast<float>(n) : 8.f * st.size);
    std::vector<float> wanted;
    const auto width_in = [&](const std::string& s, render::FontStyle font) { return ui::text_width(st.measurer, s, st.size, font); };
    for (const Column& column : std::span(*b.columns).first(n)) {   // as a header or as code: whichever is wider
        const float words = std::max(width_in(column.widest, render::FontStyle{st.family, true}), width_in(column.widest, render::FontStyle{render::FontRole::Mono}));
        wanted.push_back(std::ceil(std::max(words, widest_images(column, st))) + st.size);
    }
    if (avail <= 0.f || !st.wrap) return wanted;
    if (const float all = std::accumulate(wanted.begin(), wanted.end(), 0.f); all <= avail) {
        const float slack = std::min(1.25f, avail / all);   // the widest cell is the one of the most characters: another may be a little wider
        for (float& w : wanted) w *= slack;
        return wanted;
    }
    std::vector<float> sorted = wanted;
    std::ranges::sort(sorted);
    float left = avail, share = 0.f;
    for (std::size_t k = 0; k < n; ++k) {
        share = left / static_cast<float>(n - k);
        if (sorted[k] > share) break;
        left -= sorted[k];
        share = sorted[k];
    }
    for (float& w : wanted) w = std::min(w, share);
    return wanted;
}

// Between a paragraph and the next, and after a table or a list.
float space_between(const LayoutStyle& st) { return paragraph_gap * st.size; }

// A toned block's or a bubble's box: the room its text keeps from the box's sides, a code block's background too,
// which stays in the box. `shade`: its tone, pale, which tints a code block's background in it.
float toned(BlockLayout& out, const Block& b, const LayoutStyle& st) {
    if (b.tone == ui::Tone::normal && b.bubble.side == BubbleSide::none) return 0.f;
    constexpr std::uint8_t pale = 40;   // of 255: the text stays readable over any tone
    const auto c = ui::tone_color(b.tone, theme_of(st));
    out.shade = render::Color::rgba(c.r, c.g, c.b, b.tone == ui::Tone::normal ? 0 : pale);
    out.inset = box_inset * st.size;
    out.indent += out.inset;
    return out.inset;
}

// Across a bubble's block, what is not its text: the box's sides, and a code block's own room on either side.
float bubble_sides(const BlockLayout& out, const Block& b) {
    const float own = out.indent - out.margin - out.inset;   // a code block's, a list item's marker
    return 2.f * out.inset + own + (b.kind == BlockKind::code ? own : 0.f);
}

// The widest a bubble's text goes: its share of the column, or its width.
float bubble_room(const BlockLayout& out, const Block& b, float avail, const LayoutStyle& st) {
    if (st.width <= 0.f) return avail;
    const float most = b.bubble.max_width <= 1.f ? b.bubble.max_width * st.width : b.bubble.max_width;
    return std::max(std::min(avail, most - bubble_sides(out, b)), st.size);
}

// What a bubble's block needs across, and its time: beside the last line when there is room, else under it.
void size_bubble(BlockLayout& out, const Block& b, float avail, const LayoutStyle& st) {
    const auto end_of = [&](const Line& line) {   // its last character's, not the space a wrapped line keeps
        return line.runs.empty() ? 0.f : x_of(b, line, trim_spaces(b.text, line.begin, line.end), st);
    };
    float widest = 0.f;
    for (const Line& line : out.lines) widest = std::max(widest, end_of(line));
    if (b.bubble.ends && !b.bubble.time.empty()) {
        const float size = bubble_time_scale * st.size;
        out.time_w = ui::text_width(st.measurer, b.bubble.time, size, st.family);
        const float end = end_of(out.lines.back());
        const bool beside = b.kind != BlockKind::code && b.kind != BlockKind::table_row && end + st.size + out.time_w <= avail;   // not over a fence
        if (beside) widest = std::max(widest, end + st.size + out.time_w);
        else {
            widest = std::max(widest, out.time_w);
            out.height += ui::line_height(st.measurer, size, st.family);
        }
    }
    out.bubble_natural = widest + bubble_sides(out, b);
    out.bubble_x = out.margin;
    out.bubble_w = out.bubble_natural;
}

// A table row: each cell wrapped in its column, the tabs between them in no run.
// Returns the width of all its columns.
float layout_row(BlockLayout& out, const Block& b, const std::vector<Piece>& pieces, const LayoutStyle& st, float above, float avail) {
    const auto cells = cells_of(b.text);
    const auto widths = column_widths(b, cells.size(), avail, st);
    float x = 0.f;
    for (std::size_t c = 0; c < cells.size(); ++c) {
        const float gap = c + 1 < cells.size() ? st.size : 0.f;
        float y = above;
        const float room = std::max(widths[c] - gap, st.size);
        const auto within = fitted(pieces, room, st);
        for (const auto& [from, to] : wrap(b, within, cells[c].first, cells[c].second, room, st)) {
            Line line = place(b, within, from, to, st, x + left_of(side_of_cell(b, c), b, within, from, to, room, st));
            line.y = y;
            line.cell = c;
            y += line.height;
            out.lines.push_back(std::move(line));
        }
        out.columns.push_back(x);
        out.height = std::max(out.height, y);
        x += widths[c];
    }
    return x;
}

} // namespace

const Picture* picture_of(const Span& s, const LayoutStyle& st) {
    if (s.style != Style::image || !st.pictures) return nullptr;
    const auto given = [&](const std::string& address) -> const Picture* {
        const auto at = st.pictures->find(address);
        return at != st.pictures->end() && at->second.image ? &at->second : nullptr;
    };
    if (st.dark_images && theme_of(st).is_dark())
        if (const auto twin = st.dark_images->find(s.target); twin != st.dark_images->end())
            if (const Picture* p = given(twin->second)) return p;
    return given(s.target);
}

BlockLayout layout_block(const Block& block, std::span<const Span> computed, const LayoutStyle& st) {
    BlockLayout out;
    float above = 0.f, below = 0.f;
    frame(out, block, st, above, below);
    const float inset = toned(out, block, st);
    const bool bubble = block.bubble.side != BubbleSide::none;
    // The text off the top of its box, as off its sides: a bubble's first block; each of a toned run's but code lines.
    if (bubble ? block.bubble.starts : inset > 0.f && block.kind != BlockKind::code)
        above += (bubble ? bubble_pad : 0.25f) * st.size;
    if ((block.space_after && !block.loose) || has_rule(block, st)) out.after = space_between(st);
    auto pieces = pieces_of(block, computed, st);
    if (bubble && block.bubble.closer) out.after = 0.3f * st.size;   // the next message of the same side: close by
    if (bubble && block.bubble.ends) below = bubble_pad * st.size;    // the text off the bottom of its box, as off its top
    float avail = st.width - out.indent - inset;
    if (bubble) avail = bubble_room(out, block, avail, st);
    if (block.kind == BlockKind::table_row) {
        const float across = layout_row(out, block, pieces, st, above, avail);
        out.ground = out.height;
        out.height += below + out.after;
        if (bubble) size_bubble(out, block, avail, st);
        if (bubble) out.bubble_natural = out.bubble_w = std::max(out.bubble_natural, across + bubble_sides(out, block));
        return out;
    }
    float y = above;
    pieces = fitted(std::move(pieces), avail, st);
    const Align align = bubble ? Align::left : block.align;   // shrunk to its text: no room to move it in
    for (auto [from, to] : wrap(block, pieces, 0, block.text.size(), avail, st)) {
        Line line = place(block, pieces, from, to, st, left_of(align, block, pieces, from, to, avail, st));
        line.y = y;
        y += line.height;
        out.lines.push_back(std::move(line));
    }
    out.ground = y;
    out.height = y + below + out.after;
    if (bubble) size_bubble(out, block, avail, st);
    return out;
}

float x_of(const Block& block, const Line& line, std::size_t byte, const LayoutStyle& st) {
    if (line.runs.empty()) return line.x;
    const auto found = std::ranges::lower_bound(line.runs, byte, {}, &Run::end);
    const Run& r = found == line.runs.end() ? line.runs.back() : *found;
    const std::size_t at = std::clamp(byte, r.begin, r.end);
    if (r.image || r.tab) return r.x + r.width * static_cast<float>(at - r.begin) / static_cast<float>(r.end - r.begin);
    return r.x + words_width(block, r.begin, at, r.look, st);
}

std::size_t byte_at(const Block& block, const Line& line, float x, const LayoutStyle& st) {
    const auto run = std::ranges::find_if(line.runs, [&](const Run& r) { return r.x + r.width >= x; });
    const std::size_t from = run != line.runs.end() ? run->begin : line.runs.empty() ? line.begin : line.runs.back().begin;
    std::size_t best = from;
    float best_d = x_of(block, line, from, st) - x;
    best_d = best_d < 0 ? -best_d : best_d;
    for (std::size_t at = from; at < line.end;) {
        at = ui::next_grapheme(block.text, at);
        if (at > line.end) at = line.end;
        float d = x_of(block, line, at, st) - x;
        d = d < 0 ? -d : d;
        if (d < best_d) { best_d = d; best = at; }
        else if (d > best_d && x_of(block, line, at, st) > x) break;   // moving away from x
    }
    return best;
}

} // namespace prism::text
