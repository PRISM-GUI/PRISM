#pragma once

#include <prism/text/document.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// Snippets as language servers write them (the LSP's syntax): text with stops that Tab goes through.
namespace prism::text {

// A stop's place in a snippet's text. `open` and `close` say in which order the ends come in the snippet: what tells
// apart those at one byte.
struct SnippetPlace {
    int number = 0;
    std::size_t begin = 0, end = 0;
    std::size_t open = 0, close = 0;
    bool operator==(const SnippetPlace&) const = default;
};

struct ParsedSnippet {
    std::string text;
    std::vector<SnippetPlace> places;   // a stop 0 is always there: at the end when the source has none
};

// `$1`, `${1:name}`, `${1|one,two|}` (the first one), `$0`; a number written again shows its first default. `\$`, `\}` and
// `\\` are the characters themselves. What is not a snippet's syntax is text.
// simplify: a variable gives its default or nothing, a transform is left out; upgrade: a table of variables from the caller.
[[nodiscard]] ParsedSnippet parse_snippet(std::string_view source);

// The stops of a snippet in the document, and the one being filled.
class SnippetStops {
public:
    void add(const ParsedSnippet& snippet, Position at);   // its text is in the document at `at`; several: in the document's order
    [[nodiscard]] std::vector<Range> current() const;
    [[nodiscard]] bool holds(Position caret) const;   // in the current stop
    [[nodiscard]] bool at_last() const { return current_ + 1 >= stops_.size(); }
    void step(int direction);   // stays at the first and the last
    void follow(const Replaced& edit);

private:
    struct Place {
        Range range;
        std::size_t open, close;
    };
    struct Stop {
        int number;
        std::vector<Place> places{};
    };
    std::vector<Stop> stops_;   // as Tab goes: 1, 2, ... and 0
    std::size_t current_ = 0;
    std::size_t ends_ = 0;      // how many ends were given an order
};

} // namespace prism::text
