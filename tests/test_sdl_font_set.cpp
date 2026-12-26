#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/backends/sdl_font_set.hpp>
#include <prism/backends/system_fonts.hpp>

#include <SDL3_ttf/SDL_ttf.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

using prism::render::FontRole;

namespace {
struct TtfSession {
    TtfSession() { TTF_Init(); }
    ~TtfSession() { TTF_Quit(); }
};
}

TEST_CASE("each role gets its own font, stable across size changes") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    TTF_Font* ui = fonts.get(FontRole::Ui, 14.f);
    TTF_Font* mono = fonts.get(FontRole::Mono, 14.f);
    CHECK(ui != nullptr);
    CHECK(mono != nullptr);
    CHECK(ui != mono);
    CHECK(fonts.get(FontRole::Ui, 28.f) == ui);
    CHECK(TTF_GetFontSize(mono) == doctest::Approx(28.f));   // the fallback was resized too
}

TEST_CASE("one missing font: the other serves both roles") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, nullptr, 14.f));
    CHECK(fonts.get(FontRole::Mono, 14.f) == fonts.get(FontRole::Ui, 14.f));
}

TEST_CASE("a mono font of the user's is the mono role's, and what it lacks comes from the bundled one") {
    TtfSession ttf;
    prism::backends::SdlFontSet bundled, chosen;
    REQUIRE(bundled.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    REQUIRE(chosen.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f, nullptr, PRISM_TEST_UI_FONT_PATH));   // any font will do
    const auto width = [](prism::backends::SdlFontSet& fonts, FontRole role, const char* text, bool bold = false) {
        int w = 0, h = 0;
        TTF_GetStringSize(fonts.get({role, bold}, 20.f), text, 0, &w, &h);
        return w;
    };
    CHECK(width(chosen, FontRole::Mono, "iii") == width(bundled, FontRole::Ui, "iii"));
    CHECK(width(chosen, FontRole::Mono, "iii", true) == width(bundled, FontRole::Ui, "iii", true));
    CHECK(width(chosen, FontRole::Ui, "iii") == width(bundled, FontRole::Ui, "iii"));
    CHECK(TTF_FontHasGlyph(chosen.get(FontRole::Mono, 20.f), 0x25CF));   // ●, not in Noto Sans
    CHECK(TTF_FontHasGlyph(chosen.get(FontRole::Mono, 20.f), 0x05D0));   // א
    REQUIRE(bundled.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f, nullptr, "/nonexistent/c.ttf"));
    CHECK(width(bundled, FontRole::Mono, "iii") == width(bundled, FontRole::Mono, "MMM"));
}

TEST_CASE("the fixed-width families of a folder, each by its plain face") {
    const auto folder = std::filesystem::path{PRISM_TEST_MONO_FONT_PATH}.parent_path();
    const auto found = prism::backends::mono_fonts_in({folder, folder / "nowhere"});
    REQUIRE(found.size() == 1);
    CHECK(found[0].name.starts_with("JetBrains"));
    CHECK(std::filesystem::path{found[0].path}.filename() == "JetBrainsMonoNerdFont-Regular.ttf");
    CHECK(prism::backends::is_font(found[0].path));
    CHECK_FALSE(prism::backends::is_font((folder / "JetBrainsMono-OFL.txt").string()));
}

TEST_CASE("get before open is null; open and close twice are safe") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    CHECK(fonts.get(FontRole::Ui, 14.f) == nullptr);
    CHECK(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    CHECK(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    fonts.close();
    fonts.close();
    CHECK(fonts.get(FontRole::Ui, 14.f) == nullptr);
    CHECK_FALSE(fonts.open("/nonexistent/a.ttf", "/nonexistent/b.ttf", 14.f));
}

TEST_CASE("the same file for both roles is opened once") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_MONO_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    CHECK(fonts.get(FontRole::Ui, 14.f) == fonts.get(FontRole::Mono, 14.f));
}

