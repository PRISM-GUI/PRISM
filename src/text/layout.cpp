#include <prism/text/layout.hpp>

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
    case Style::match: l.background = t.text_match; break;
    case Style::current_match: l.background = t.text_selection; break;
    case Style::error: case Style::warning: l.underline = true; break;
    case Style::inserted: l.background = t.text_inserted; break;
    case Style::deleted: l.background = t.text_deleted; l.strike = true; break;
    case Style::removed_line: l.background = t.text_deleted; break;
    case Style::dim: l.color = t.text_muted; break;
    case Style::underline: l.underline = true; break;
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

// The image span with a picture that bytes [begin, end) are part of.
const Span* pictured(const Block& b, const LayoutStyle& st, std::size_t begin, std::size_t end) {
    const auto found = std::ranges::find_if(b.spans, [&](const Span& s) { return s.begin <= begin && end <= s.end && picture_of(s, st); });
    return found == b.spans.end() ? nullptr : &*found;
}

std::vector<Piece> pieces_of(const Block& b, std::span<const Span> computed, const LayoutStyle& st) {
    const std::size_t n = b.text.size();
    std::vector<std::size_t> cuts{0, n};
    for (auto spans : {std::span<const Span>(b.spans), computed})
        for (const auto& s : spans) { cuts.push_back(std::min(s.begin, n)); cuts.push_back(std::min(s.end, n)); }
    if (b.kind != BlockKind::table_row)
        for (std::size_t at = b.text.find('\t'); at != std::string::npos; at = b.text.find('\t', at + 1)) {
            cuts.push_back(at);
            cuts.push_back(at + 1);
        }
    std::ranges::sort(cuts);
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    std::erase_if(cuts, [&](std::size_t c) {   // a picture is one piece, whatever is marked within its words
        const Span* s = pictured(b, st, c, c);
        return s && s->begin < c && c < s->end;
    });
    const Look base = base_look(b, st);
    const auto& t = theme_of(st);
    std::vector<Piece> out;
    for (std::size_t k = 0; k + 1 < cuts.size(); ++k) {
        Piece p{cuts[k], cuts[k + 1], base};
        p.tab = b.kind != BlockKind::table_row && b.text[p.begin] == '\t';
        for (auto spans : {std::span<const Span>(b.spans), computed})
            for (const auto& s : spans)
                if (s.begin <= p.begin && s.end >= p.end) {
                    apply(p.look, s.style, t);
                    p.hint = p.hint || s.style == Style::hint;
                }
        if (p.look.on_terminal) p.look.color = readable_on(p.look.color, *p.look.background);
        if (const Span* s = pictured(b, st, p.begin, p.end)) {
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

// `x`: where it starts, from the line's start.
float measure(const Block& b, const Piece& p, std::size_t from, std::size_t to, const LayoutStyle& st, float x) {
    const std::size_t a = std::max(from, p.begin), z = std::min(to, p.end);
    if (a >= z) return 0.f;
    if (p.tab) return tab_width(p, x, st);
    if (p.picture) return p.width * static_cast<float>(z - a) / static_cast<float>(p.end - p.begin);
    return ui::text_width(st.measurer, std::string_view(b.text).substr(a, z - a), p.look.size, p.look.font);
}

// The width of bytes [from, to): each piece in its own face.
float measure(const Block& b, const std::vector<Piece>& pieces, std::size_t from, std::size_t to, const LayoutStyle& st) {
    float w = 0.f;
    for (const auto& p : pieces) w += measure(b, p, from, to, st, w);
    return w;
}

std::size_t trim_spaces(const std::string& s, std::size_t from, std::size_t to) {
    while (to > from && ui::is_wrap_space(s[to - 1])) --to;
    return to;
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
    std::vector<std::pair<std::size_t, std::size_t>> lines;
    while (start < n) {
        std::size_t fit = start;
        for (std::size_t q = start + 1; q <= n; ++q) {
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
            for (const Piece& p : pieces)   // every line holds a place of the text, for the caret
                if (p.hint && p.begin < fit && fit <= p.end) fit = p.end < n ? ui::next_grapheme(b.text, p.end) : n;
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
    for (const auto& p : pieces) {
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

using Bytes = std::pair<std::size_t, std::size_t>;

std::vector<Bytes> cells_of(const std::string& row) {
    std::vector<Bytes> out;
    for (std::size_t start = 0;;) {
        const std::size_t tab = row.find('\t', start);
        out.push_back({start, tab == std::string::npos ? row.size() : tab});
        if (tab == std::string::npos) return out;
        start = tab + 1;
    }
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

// A table row: each cell wrapped in its column, the tabs between them in no run.
void layout_row(BlockLayout& out, const Block& b, const std::vector<Piece>& pieces, const LayoutStyle& st, float above) {
    const auto cells = cells_of(b.text);
    const auto widths = column_widths(b, cells.size(), st.width - out.indent, st);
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
    if ((block.space_after && !block.loose) || has_rule(block, st)) out.after = space_between(st);
    auto pieces = pieces_of(block, computed, st);
    if (block.kind == BlockKind::table_row) {
        layout_row(out, block, pieces, st, above);
        out.height += below + out.after;
        return out;
    }
    float y = above;
    const float avail = st.width - out.indent;
    pieces = fitted(std::move(pieces), avail, st);
    for (auto [from, to] : wrap(block, pieces, 0, block.text.size(), avail, st)) {
        Line line = place(block, pieces, from, to, st, left_of(block.align, block, pieces, from, to, avail, st));
        line.y = y;
        y += line.height;
        out.lines.push_back(std::move(line));
    }
    out.height = y + below + out.after;
    return out;
}

float x_of(const Block& block, const Line& line, std::size_t byte, const LayoutStyle& st) {
    for (const auto& r : line.runs)
        if (byte <= r.end || &r == &line.runs.back()) {
            const std::size_t at = std::clamp(byte, r.begin, r.end);
            if (r.image || r.tab) return r.x + r.width * static_cast<float>(at - r.begin) / static_cast<float>(r.end - r.begin);
            return r.x + ui::text_width(st.measurer, std::string_view(block.text).substr(r.begin, at - r.begin),
                                        r.look.size, r.look.font);
        }
    return line.x;
}

std::size_t byte_at(const Block& block, const Line& line, float x, const LayoutStyle& st) {
    std::size_t best = line.begin;
    float best_d = x_of(block, line, line.begin, st) - x;
    best_d = best_d < 0 ? -best_d : best_d;
    for (std::size_t at = line.begin; at < line.end;) {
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
