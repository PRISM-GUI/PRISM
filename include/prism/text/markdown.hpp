#pragma once

#include <prism/text/document.hpp>

#include <string_view>

// GitHub-flavoured Markdown into a text::Document, parsed by cmark-gfm (GitHub's CommonMark
// implementation, with tables, strikethrough, autolinks and task lists). Opt-in like HTTP: built
// as prism-markdown when meson finds or fetches cmark-gfm (-Dmarkdown=auto).
//
//   auto doc = text::markdown(readme);
//   vb.text_view(doc);
//
// Headings, paragraphs, quotes, list items (nested, numbered, task boxes), code block lines (with
// their language), rules and table rows each become a block; emphasis, strong, code, links and
// strikethrough become spans. A hard line break starts a new block of the same kind. GitHub's alerts
// and footnotes too, and the HTML it lets a document use (headings, lists, tables, <details>, links,
// <br>, <kbd>...), without attributes such as align; an unknown tag stays as text.
// simplify: a table row is one line of cells, an image shows its alt text, <details> is always open.
// Each when a document needs it.
namespace prism::text {

[[nodiscard]] Document markdown(std::string_view source);

} // namespace prism::text