namespace {
// Column x of a bitmap, top to bottom (the alpha of each pixel).
std::vector<std::uint8_t> column(const prism::render::TextBitmap& b, int x) {
    std::vector<std::uint8_t> out;
    for (int y = 0; y < b.height; ++y) out.push_back(b.rgba[(static_cast<size_t>(y) * b.width + x) * 4 + 3]);
    return out;
}
const std::string hebrew = "\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d";   // "shalom"
}

TEST_CASE("in a Hebrew line, an English word is drawn on the left (bidi visual order)") {
    // The test fonts have no Hebrew: its letters are boxes. Where "ab" lands still shows the order.
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    auto ab = fonts.rasterize("ab", 14.f, FontRole::Ui);
    auto line = fonts.rasterize(hebrew + " ab", 14.f, FontRole::Ui);
    REQUIRE(ab);
    REQUIRE(line);
    REQUIRE(line->width > ab->width);
    REQUIRE(line->height == ab->height);
    for (int x = 0; x < ab->width; ++x) CHECK(column(*line, x) == column(*ab, x));
}

TEST_CASE("mixed-direction text is as wide as each run measured on its own") {
    // The caret math adds the runs' widths; the drawing must take the same room, spaces included.
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    TTF_Font* f = fonts.get(FontRole::Ui, 14.f);
    std::string line = "ab " + hebrew + " cd";
    int w_line = 0, w_parts = 0;
    for (std::string_view part : {std::string_view{"ab "}, std::string_view{hebrew}, std::string_view{" cd"}}) {
        int w = 0, h = 0;
        TTF_GetStringSize(f, part.data(), part.size(), &w, &h);
        w_parts += w;
    }
    auto bmp = fonts.rasterize(line, 14.f, FontRole::Ui);
    REQUIRE(bmp);
    w_line = bmp->width;
    CHECK(w_line == w_parts);
}

TEST_CASE("Hebrew and Arabic letters draw from the bundled script fonts, not as boxes") {
    // Found next to the UI font. Without them, two different letters draw the same empty box.
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    auto differ = [&](std::string a, std::string b) {
        auto ba = fonts.rasterize(a, 14.f, FontRole::Ui), bb = fonts.rasterize(b, 14.f, FontRole::Ui);
        REQUIRE(ba);
        REQUIRE(bb);
        return ba->width != bb->width || ba->rgba != bb->rgba;
    };
    CHECK(differ("\xd7\x90", "\xd7\x91"));   // alef, bet
    CHECK(differ("\xd8\xa8", "\xd8\xb3"));   // beh, seen
}

TEST_CASE("an English word after a Hebrew one keeps its letter order (a right-to-left line)") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    auto word = fonts.rasterize("world", 14.f, FontRole::Ui);
    auto line = fonts.rasterize(hebrew + " world", 14.f, FontRole::Ui);
    REQUIRE(word);
    REQUIRE(line);
    REQUIRE(line->height == word->height);
    for (int x = 0; x < word->width; ++x) CHECK(column(*line, x) == column(*word, x));
}

namespace {
// The lowest row with ink in columns [x0, x1) of a bitmap, or -1.
int ink_bottom(const prism::render::TextBitmap& b, int x0, int x1) {
    int bottom = -1;
    for (int y = 0; y < b.height; ++y)
        for (int x = x0; x < x1; ++x)
            if (b.rgba[(static_cast<size_t>(y) * b.width + x) * 4 + 3] > 100) bottom = y;
    return bottom;
}
}

TEST_CASE("a run from another script's font sits on the line's baseline") {
    // SDL_ttf places a fallback font's glyphs on that font's ascent; Noto Sans Arabic's is
    // larger, so drawn as is an Arabic word sat lower than the Latin text beside it.
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    auto x = fonts.rasterize("x ", 14.f, FontRole::Ui);
    auto line = fonts.rasterize("x \xd8\xa7", 14.f, FontRole::Ui);   // x, a space, alef (a stroke on the baseline)
    REQUIRE(x);
    REQUIRE(line);
    int latin = ink_bottom(*line, 0, x->width);
    int arabic = ink_bottom(*line, x->width, line->width);
    REQUIRE(latin >= 0);
    REQUIRE(arabic >= 0);
    CHECK(std::abs(latin - arabic) <= 1);
    CHECK(latin == ink_bottom(*x, 0, x->width));   // the Latin text did not move
}

