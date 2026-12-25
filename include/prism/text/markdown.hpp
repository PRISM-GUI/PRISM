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
// <br>, <kbd>...) and align="center" or "right"; an unknown tag stays as text. An image is a Style::image span over its
// words, which show until the program gives the picture (Document::images, set_picture); one written for light
// and for dark (<picture>, #gh-dark-mode-only) shows that of the theme.
// A <details> is a Section, closed unless it says `open`: a press on its summary shows it.
namespace prism::text {

[[nodiscard]] Document markdown(std::string_view source);

} // namespace prism::text
