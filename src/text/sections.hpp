#pragma once

#include <prism/text/document.hpp>

#include <cstddef>
#include <optional>
#include <vector>

// The sections of a document (Document::set_sections) as pure functions.
namespace prism::text {

// A section for each line whose next one is further in, up to the last line that is, or that leaves a brace open, up to
// the line ending it; blank lines belong to what follows them.
[[nodiscard]] std::vector<Section> sections_by_indent(const Document& doc);

// The line that names a section by indent: the namespace, the class or the function a brace alone on its line opens, and
// the first line of one written over several. Nothing for a brace that opens no more than a block, nor for a "public:".
[[nodiscard]] std::optional<std::size_t> named_by(const Document& doc, std::size_t head);
inline constexpr std::size_t furthest_name = 60;   // lines above the head: a longer list of arguments is not climbed

// Whether a line took the place of a line as far in, with the same braces: the sections by indent are then what they were.
[[nodiscard]] bool same_indent(const std::vector<Block>& before, const std::vector<Block>& after, std::size_t tab);

// After an edit that replaced `removed` blocks from `first` on by `inserted`. One edited inside opens.
[[nodiscard]] std::vector<Section> shifted_sections(std::vector<Section> sections, std::size_t first, std::size_t removed,
                                                    std::size_t inserted);

// What closed sections hide, with the folds given apart.
[[nodiscard]] std::vector<Fold> folds_with(std::vector<Fold> given, const std::vector<Section>& sections);

} // namespace prism::text
