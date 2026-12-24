#pragma once

#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

// Web addresses in plain text: a comment, a string, a log line.
namespace prism::text {

// http or https: what may open in a browser. Not a file, nor a program's own scheme.
[[nodiscard]] bool is_web_address(std::string_view text);

// The web address byte `at` of `line` lies in, as its first byte and the one past its last. The punctuation of the
// sentence round it is left out: a full stop, a quote, a bracket it does not open.
[[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>> web_address_at(std::string_view line, std::size_t at);

} // namespace prism::text
