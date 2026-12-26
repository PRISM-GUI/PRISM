#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// What a code editor does for one who writes Markdown (a document whose language is "markdown").
namespace prism::text {

class Document;

[[nodiscard]] bool is_markdown(std::string_view language);

// What a line of a list or of a quote starts with, its margin included.
struct ListMark {
    std::size_t size;    // its bytes
    std::string next;    // what the line after it starts with: the next number, a box not ticked
    bool is_item;        // not a quote alone
};
[[nodiscard]] std::optional<ListMark> list_mark(std::string_view line);

// simplify: reads every line above it; keep the fences as the highlighter does if Enter is ever slow
[[nodiscard]] bool in_fenced_code(const Document& doc, std::size_t block);

// `words` as a link to `address`; "" when that is no web address alone, or the words cannot be a link's.
[[nodiscard]] std::string markdown_link(std::string_view words, std::string_view address);

} // namespace prism::text
