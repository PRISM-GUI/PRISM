#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// The HTML a Markdown document may hold, cut into its text and its tags. Not a browser's parser: what
// GitHub lets a README use, written by hand.
namespace prism::text::html {

struct Token {
    enum class Kind { text, open, close };
    Kind kind = Kind::text;
    std::string text;             // of a text, entities still in; a tag as it was written
    std::string name{};           // of a tag, in lower case
    std::string href{}, alt{}, src{}, width{}, height{}, align{}, srcset{}, media{}, tone{}, id{};   // of an opening tag; tone: data-tone
    std::string bubble{}, max_width{}, time{};   // data-bubble, data-max-width, data-time
    bool is_open = false;         // <details open>
    std::size_t at = 0;           // where it starts in the source
};

// Comments and declarations are dropped. A '<' that starts no tag is text.
[[nodiscard]] std::vector<Token> tokens(std::string_view source);

} // namespace prism::text::html
