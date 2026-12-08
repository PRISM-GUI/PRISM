#include <prism/text/find_bar.hpp>

#include <algorithm>

namespace prism::text {

namespace {

void find_again(FindBar& bar, const Document& doc) {
    bar.matches = find_all(doc, bar.query.text, bar.options, find_limit + 1);
    bar.more = bar.matches.size() > find_limit;
    if (bar.more) bar.matches.resize(find_limit);
}

void find_rest(FindBar& bar, const Document& doc) {
    bar.matches = find_all(doc, bar.query.text, bar.options);
    bar.more = false;
}

std::optional<std::size_t> first_from(const std::vector<Range>& matches, Position from) {
    if (matches.empty()) return std::nullopt;
    const auto it = std::ranges::find_if(matches, [&](const Range& r) { return r.begin >= from; });
    return static_cast<std::size_t>((it == matches.end() ? matches.begin() : it) - matches.begin());
}

std::optional<std::size_t> after_position(const std::vector<Range>& matches, Position p) {
    const auto it = std::ranges::find_if(matches, [&](const Range& r) { return r.begin >= p; });
    if (it == matches.end()) return std::nullopt;
    return static_cast<std::size_t>(it - matches.begin());
}

std::optional<std::size_t> before_position(const std::vector<Range>& matches, Position p) {
    const auto it = std::ranges::find_if(matches.rbegin(), matches.rend(), [&](const Range& r) { return r.begin < p; });
    if (it == matches.rend()) return std::nullopt;
    return static_cast<std::size_t>(matches.rend() - it - 1);
}

Position moved_by(Position p, const Change& c) {
    if (c.inserted == 0 && p.block >= c.first && p.block < c.first + c.removed) return {c.first, 0};
    if (p.block >= c.first + c.removed) p.block = p.block + c.inserted - c.removed;
    return p;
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

// simplify: the whole document is searched again per change; see the header for the ceiling and the upgrade.
void refresh_keep(FindBar& bar, const Document& doc, const Change& change) {
    if (!bar.current || *bar.current >= bar.matches.size()) return refresh_keep(bar, doc);
    const Range was = bar.matches[*bar.current];
    const Range now{moved_by(was.begin, change), moved_by(was.end, change)};
    find_again(bar, doc);
    const auto same = std::ranges::find(bar.matches, now);
    if (same != bar.matches.end()) bar.current = static_cast<std::size_t>(same - bar.matches.begin());
    else bar.current = first_from(bar.matches, now.begin);
}

void step(FindBar& bar, const Document& doc, int direction) {
    if (bar.matches.empty() || !bar.current) return;
    if (direction > 0 && bar.more && *bar.current + 1 == bar.matches.size()) find_rest(bar, doc);
    const auto n = bar.matches.size();
    if (n == 0) { bar.current.reset(); return; }
    if (*bar.current >= n) bar.current = n - 1;
    bar.current = direction > 0 ? (*bar.current + 1) % n : (*bar.current + n - 1) % n;
}

void step_from(FindBar& bar, const Document& doc, Range from, int direction) {
    const bool on_current = bar.current && *bar.current < bar.matches.size() && bar.matches[*bar.current] == from;
    if (on_current || bar.matches.empty() || !bar.current) return step(bar, doc, direction);
    if (direction > 0 && bar.more && !after_position(bar.matches, from.end)) find_rest(bar, doc);
    const auto& m = bar.matches;
    if (m.empty()) { bar.current.reset(); return; }
    const auto found = direction > 0 ? after_position(m, from.end) : before_position(m, from.begin);
    bar.current = found.value_or(direction > 0 ? 0 : m.size() - 1);
}

std::string count_label(const FindBar& bar) {
    if (bar.query.text.empty()) return {};
    if (bar.matches.empty()) return "No results";
    if (bar.more) return std::to_string(find_limit) + "+";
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
