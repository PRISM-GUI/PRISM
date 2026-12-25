#include <prism/text/web_address.hpp>

#include <algorithm>

namespace prism::text {

namespace {

constexpr std::size_t longest = 4096;   // of an address, and how far back one may begin: a line can be a whole file

bool ends_address(char c) {
    constexpr std::string_view never = "<>\"`{}|\\^";
    return static_cast<unsigned char>(c) <= ' ' || c == '\x7f' || never.contains(c);
}

bool is_letter_or_digit(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// Without the punctuation at its end, and the closing brackets that close nothing in it: the text's, not the address's.
std::string_view without_the_texts_end(std::string_view address) {
    auto round = std::ranges::count(address, ')') - std::ranges::count(address, '(');
    auto square = std::ranges::count(address, ']') - std::ranges::count(address, '[');
    constexpr std::string_view trailing = ".,;:!?'*";
    for (; !address.empty(); address.remove_suffix(1)) {
        const char last = address.back();
        if (last == ')' && round > 0) --round;
        else if (last == ']' && square > 0) --square;
        else if (!trailing.contains(last)) break;
    }
    return address;
}

// 0 for one too long to be an address: cut, it would lead elsewhere.
std::size_t length_from(std::string_view rest, char before) {
    rest = rest.substr(0, longest + 1);
    const auto end = std::ranges::find_if(rest, [&](char c) { return ends_address(c) || (before == '\'' && c == '\''); });
    const auto size = static_cast<std::size_t>(end - rest.begin());
    return size > longest ? 0 : without_the_texts_end(rest.substr(0, size)).size();
}

std::size_t scheme_size(std::string_view text) {
    for (const std::string_view scheme : {"https://", "http://"})
        if (text.starts_with(scheme)) return scheme.size();
    return 0;
}

} // namespace

bool is_web_address(std::string_view text) { return scheme_size(text) != 0; }

std::optional<std::pair<std::size_t, std::size_t>> web_address_at(std::string_view line, std::size_t at) {
    for (std::size_t i = line.find("http", at < longest ? 0 : at - longest); i <= at && i != std::string_view::npos; i = line.find("http", i + 1)) {
        const char before = i == 0 ? ' ' : line[i - 1];
        const std::size_t scheme = scheme_size(line.substr(i));
        if (scheme == 0 || is_letter_or_digit(before)) continue;
        const std::size_t size = length_from(line.substr(i), before);
        if (size > scheme && at < i + size) return std::pair{i, i + size};
    }
    return std::nullopt;
}

} // namespace prism::text
