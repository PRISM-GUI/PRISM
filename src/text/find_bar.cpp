#include <prism/text/find_bar.hpp>

#include <algorithm>

namespace prism::text {

namespace {

bool capped(const FindBar& bar) { return bar.matches.size() == find_limit; }

void find_again(FindBar& bar, const Document& doc) {
    bar.matches = find_all(doc, bar.query.text, bar.options, find_limit);
}

std::optional<std::size_t> first_from(const std::vector<Range>& matches, Position from) {
    if (matches.empty()) return std::nullopt;
    const auto it = std::ranges::find_if(matches, [&](const Range& r) { return r.begin >= from; });
    return static_cast<std::size_t>((it == matches.end() ? matches.begin() : it) - matches.begin());
}

} // namespace

void refresh(FindBar& bar, const Document& doc, Position from) {
    find_again(bar, doc);
    bar.current = first_from(bar.matches, from);
}

void refresh_keep(FindBar& bar, const Document& doc) {
    find_again(bar, doc);
    if (bar.matches.empty()) bar.current.reset();
    else bar.current = std::min(bar.current.value_or(0), bar.matches.size() - 1);
}

void step(FindBar& bar, const Document& doc, int direction) {
    if (bar.matches.empty() || !bar.current) return;
    if (direction > 0 && capped(bar) && *bar.current + 1 == bar.matches.size())
        bar.matches = find_all(doc, bar.query.text, bar.options);
    const auto n = bar.matches.size();
    if (n == 0) { bar.current.reset(); return; }
    if (*bar.current >= n) bar.current = n - 1;
    bar.current = direction > 0 ? (*bar.current + 1) % n : (*bar.current + n - 1) % n;
}

std::string count_label(const FindBar& bar) {
    if (bar.query.text.empty()) return {};
    if (bar.matches.empty()) return "No results";
    if (capped(bar)) return std::to_string(find_limit) + "+";
    return std::to_string(bar.current.value_or(0) + 1) + " of " + std::to_string(bar.matches.size());
}

bool replace_current(FindBar& bar, Document& doc) {
    if (bar.options.fuzzy || !bar.current || *bar.current >= bar.matches.size()) return false;
    const auto after = doc.replace(bar.matches[*bar.current], bar.replacement.text);
    refresh(bar, doc, after);
    return true;
}

std::size_t replace_every(FindBar& bar, Document& doc) {
    const auto n = replace_all(doc, bar.query.text, bar.replacement.text, bar.options);
    refresh_keep(bar, doc);
    return n;
}

} // namespace prism::text
