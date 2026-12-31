#include "html_tokens.hpp"

#include <algorithm>
#include <utility>

namespace prism::text::html {

namespace {

constexpr std::string_view spaces = " \t\r\n\f";

bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool in_name(char c) { return is_letter(c) || (c >= '0' && c <= '9') || c == '-'; }
// CommonMark's, which has neither '<' nor quotes there: so a tag that never ends is given up at the next
// '<', and reading a document takes a time in proportion to its size.
bool in_attribute(char c) { return in_name(c) || c == '_' || c == ':' || c == '.' || c == '@'; }
bool in_bare_value(char c) { return std::string_view{" \t\r\n\f\"'=<>`"}.find(c) == std::string_view::npos; }

std::string lower(std::string_view s) {
    std::string out{s};
    std::ranges::transform(out, out.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return out;
}

// Reads what is at `at`, and moves it on.
struct Reader {
    std::string_view source;
    std::size_t at = 0;

    [[nodiscard]] bool ended() const { return at >= source.size(); }
    [[nodiscard]] char now() const { return ended() ? '\0' : source[at]; }
    void skip(std::string_view any) { at = std::min(source.find_first_not_of(any, at), source.size()); }

    template <class In> std::string_view run(In in) {
        const std::size_t from = at;
        while (!ended() && in(source[at])) ++at;
        return source.substr(from, at - from);
    }

    std::string_view value() {
        const char quote = now();
        if (quote != '"' && quote != '\'') return run(in_bare_value);
        ++at;
        const auto inside = run([quote](char c) { return c != quote; });
        if (!ended()) ++at;
        return inside;
    }

    // Past "<!-- -->", "<!x>" and "<?x>"; false when none of them is here.
    bool skip_declaration() {
        if (at + 1 >= source.size() || (source[at + 1] != '!' && source[at + 1] != '?')) return false;
        const std::string_view end = source.substr(at).starts_with("<!--") ? "-->" : ">";
        const std::size_t found = source.find(end, at);
        at = found == std::string_view::npos ? source.size() : found + end.size();
        return true;
    }

    // The tag here; `at` is back where it was when there is none.
    bool tag(Token& t) {
        const std::size_t from = at++;
        t = {.kind = now() == '/' ? Token::Kind::close : Token::Kind::open, .text = {}, .at = from};
        if (t.kind == Token::Kind::close) ++at;
        if (is_letter(now())) {
            t.name = lower(run(in_name));
            while (attribute(t)) {}
        }
        if (t.name.empty() || now() != '>') {
            at = from;
            return false;
        }
        t.text = source.substr(from, ++at - from);
        return true;
    }

    // False when there is none here.
    bool attribute(Token& t) {
        skip(" \t\r\n\f/");
        const std::string name = lower(run(in_attribute));
        if (name.empty()) return false;
        if (name == "open") t.is_open = true;
        skip(spaces);
        if (now() != '=') return true;
        ++at;
        skip(spaces);
        const std::string_view v = value();
        for (const auto& [known, kept] : {std::pair{"href", &Token::href}, {"alt", &Token::alt}, {"src", &Token::src},
                                          {"width", &Token::width}, {"height", &Token::height}, {"align", &Token::align},
                                          {"srcset", &Token::srcset}, {"media", &Token::media}, {"data-tone", &Token::tone}, {"id", &Token::id},
                                          {"data-bubble", &Token::bubble}, {"data-max-width", &Token::max_width},
                                          {"data-time", &Token::time}, {"data-meta", &Token::time}})   // data-meta: the first name
            if (name == known) t.*kept = v;
        return true;
    }
};

} // namespace

std::vector<Token> tokens(std::string_view source) {
    std::vector<Token> out;
    Reader r{source};
    std::size_t text_from = 0;
    const auto text_until = [&](std::size_t to) {
        if (to > text_from) out.push_back({.text = std::string{source.substr(text_from, to - text_from)}, .at = text_from});
    };
    while ((r.at = source.find('<', r.at)) != std::string_view::npos) {
        const std::size_t from = r.at;
        Token t;
        const bool is_tag = !r.skip_declaration() && r.tag(t);
        if (r.at == from) {   // neither: '<' is text
            ++r.at;
            continue;
        }
        text_until(from);
        if (is_tag) out.push_back(std::move(t));
        text_from = r.at;
    }
    text_until(source.size());
    return out;
}

} // namespace prism::text::html
