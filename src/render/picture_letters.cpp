#include <prism/render/picture_letters.hpp>

#include <prism/core/utf8.hpp>

#include <algorithm>
#include <utility>

namespace prism::render {

namespace {
namespace utf8 = core::utf8;

constexpr char32_t joiner = 0x200D, as_text = 0xFE0E, as_picture = 0xFE0F;

// Emoji_Presentation=Yes below U+1F000: https://www.unicode.org/Public/UCD/latest/ucd/emoji/emoji-data.txt
// and U+2764, a heart that is written alone and meant red.
constexpr std::pair<char32_t, char32_t> pictures[] = {
    {0x231A, 0x231B}, {0x23E9, 0x23EC}, {0x23F0, 0x23F0}, {0x23F3, 0x23F3}, {0x25FD, 0x25FE}, {0x2614, 0x2615}, {0x2648, 0x2653},
    {0x267F, 0x267F}, {0x2693, 0x2693}, {0x26A1, 0x26A1}, {0x26AA, 0x26AB}, {0x26BD, 0x26BE}, {0x26C4, 0x26C5}, {0x26CE, 0x26CE},
    {0x26D4, 0x26D4}, {0x26EA, 0x26EA}, {0x26F2, 0x26F3}, {0x26F5, 0x26F5}, {0x26FA, 0x26FA}, {0x26FD, 0x26FD}, {0x2705, 0x2705},
    {0x270A, 0x270B}, {0x2728, 0x2728}, {0x274C, 0x274C}, {0x274E, 0x274E}, {0x2753, 0x2755}, {0x2757, 0x2757}, {0x2764, 0x2764}, {0x2795, 0x2797},
    {0x27B0, 0x27B0}, {0x27BF, 0x27BF}, {0x2B1B, 0x2B1C}, {0x2B50, 0x2B50}, {0x2B55, 0x2B55}};

// From U+1F000 on, those Unicode shows as text by itself (U+1F5A5) are pictures too: few fonts have a letter for them.
bool is_picture(char32_t c) {
    if (c >= 0x1F000) return c < 0x20000;
    const auto* at = std::ranges::lower_bound(pictures, c, {}, &std::pair<char32_t, char32_t>::second);
    return at != std::end(pictures) && at->first <= c;
}

// Quick, for the text of nearly every draw: no character of a picture, nor U+FE0F, begins with a smaller byte.
bool may_have_pictures(std::string_view text) {
    return std::ranges::any_of(text, [](char c) { return static_cast<unsigned char>(c) >= 0xE2; });
}

void append(std::string& out, char32_t c) {
    for (const int shift : {18, 12, 6, 0}) out += static_cast<char>(shift == 18 ? 0xF0 | (c >> 18) : 0x80 | ((c >> shift) & 0x3F));
}
} // namespace

bool has_pictures(std::string_view text) {
    if (!may_have_pictures(text)) return false;
    for (std::size_t i = 0; i < text.size(); i = utf8::next(text, i))
        if (const char32_t c = utf8::code_point(text, i); c == as_picture || is_picture(c)) return true;
    return false;
}

std::string with_picture_codes(std::string_view text, HasPicture drawn, void* font) {
    if (!has_pictures(text)) return std::string{text};
    std::string out;
    out.reserve(text.size() + 8);
    bool joins = false;   // the character before is a picture, or joins one to this
    for (std::size_t i = 0; i < text.size();) {
        const char32_t c = utf8::code_point(text, i);
        std::size_t end = utf8::next(text, i);
        const char32_t after = utf8::code_point(text, end);
        const bool spells = c > 0xE0000 && c < 0xE0080;
        const bool part = joins && (c == joiner || c == 0x20E3 || spells || text.substr(0, i).ends_with("\u200D"));
        const bool wanted = after != as_text && (after == as_picture || part || is_picture(c));
        const bool shown = wanted && drawn(font, picture_code(c));
        if (shown) append(out, picture_code(c));
        else out += text.substr(i, end - i);
        if (after == as_text || (shown && after == as_picture)) end = utf8::next(text, end);
        joins = shown;
        i = end;
    }
    return out;
}

TextInk text_ink(std::string_view text, core::Color color) {
    constexpr auto white = core::Color::rgba(255, 255, 255);
    if (!has_pictures(text)) return {white, color};
    return {core::Color::rgba(color.r, color.g, color.b), core::Color::rgba(255, 255, 255, color.a)};
}

} // namespace prism::render