TEST_CASE("a Hebrew word reads right to left: its first letter is its rightmost") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    auto shin = fonts.rasterize("\xd7\xa9", 14.f, FontRole::Ui);   // the word's first letter alone
    auto word = fonts.rasterize(hebrew, 14.f, FontRole::Ui);
    REQUIRE(shin);
    REQUIRE(word);
    int differing = 0;   // shin's columns are the word's last ones
    for (int x = 0; x < shin->width; ++x)
        differing += column(*word, word->width - shin->width + x) != column(*shin, x);
    CHECK(differing <= 1);   // a glyph edge may touch its neighbour's column
}

TEST_CASE("in a Hebrew sentence, the first word is drawn rightmost") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    const std::string olam = "\xd7\xa2\xd7\x95\xd7\x9c\xd7\x9d";   // the second word
    auto first = fonts.rasterize(hebrew, 14.f, FontRole::Ui);
    auto second = fonts.rasterize(olam, 14.f, FontRole::Ui);
    auto line = fonts.rasterize(hebrew + " " + olam, 14.f, FontRole::Ui);
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(line);
    // How unlike the line's right end a word is (summed alpha differences): inside the line a
    // word sits at a fractional pixel, so it never matches exactly; the right word matches best.
    auto distance = [&](const prism::render::TextBitmap& word) {
        long d = 0;
        for (int x = 0; x < word.width; ++x) {
            auto a = column(*line, line->width - word.width + x), b = column(word, x);
            for (std::size_t y = 0; y < a.size(); ++y) d += std::abs(int(a[y]) - int(b[y]));
        }
        return d / word.width;
    };
    CHECK(distance(*first) < distance(*second));
}

namespace {
long ink(const prism::render::TextBitmap& b) {
    long sum = 0;
    for (std::size_t i = 3; i < b.rgba.size(); i += 4) sum += b.rgba[i];
    return sum;
}
}

namespace {
struct FontCopy {   // in a folder of its own: without the other faces beside it
    std::string path;
    explicit FontCopy(const char* font) {
        const auto folder = std::filesystem::temp_directory_path() / "prism-font-alone";
        std::filesystem::create_directories(folder);
        path = (folder / "Alone-Regular.ttf").string();
        std::filesystem::copy_file(font, path, std::filesystem::copy_options::overwrite_existing);
    }
    ~FontCopy() {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }
};
}

TEST_CASE("bold draws more ink than regular; italic draws different pixels; both resize") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    using prism::render::FontStyle;
    for (FontRole family : {FontRole::Ui, FontRole::Mono}) {
        CAPTURE(static_cast<int>(family));
        auto regular = fonts.rasterize("Heading", 20.f, family);
        auto bold = fonts.rasterize("Heading", 20.f, FontStyle{family, true});
        auto italic = fonts.rasterize("Heading", 20.f, FontStyle{family, false, true});
        REQUIRE(regular);
        REQUIRE(bold);
        REQUIRE(italic);
        CHECK(ink(*bold) > ink(*regular) * 11 / 10);
        CHECK(italic->rgba != regular->rgba);
        TTF_Font* styled = fonts.get(FontStyle{family, true}, 20.f);
        CHECK(styled != fonts.get(family, 20.f));
        fonts.get(family, 32.f);   // a size change reaches the styled face too
        CHECK(TTF_GetFontSize(styled) == doctest::Approx(32.f));
    }
}

