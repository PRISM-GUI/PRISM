#include "sections.hpp"

#include <algorithm>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

namespace prism::text {

namespace {
constexpr std::size_t tab = 8;

// Nothing for a blank line.
std::optional<std::size_t> indent_of(std::string_view line) {
    std::size_t at = 0;
    for (const char c : line) {
        if (c == '\t') at += tab - at % tab;
        else if (c == ' ') ++at;
        else return c == '\r' ? std::nullopt : std::optional{at};
    }
    return std::nullopt;
}

struct Open {
    std::size_t head = 0, indent = 0;
};
} // namespace

std::vector<Section> sections_by_indent(const Document& doc) {
    std::vector<Section> out;
    std::vector<Open> open;   // the lines whose followers may be further in, each further in than the one before
    std::size_t last = 0;     // the last line that is not blank
    const auto close_down_to = [&](std::size_t indent) {
        for (; !open.empty() && open.back().indent >= indent; open.pop_back())
            if (last > open.back().head) out.push_back({.head = open.back().head, .count = last - open.back().head});
    };
    for (std::size_t i = 0; i < doc.size(); ++i) {
        const auto indent = indent_of(doc[i].text);
        if (!indent) continue;
        close_down_to(*indent);
        open.push_back({i, *indent});
        last = i;
    }
    close_down_to(0);
    std::ranges::sort(out, {}, &Section::head);
    return out;
}

bool same_indent(const std::vector<Block>& before, const std::vector<Block>& after) {
    return before.size() == 1 && after.size() == 1 && indent_of(before[0].text) == indent_of(after[0].text);
}

std::vector<Section> shifted_sections(std::vector<Section> sections, std::size_t first, std::size_t removed,
                                      std::size_t inserted) {
    const std::size_t past = first + removed;
    std::vector<Section> kept;
    for (Section s : sections) {
        const std::size_t end = s.head + 1 + s.count;
        if (first < end && past > s.head) {   // the edit is on it
            const bool only_its_head = first == s.head && removed == 1 && inserted == 1;
            if (!only_its_head) {
                if (first < s.head || past > end || (inserted == 0 && first == s.head)) continue;   // over one of its ends
                const std::size_t count = s.count + inserted;
                if (count <= removed) continue;
                s.count = count - removed;
                s.closed = false;
            }
        } else if (first <= s.head) {
            s.head = s.head - removed + inserted;
        }
        kept.push_back(s);
    }
    return kept;
}

std::vector<Fold> folds_with(std::vector<Fold> given, const std::vector<Section>& sections) {
    std::erase_if(given, [](const Fold& f) { return f.of_section; });
    for (const Section& s : sections)
        if (s.closed) given.push_back({.first = s.head + 1, .count = s.count, .label = {}, .of_section = true});
    std::ranges::sort(given, {}, &Fold::first);
    std::vector<Fold> apart;
    for (Fold& f : given) {
        if (apart.empty() || f.first > apart.back().first + apart.back().count) {
            apart.push_back(std::move(f));
            continue;
        }
        Fold& last = apart.back();
        last.count = std::max(last.first + last.count, f.first + f.count) - last.first;
        last.label.clear();   // it counted fewer
        last.of_section = last.of_section && f.of_section;
    }
    return apart;
}

} // namespace prism::text
