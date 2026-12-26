#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <prism/render/picture_letters.hpp>

#include <string>

using namespace std::string_literals;
using prism::render::has_pictures;
using prism::render::picture_code;

namespace {
std::string utf8(std::u32string_view text) {
    std::string out;
    for (const char32_t c : text) {
        if (c < 0x80) { out += static_cast<char>(c); continue; }
        const int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
        out += static_cast<char>((more == 1 ? 0xC0 : more == 2 ? 0xE0 : 0xF0) | (c >> (6 * more)));
        for (int i = more - 1; i >= 0; --i) out += static_cast<char>(0x80 | ((c >> (6 * i)) & 0x3F));
    }
    return out;
}

std::string pictures(std::u32string text, bool all = true) {
    return prism::render::with_picture_codes(utf8(text), [](void* yes, char32_t) { return yes != nullptr; }, all ? &all : nullptr);
}

std::u32string codes(std::u32string text) {
    for (char32_t& c : text) c = picture_code(c);
    return text;
}
} // namespace

TEST_CASE("a character Unicode shows as a picture is one, others only when U+FE0F asks") {
    CHECK(pictures(U"ok \u2705 \U0001F680!") == utf8(U"ok " + codes(U"\u2705") + U" " + codes(U"\U0001F680") + U"!"));
    CHECK(pictures(U"\u26A0 \u26A0\uFE0F") == utf8(U"\u26A0 " + codes(U"\u26A0")));
    CHECK(pictures(U"\u2764") == utf8(codes(U"\u2764")));   // a heart is red
    CHECK(pictures(U"\u2705\uFE0E") == utf8(U"\u2705"));   // asked as text
    CHECK(pictures(U"\u00A9 \u00A9\uFE0F") == utf8(U"\u00A9 " + codes(U"\u00A9")));
}

TEST_CASE("the characters that make one picture stay together") {
    CHECK(pictures(U"1\uFE0F\u20E3 1") == utf8(codes(U"1\u20E3") + U" 1"));                    // a key
    CHECK(pictures(U"\U0001F468\u200D\U0001F4BB") == utf8(codes(U"\U0001F468\u200D\U0001F4BB")));   // at a computer
    CHECK(pictures(U"\U0001F3C3\u200D\u2642\uFE0F") == utf8(codes(U"\U0001F3C3\u200D\u2642")));
    CHECK(pictures(U"\U0001F3C3\u200D\u2642 \u2642") == utf8(codes(U"\U0001F3C3\u200D\u2642") + U" \u2642"));
    CHECK(pictures(U"\U0001F3F4\U000E0067\U000E007F \U000E0067") == utf8(codes(U"\U0001F3F4\U000E0067\U000E007F") + U" \U000E0067"));   // a region's flag
    CHECK(pictures(U"\u0645\u200D\u0647\u2705") == utf8(U"\u0645\u200D\u0647" + codes(U"\u2705")));   // Persian: its joiner stays
}

TEST_CASE("what the font does not have stays as it is written") {
    CHECK(pictures(U"\u2705 \u26A0\uFE0F x", false) == utf8(U"\u2705 \u26A0\uFE0F x"));
}

TEST_CASE("only a text that may have a picture is drawn in its own colour") {
    CHECK_FALSE(has_pictures("plain"));
    CHECK_FALSE(has_pictures(utf8(U"\u00E9t\u00E9 \u2192 \u2713 \u4E2D \u26A0")));
    CHECK((has_pictures(utf8(U"\U0001F534")) && has_pictures(utf8(U"\u26A0\uFE0F")) && has_pictures(utf8(U"\u274C"))));
    const auto red = prism::core::Color::rgba(200, 10, 20, 90), white = prism::core::Color::rgba(255, 255, 255);
    const auto plain = prism::render::text_ink("plain", red), picture = prism::render::text_ink(utf8(U"\u274C no"), red);
    CHECK((plain.rasterized == white && plain.tint == red));
    CHECK((picture.rasterized == prism::core::Color::rgba(200, 10, 20) && picture.tint == prism::core::Color::rgba(255, 255, 255, 90)));
}

TEST_CASE("a broken text ends, and keeps its bytes") {
    for (const std::string& text : {"\xF0\x9F"s, "\xE2"s, "a\0\xF0\x9F\x9A\x80"s, "\xFF\xFE\xEF\xB8\x8F"s, "\xEF\xB8\x8F"s, "\xF0\x9F\x9A\x80\xE2\x80\x8D"s})
        CHECK(prism::render::with_picture_codes(text, [](void*, char32_t) { return false; }, nullptr).size() == text.size());
}
