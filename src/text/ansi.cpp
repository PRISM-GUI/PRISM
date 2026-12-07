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

int colour_256(int n) {
    if (n < 16) return n;
    if (n >= 232) return nearest_terminal_colour({8 + 10 * (n - 232), 8 + 10 * (n - 232), 8 + 10 * (n - 232)});
    const int c = n - 16;
    return nearest_terminal_colour({cube_level(c / 36), cube_level(c / 6 % 6), cube_level(c % 6)});
}

std::vector<int> sgr_numbers(std::string_view params) {
    std::vector<int> out;
    std::size_t at = 0;
    while (at <= params.size()) {
        const auto end = params.find_first_of(";:", at);
        const auto part = params.substr(at, end == params.npos ? params.npos : end - at);
        int v = 0;
        std::from_chars(part.data(), part.data() + part.size(), v);
        out.push_back(v);
        if (end == params.npos) break;
        at = end + 1;
    }
    return out;
}

// Reads the arguments of 38/48 at nums[i] (the code itself); returns the colour, if any, and how many numbers it used.
std::pair<std::optional<int>, std::size_t> extended_colour(const std::vector<int>& nums, std::size_t i) {
    const auto at = [&](std::size_t k) { return k < nums.size() ? nums[k] : 0; };
    if (at(i + 1) == 5 && i + 2 < nums.size()) return {colour_256(at(i + 2)), 3};
    if (at(i + 1) == 2 && i + 4 < nums.size()) return {nearest_terminal_colour({at(i + 2), at(i + 3), at(i + 4)}), 5};
    return {std::nullopt, nums.size() - i};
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
        else if (n >= 30 && n <= 37) look.colour = terminal_style(n - 30);
        else if (n >= 90 && n <= 97) look.colour = terminal_style(n - 90 + 8);
        else if (n == 39) look.colour.reset();
        else if (n == 38 || n == 48) {
            const auto [c, used] = extended_colour(nums, i);
            if (n == 38 && c) look.colour = terminal_style(*c);
            i += used - 1;
        }
        // simplify: no background colour; add when a log needs it.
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

bool has(const Look& l, Style s) {
    switch (s) {
        case Style::strong: return l.bold;
        case Style::emphasis: return l.italic;
        case Style::dim: return l.dim;
        case Style::underline: return l.underline;
        case Style::link: return !l.link.empty();
        default: return l.colour == s;
    }
}

constexpr auto span_order = [] {
    std::array<Style, 5 + 16> a{Style::strong, Style::emphasis, Style::dim, Style::underline};
    for (int i = 0; i < 16; ++i) a[4 + i] = terminal_style(i);
    a[20] = Style::link;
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

enum class Mode { text, esc, csi, osc, osc_esc };

}

AnsiLine AnsiDecoder::line(std::string_view raw) {
    std::string text, body;
    std::vector<Segment> segs{{0, look_}};
    Mode mode = Mode::text;

    const auto set_look = [&](Look l) {
        look_ = std::move(l);
        if (segs.back().begin == text.size()) segs.back().look = look_;
        else segs.push_back({text.size(), look_});
    };
    const auto finish_osc = [&] { set_look(apply_osc(look_, body)); mode = Mode::text; };

    for (const char c : raw) {
        switch (mode) {
            case Mode::text:
                if (c == '\x1b') mode = Mode::esc;
                else if (c == '\r') { text.clear(); segs = {{0, look_}}; }
                else text += c;
                break;
            case Mode::esc:
                body.clear();
                mode = c == '[' ? Mode::csi : c == ']' ? Mode::osc : Mode::text;
                break;
            case Mode::csi:
                if (c >= 0x40 && c <= 0x7e) {
                    if (c == 'm') set_look(apply_sgr(look_, body));
                    mode = Mode::text;
                } else if (c >= 0x30 && c <= 0x3f) body += c;
                break;
            case Mode::osc:
                if (c == '\x07') finish_osc();
                else if (c == '\x1b') mode = Mode::osc_esc;
                else body += c;
                break;
            case Mode::osc_esc:
                finish_osc();
                break;
        }
    }
    auto spans = all_spans(segs, text.size());
    return {std::move(text), std::move(spans)};
}

}