TEST_CASE("bold and italic are the real faces bundled beside both fonts; without one they are drawn") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    using prism::render::FontStyle;
    auto style_name = [&](FontStyle s) { return std::string(TTF_GetFontStyleName(fonts.get(s, 14.f))); };
    CHECK(style_name(FontStyle{FontRole::Ui, true}) == "Bold");
    CHECK(style_name(FontStyle{FontRole::Ui, false, true}) == "Italic");
    CHECK(style_name(FontStyle{FontRole::Ui, true, true}) == "Bold Italic");
    CHECK(style_name(FontStyle{FontRole::Mono, true}) == "Bold");
    CHECK(style_name(FontStyle{FontRole::Mono, false, true}) == "Italic");
    CHECK(style_name(FontStyle{FontRole::Mono, true, true}) == "Bold Italic");
    CHECK(TTF_FontHasGlyph(fonts.get(FontStyle{FontRole::Mono, true}, 14.f), 0xE0A0));   // an icon, of the regular face
    const FontCopy alone{PRISM_TEST_MONO_FONT_PATH};
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, alone.path.c_str(), 14.f));
    CHECK(style_name(FontStyle{FontRole::Mono, true}) == "Regular");
    CHECK((TTF_GetFontStyle(fonts.get(FontStyle{FontRole::Mono, true}, 14.f)) & TTF_STYLE_BOLD) != 0);
}

TEST_CASE("the symbols font draws what an application's own fonts lack: the icons") {
    TtfSession ttf;
    constexpr Uint32 icon = 0xE0A0;   // a branch, of the Nerd Fonts
    const std::string own = std::string(PRISM_TEST_UI_FONT_PATH).replace(std::string(PRISM_TEST_UI_FONT_PATH).rfind("-Regular"), 8, "-Bold");
    prism::backends::SdlFontSet without, with;
    REQUIRE(without.open(PRISM_TEST_UI_FONT_PATH, own.c_str(), 14.f));
    CHECK_FALSE(TTF_FontHasGlyph(without.get(FontRole::Mono, 14.f), icon));
    REQUIRE(with.open(PRISM_TEST_UI_FONT_PATH, own.c_str(), 14.f, PRISM_TEST_MONO_FONT_PATH));
    using prism::render::FontStyle;
    for (const FontStyle style : {FontStyle{FontRole::Mono}, FontStyle{FontRole::Ui}, FontStyle{FontRole::Mono, true}})
        CHECK(TTF_FontHasGlyph(with.get(style, 14.f), icon));
    CHECK(with.get(FontRole::Mono, 20.f));   // a size change goes through the fallbacks
}

TEST_CASE("emoji draw from the bundled font, in every face, on the line of the text around") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    const std::string target = "\xf0\x9f\x8e\xaf", pin = "\xf0\x9f\x93\x8d";
    for (const prism::render::FontStyle style : {prism::render::FontStyle{FontRole::Ui}, {FontRole::Mono}, {FontRole::Ui, true}}) {
        const auto a = fonts.rasterize(target, 14.f, style), b = fonts.rasterize(pin, 14.f, style), text = fonts.rasterize("ab", 14.f, style);
        REQUIRE((a && b && text));
        CHECK((a->width != b->width || a->rgba != b->rgba));   // two boxes would be the same
        CHECK(std::abs(a->height - text->height) <= 1);
    }
}

namespace {
bool close(const std::uint8_t* p, int r, int g, int b) { return std::abs(p[0] - r) + std::abs(p[1] - g) + std::abs(p[2] - b) < 40; }

long pixels_like(const prism::render::TextBitmap& t, int r, int g, int b) {
    long n = 0;
    for (std::size_t i = 0; i < t.rgba.size(); i += 4) n += t.rgba[i + 3] > 200 && close(&t.rgba[i], r, g, b);
    return n;
}
} // namespace

TEST_CASE("an emoji has its own colours, in any face and size, the text around it the one asked") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    const std::string red = "\U0001F534", green = "\U0001F7E2";
    const auto blue = prism::core::Color::rgba(30, 60, 200);
    using prism::render::FontStyle;
    for (const FontStyle style : {FontStyle{FontRole::Ui}, FontStyle{FontRole::Mono}, FontStyle{FontRole::Ui, true}, FontStyle{FontRole::Mono, false, true}})
        for (const float size : {14.f, 28.f}) {
            const auto a = fonts.rasterize("MM " + red, size, style, blue), b = fonts.rasterize("MM " + green, size, style, blue);
            REQUIRE((a && b));
            CHECK((pixels_like(*a, 221, 46, 68) > size * 4 && pixels_like(*a, 120, 177, 89) == 0));
            CHECK((pixels_like(*b, 120, 177, 89) > size * 4 && pixels_like(*b, 221, 46, 68) == 0));
            CHECK((pixels_like(*a, 30, 60, 200) > size && pixels_like(*a, 255, 255, 255) == 0));
        }
}

