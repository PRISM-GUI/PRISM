#pragma once

#include <prism/core/types.hpp>

#include <string>
#include <string_view>

// Emoji are drawn as small pictures in colours of their own, from a font that names each by a code point of its own
// (picture_code): so a font of plain letters that has the same character is not taken for it, and U+26A0 stays a letter
// unless U+FE0F after it asks for the picture. scripts/make_emoji_font.py makes that font and has the same rule.
namespace prism::render {

// Where the font has the picture of `c`: a private-use code point. From U+E0000 on: the letters that spell a flag's region.
constexpr char32_t picture_code(char32_t c) { return c < 0x2000 ? 0xF8000 + c : c < 0xE0000 ? 0xF0000 + c : 0x1E000 + c; }

// Whether a character of `text` may be drawn as a picture.
bool has_pictures(std::string_view text);

// `text` with its pictures under their own code points, where `drawn` says the font has them; the others stay as they are.
using HasPicture = bool (*)(void* font, char32_t code);
std::string with_picture_codes(std::string_view text, HasPicture drawn, void* font);

// A text is rasterized in white and tinted by each draw, so that one bitmap serves every colour. One with pictures is
// rasterized in its own colour, since a tint would change theirs.
struct TextInk {
    core::Color rasterized, tint;
};
TextInk text_ink(std::string_view text, core::Color color);

} // namespace prism::render
