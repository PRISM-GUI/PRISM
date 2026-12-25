#pragma once

#include <prism/text/document.hpp>

#include <cstddef>
#include <vector>

// The sections of a document (Document::set_sections) as pure functions.
namespace prism::text {

// A section for each line whose next one is further in, up to the last line that is, or that leaves a brace open, up to
// the line ending it; blank lines belong to what follows them.
[[nodiscard]] std::vector<Section> sections_by_indent(const Document& doc);

// Whether a line took the place of a line as far in, with the same braces: the sections by indent are then what they were.
[[nodiscard]] bool same_indent(const std::vector<Block>& before, const std::vector<Block>& after);

// After an edit that replaced `removed` blocks from `first` on by `inserted`. One edited inside opens.
[[nodiscard]] std::vector<Section> shifted_sections(std::vector<Section> sections, std::size_t first, std::size_t removed,
                                                    std::size_t inserted);

// What closed sections hide, with the folds given apart.
[[nodiscard]] std::vector<Fold> folds_with(std::vector<Fold> given, const std::vector<Section>& sections);

} // namespace prism::text