TEST_CASE("several characters that make one emoji are one picture, as wide as one") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    const auto width = [&](const std::string& text, FontRole role) {
        const auto t = fonts.rasterize(text, 14.f, role);
        return t ? t->width : 0;
    };
    const std::string joiner = "\u200D", picture = "\uFE0F";
    for (const FontRole role : {FontRole::Ui, FontRole::Mono}) {
        const int one = width("\U0001F468", role);
        CHECK(one > 12);
        for (const std::string& text : {"\U0001F468" + joiner + "\U0001F469" + joiner + "\U0001F467", std::string{"\U0001F1EB\U0001F1F7"}, std::string{"\U0001F44D\U0001F3FD"},
                                        std::string{"\U0001F3F4\U000E0067\U000E0062\U000E0065\U000E006E\U000E0067\U000E007F"}, "1" + picture + "\u20E3", "\u2764" + picture + joiner + "\U0001F525", "\u26A0" + picture})
            CHECK_MESSAGE(std::abs(width(text, role) - one) <= 1, text);
        CHECK(width("\u26A0" + picture, role) != width("\u26A0", role));   // the sign alone stays a letter
        CHECK(std::abs(width("\u2705\u274C\U0001F680", role) - 3 * one) <= 2);
    }
}

TEST_CASE("the system's Chinese, Japanese and Korean fonts are found by name, best first, at most one a language") {
    const auto folder = std::filesystem::temp_directory_path() / "prism_cjk_fonts";
    std::filesystem::create_directories(folder / "deep");
    for (const char* name : {"NotoSansCJK-VF.ttc", "deep/wqy-zenhei.ttc", "deep/NotoSansCJK-Regular.ttc", "malgun.ttf", "Other.ttf"})
        std::ofstream{folder / name};
    const auto found = prism::backends::cjk_fonts_in({folder, folder / "nowhere"});
    REQUIRE(found.size() == 3);
    CHECK(std::filesystem::path{found[0].path}.filename() == "NotoSansCJK-Regular.ttc");
    CHECK(found[0].face == 0);
    CHECK(std::filesystem::path{found[1].path}.filename() == "NotoSansCJK-VF.ttc");
    CHECK(found[1].face != 0);   // its regular weight
    std::filesystem::remove_all(folder);
}

TEST_CASE("Chinese, Japanese and Korean letters draw from the system's fonts, where it has some") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    REQUIRE(fonts.rasterize("ab", 14.f, {FontRole::Ui, true}));   // a face open before the first such letter has them too
    const auto a = fonts.rasterize("\xe4\xb8\xad", 14.f, {FontRole::Ui, true}), b = fonts.rasterize("\xe6\x96\x87", 14.f, {FontRole::Ui, true});
    REQUIRE((a && b));
    if (prism::backends::cjk_fonts().empty()) {
        MESSAGE("no such font here");
        return;
    }
    CHECK((a->width != b->width || a->rgba != b->rgba));
}

TEST_CASE("a text with a zero byte, or cut in the middle of a letter, is drawn or not, and ends") {
    TtfSession ttf;
    prism::backends::SdlFontSet fonts;
    REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    using namespace std::string_literals;
    for (const std::string& text : {"a\0\xe2\x80\x99"s, "\0"s, "\xe4\xb8"s, "\xff\xfe"s, hebrew + "\0 b"s, "\xe4\xb8\xad\0\xe6\x96\x87"s}) {
        fonts.ready(text);
        fonts.rasterize(text, 14.f, FontRole::Ui);
    }
    CHECK(fonts.rasterize("ab", 14.f, FontRole::Ui));
}
