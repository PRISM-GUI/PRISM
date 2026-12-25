#include <prism/text/ansi.hpp>

#include <array>
#include <charconv>
#include <cstdlib>
#include <utility>

namespace prism::text {
namespace {

using Look = AnsiDecoder::Look;
using Rgb = std::array<int, 3>;

constexpr std::array<Rgb, 16> terminal_palette{{
    {0, 0, 0}, {205, 0, 0}, {0, 205, 0}, {205, 205, 0}, {0, 0, 238}, {205, 0, 205}, {0, 205, 205}, {229, 229, 229},
    {127, 127, 127}, {255, 0, 0}, {0, 255, 0}, {255, 255, 0}, {0, 0, 255}, {255, 0, 255}, {0, 255, 255}, {255, 255, 255},
}};

constexpr Style terminal_style(int index) { return static_cast<Style>(static_cast<int>(Style::ansi_black) + index); }
constexpr Style terminal_background(int index) { return static_cast<Style>(static_cast<int>(Style::on_ansi_black) + index); }

int distance2(const Rgb& a, const Rgb& b) {
    return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
}

int nearest_terminal_colour(const Rgb& c) {
    int best = 0;
    for (int i = 1; i < 16; ++i)
        if (distance2(c, terminal_palette[i]) < distance2(c, terminal_palette[best])) best = i;
    return best;
}

int cube_level(int v) { return v == 0 ? 0 : 55 + 40 * v; }

constexpr int ignored = -1;

bool is_byte(int v) { return v >= 0 && v <= 255; }

std::optional<int> colour_256(int n) {
    if (!is_byte(n)) return std::nullopt;
    if (n < 16) return n;
    if (n >= 232) return nearest_terminal_colour({8 + 10 * (n - 232), 8 + 10 * (n - 232), 8 + 10 * (n - 232)});
    const int c = n - 16;
    return nearest_terminal_colour({cube_level(c / 36), cube_level(c / 6 % 6), cube_level(c % 6)});
}

// A parameter with colon sub-parameters, or too large for an int, becomes `ignored`.
// simplify: colon sub-parameters (4:3, 38:2::r:g:b) are skipped; parse them when a tool needs them.
int sgr_number(std::string_view part) {
    if (part.find(':') != part.npos) return ignored;
    int v = 0;
    const auto r = std::from_chars(part.data(), part.data() + part.size(), v);
    return r.ec == std::errc{} || part.empty() ? v : ignored;
}

std::vector<int> sgr_numbers(std::string_view params) {
    std::vector<int> out;
    std::size_t at = 0;
    while (at <= params.size()) {
        const auto end = params.find(';', at);
        out.push_back(sgr_number(params.substr(at, end == params.npos ? params.npos : end - at)));
        if (end == params.npos) break;
        at = end + 1;
    }
    return out;
}

// Reads the arguments of 38/48 at nums[i] (the code itself), sets the text's or the background's colour
// found there, and returns how many numbers it used. It sets the colour itself rather than returning an
// optional in a pair: GCC 16 at -O3 warns that such an optional "may be used uninitialized".
std::size_t apply_extended_colour(Look& look, const std::vector<int>& nums, std::size_t i) {
    const auto at = [&](std::size_t k) { return k < nums.size() ? nums[k] : 0; };
    auto& colour = nums[i] == 38 ? look.colour : look.background;
    if (at(i + 1) == 5 && i + 2 < nums.size()) {
        if (const auto c = colour_256(at(i + 2)); c) colour = *c;
        return 3;
    }
    if (at(i + 1) == 2 && i + 4 < nums.size()) {
        const Rgb c{at(i + 2), at(i + 3), at(i + 4)};
        if (is_byte(c[0]) && is_byte(c[1]) && is_byte(c[2])) colour = nearest_terminal_colour(c);
        return 5;
    }
    return nums.size() - i;
}

Look apply_sgr(Look look, std::string_view params) {
    const auto nums = sgr_numbers(params);
    for (std::size_t i = 0; i < nums.size(); ++i) {
        const int n = nums[i];
        if (n == 0) { const auto link = look.link; look = Look{}; look.link = link; }
        else if (n == 1) look.bold = true;
        else if (n == 2) look.dim = true;
        else if (n == 3) look.italic = true;
        else if (n == 4) look.underline = true;
        else if (n == 22) look.bold = look.dim = false;
        else if (n == 23) look.italic = false;
        else if (n == 24) look.underline = false;
        else if (n >= 30 && n <= 37) look.colour = n - 30;
        else if (n >= 90 && n <= 97) look.colour = n - 90 + 8;
        else if (n >= 40 && n <= 47) look.background = n - 40;
        else if (n >= 100 && n <= 107) look.background = n - 100 + 8;
        else if (n == 49) look.background.reset();
        else if (n == 7) look.inverse = true;
        else if (n == 27) look.inverse = false;
        else if (n == 39) look.colour.reset();
        else if (n == 38 || n == 48) i += apply_extended_colour(look, nums, i) - 1;
    }
    return look;
}

Look apply_osc(Look look, std::string_view body) {
    if (!body.starts_with("8;")) return look;
    const auto uri = body.find(';', 2);
    look.link = uri == body.npos ? std::string{} : std::string{body.substr(uri + 1)};
    return look;
}

struct Segment { std::size_t begin; Look look; };

// Swapped by SGR 7; what has no colour of its own is then black on white.
std::optional<int> shown_colour(const Look& l) { return l.inverse ? l.background.value_or(0) : l.colour; }
std::optional<int> shown_background(const Look& l) { return l.inverse ? l.colour.value_or(7) : l.background; }

bool has(const Look& l, Style s) {
    switch (s) {
        case Style::strong: return l.bold;
        case Style::emphasis: return l.italic;
        case Style::dim: return l.dim;
        case Style::underline: return l.underline;
        case Style::link: return !l.link.empty();
        default:
            if (const auto i = terminal_index(s)) return shown_colour(l) == i;
            return terminal_background_index(s) && shown_background(l) == terminal_background_index(s);
    }
}

constexpr auto span_order = [] {
    std::array<Style, 5 + 2 * 16> a{Style::strong, Style::emphasis, Style::dim, Style::underline};
    for (int i = 0; i < 16; ++i) a[4 + i] = terminal_style(i);
    for (int i = 0; i < 16; ++i) a[20 + i] = terminal_background(i);
    a[36] = Style::link;
    return a;
}();

// Adjacent segments carrying the style (and, for a link, the same target) merge into one span.
std::vector<Span> spans_for(Style s, const std::vector<Segment>& segs, std::size_t end) {
    std::vector<Span> out;
    for (std::size_t i = 0; i < segs.size(); ++i) {
        const auto stop = i + 1 < segs.size() ? segs[i + 1].begin : end;
        if (!has(segs[i].look, s) || segs[i].begin == stop) continue;
        const auto target = s == Style::link ? segs[i].look.link : std::string{};
        if (!out.empty() && out.back().end == segs[i].begin && out.back().target == target) out.back().end = stop;
        else out.push_back({segs[i].begin, stop, s, target});
    }
    return out;
}

std::vector<Span> all_spans(const std::vector<Segment>& segs, std::size_t end) {
    std::vector<Span> out;
    for (Style s : span_order) {
        auto part = spans_for(s, segs, end);
        out.insert(out.end(), part.begin(), part.end());
    }
    return out;
}

enum class Mode { text, esc, skip_one, csi, osc, osc_esc };

bool is_continuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

std::size_t utf8_tail_of(char lead) {
    const auto b = static_cast<unsigned char>(lead);
    return b >= 0xF0 ? 3 : b >= 0xE0 ? 2 : b >= 0xC0 ? 1 : 0;
}

constexpr std::size_t max_osc_body = 4096;

}

AnsiLine AnsiDecoder::line(std::string_view raw) {
    std::string text, body;
    std::vector<Segment> segs{{0, look_}};
    Mode mode = Mode::text;
    bool overlong = false, cr_pending = false;
    std::size_t utf8_tail = 0;

    const auto set_look = [&](Look l) {
        look_ = std::move(l);
        if (segs.back().begin == text.size()) segs.back().look = look_;
        else segs.push_back({text.size(), look_});
    };
    const auto finish_osc = [&] {
        if (!overlong) set_look(apply_osc(look_, body));
        mode = Mode::text;
    };
    const auto after_esc = [&](char c) {
        body.clear();
        overlong = false;
        utf8_tail = utf8_tail_of(c);
        mode = c == 0x1b ? Mode::esc : c == '[' ? Mode::csi : c == ']' ? Mode::osc : (c >= 0x20 && c <= 0x2f) ? Mode::skip_one : Mode::text;
    };
    const auto add_visible = [&](char c) {
        if (std::exchange(cr_pending, false)) { text.clear(); segs = {{0, look_}}; }
        text += c;
    };
    const auto add_body = [&](char c) {
        if (body.size() < max_osc_body) body += c;
        else overlong = true;
    };

    for (const char c : raw) {
        if (utf8_tail > 0 && is_continuation(c)) { --utf8_tail; continue; }
        utf8_tail = 0;
        switch (mode) {
            case Mode::text:
                if (c == '\x1b') mode = Mode::esc;
                else if (c == '\r') cr_pending = true;
                else add_visible(c);
                break;
            case Mode::esc:
                after_esc(c);
                break;
            case Mode::skip_one:
                utf8_tail = utf8_tail_of(c);
                mode = Mode::text;
                break;
            case Mode::csi:
                if (c == '\x1b') mode = Mode::esc;
                else if (c >= 0x40 && c <= 0x7e) {
                    if (c == 'm' && !overlong) set_look(apply_sgr(look_, body));
                    mode = Mode::text;
                } else if (c >= 0x30 && c <= 0x3f) add_body(c);
                break;
            case Mode::osc:
                if (c == '\x07') finish_osc();
                else if (c == '\x1b') mode = Mode::osc_esc;
                else add_body(c);
                break;
            case Mode::osc_esc:
                if (c == '\\') finish_osc();
                else after_esc(c);
                break;
        }
    }
    auto spans = all_spans(segs, text.size());
    return {std::move(text), std::move(spans)};
}

}
