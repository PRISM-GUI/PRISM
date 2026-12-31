// Documents, plots, tables, trees and diagrams.
#include "bindings.hpp"

#include <nanobind/stl/map.h>

void bind_plot(nb::module_& m) {
    nb::class_<prism::text::AnsiDecoder>(m, "AnsiDecoder",
                                         "Terminal output as text and spans: SGR colours and looks, OSC 8 links; "
                                         "everything else is dropped. One per stream: a colour carries from line to line.")
        .def(nb::init<>())
        .def("line", [](prism::text::AnsiDecoder& d, const std::string& raw) { return ansi_line_to_python(d.line(raw)); },
             nb::arg("raw"),
             "One line of output as (text, spans); spans are (start, end, style) with byte offsets, "
             "or (start, end, \"link\", target). Feed it to document.append().");
    nb::class_<BoundDocument>(m, "BoundDocument", nb::dynamic_attr(), nb::is_weak_referenceable(),
                              "Bound handle for a Model's document field (prism.document()). Any "
                              "thread: reads block until the logic thread answers, edits are posted.")
        .def_prop_ro("text", &BoundDocument::text, "The whole text, lines joined by newlines.")
        .def("set_text", &BoundDocument::set_text, nb::arg("text"), nb::arg("markdown") = false,
             "Replace the text, as a file opened: no undo back to what was there. markdown=True "
             "reads it as Markdown (headings, lists, emphasis...).")
        .def("to_markdown", &BoundDocument::to_markdown, "The document written as Markdown.")
        .def("images", &BoundDocument::images,
             "The addresses of a Markdown document's images, each once, as written in it. Nothing is "
             "loaded for you: read those you trust and give them to set_image().")
        .def("set_image", &BoundDocument::set_image, nb::arg("address"), nb::arg("data") = nb::none(), nb::arg("scale") = 1.f, nb::arg("depth") = nb::none(),
             "Show this image file (its bytes) wherever the document has that address, also after a "
             "later set_text(); None shows its words again. scale=2 for one made twice as large, sharp "
             "on a dense screen. depth: how far it goes below the line the letters around it stand on, in "
             "units, a formula's; else its bottom is the text's. ValueError for a file that cannot be read. "
             "Any thread.")
        .def_prop_ro("language", &BoundDocument::language,
                     "The document's syntax highlighting language (\"py\", \"cpp\"...), or \"\".")
        .def("set_language", &BoundDocument::set_language, nb::arg("name"),
             "Set the syntax highlighting language; every code editor showing this document "
             "recolors. Any thread: posted to the logic thread.")
        .def("set_indent", &BoundDocument::set_indent, nb::arg("width"), nb::arg("tabs") = false,
             "How this document is indented: what Tab types in a code editor (spaces up to the next "
             "multiple of *width*, or a tab), and how far apart its tab stops are. 4 spaces at first. "
             "Any thread: posted.")
        .def_prop_ro("wrap", &BoundDocument::wrap, "What set_wrap() was given; None before.")
        .def("set_wrap", &BoundDocument::set_wrap, nb::arg("on"),
             "Whether long lines go on in the next row, in every view of this document. Until then a code "
             "editor and a log do not, a text view and a text editor do. Any thread: posted.")
        .def_prop_ro("indent_guides", &BoundDocument::indent_guides, "Whether set_indent_guides() turned them on.")
        .def_prop_ro("spaces_shown", &BoundDocument::spaces_shown, "Whether set_spaces_shown() turned them on.")
        .def("set_indent_guides", &BoundDocument::set_indent_guides, nb::arg("on"),
             "Whether every view of this document draws a thin line at each step of its indentation (not at first). "
             "Any thread: posted.")
        .def("set_spaces_shown", &BoundDocument::set_spaces_shown, nb::arg("on"),
             "Whether every view of this document shows its spaces as dots and its tabs as arrows, and underlines the "
             "no-break ones (not at first). Any thread: posted.")
        .def("set_close_pairs", &BoundDocument::set_close_pairs, nb::arg("on"),
             "Whether a code editor closes the brackets and quotes typed in this document (on at first). "
             "Any thread: posted.")
        .def("edit_lines", &BoundDocument::edit_lines, nb::arg("what"),
             "Edit the lines selected (or the caret's) in the editor showing this document that was "
             "last used, as one undo step: \"indent\", \"unindent\", \"comment\" (on or off, as the "
             "document's language writes them), \"move_up\", \"move_down\", \"duplicate\" or \"remove\". "
             "Nothing happens without an editor, or in a read-only one. Any thread: posted.")
        .def("add_carets", &BoundDocument::add_carets, nb::arg("where"),
             "Another caret in the editor last used, so that typing goes to each: \"above\" or \"below\" those "
             "there are, on the \"next_match\" of the selected text (first the word at the caret is selected) or on "
             "\"all_matches\". Escape leaves one caret. Any thread: posted.")
        .def("insert_snippet", &BoundDocument::insert_snippet, nb::arg("source"),
             "Put a snippet in place of the selection in the editor last used, as language servers write them: "
             "\"for ${1:x} in ${2:xs}:\\n\\t$0\". Tab and Shift+Tab go from stop to stop, what is typed in one goes to every "
             "place with its number, and Escape or the last stop ($0, else the end) ends it. Its tabs become the "
             "document's indent and its lines take the margin of the caret's. Nothing happens without an editor, or in a "
             "read-only one. Any thread: posted.")
        .def("highlighted", &BoundDocument::highlighted, nb::arg("block"),
             "One block's spans as (start, end, style), byte offsets in the block's text; style "
             "is the highlighter's name (\"keyword\", \"comment\"...). Empty without a language.")
        .def("find_all", &BoundDocument::find_all, nb::arg("needle"), nb::arg("case_sensitive") = true,
             nb::arg("whole_word") = false, nb::arg("fuzzy") = false,
             "Byte offsets (start, end) of every match, in order. fuzzy: typo-tolerant "
             "(Bitap, up to 2 errors for 8 letters or more: \"funcion\" finds function); the other two flags are ignored.")
        .def("open_find", &BoundDocument::open_find, nb::arg("query") = nb::none(), nb::arg("replace") = false,
             "Open the find bar of the editor showing this document that was last used (else the "
             "first), searching for *query* (default: the selection, else the last query). "
             "replace: with the replace row (not in a read-only editor). Any thread: posted.")
        .def("find_step", &BoundDocument::find_step, nb::arg("direction"),
             "Go to the next (1) or previous (-1) match of the bar of the editor showing this "
             "document that was last used. A closed bar opens first, on the selection when it is within one "
             "line, else the last query. Nothing happens when no editor shows the document. Any thread: posted.")
        .def("close_find", &BoundDocument::close_find,
             "Close the find bars of every editor showing this document, and make a view shown later "
             "start without one (the query and toggles are remembered): for an app that closes the file. "
             "A view rebuilt while the document stays shown keeps its bar. Any thread: posted.")
        .def("replace_all", &BoundDocument::replace_all, nb::arg("needle"), nb::arg("with_"),
             nb::arg("case_sensitive") = true, nb::arg("whole_word") = false,
             "Replace every match, as one undo step. Returns how many.")
        .def("set_line_changes", &BoundDocument::set_line_changes, nb::arg("changes"), nb::arg("tint") = false,
             "Lines changed since a reference (a version control's last commit), drawn as bars in a "
             "code editor's gutter: (first_block, count, \"added\" | \"modified\" | \"deleted\"); a deletion "
             "has count 0 and marks the place before first_block. tint=True shades the changed lines "
             "across the text as well. Any thread: posted.")
        .def("set_line_coverage", &BoundDocument::set_line_coverage, nb::arg("covered"), nb::arg("missed"),
             "Lines (from 0) a test ran and lines none did: their numbers are coloured in a code editor's "
             "gutter, and a missed line has a stripe. Edits move them; an edited line loses its own. "
             "Any thread: posted.")
        .def_prop_ro("line_coverage", &BoundDocument::line_coverage,
                     "[(line, covered)] as set_line_coverage gave and edits left them. Read as caret is.")
        .def_prop_ro("line_changes", &BoundDocument::line_changes, "The changed lines set_line_changes gave.")
        .def_prop_ro("line_changes_tinted", &BoundDocument::line_changes_tinted,
                     "Whether set_line_changes was given tint=True. Read as caret is.")
        .def("set_phantom_lines", &BoundDocument::set_phantom_lines, nb::arg("lines"),
             nb::arg("words") = std::map<std::int64_t, std::vector<PyWord>>{},
             "Read-only rows shown above a block, outside the text (not selected or copied): "
             "[(block, kind, rows, tag)], block == the line count for after the last line, kind "
             "\"removed\" (one row per string: lines gone from the text) or \"header\" (the words of a "
             "heading row), tag an int of your choosing given back by set_phantom_click(). Edits move "
             "them like gutter marks. words, by tag: [(row, begin, end)], the bytes that changed in a "
             "removed row, shown stronger. Each call replaces all of them; an unknown kind raises "
             "ValueError. Any thread: posted.")
        .def("set_folds", &BoundDocument::set_folds, nb::arg("folds"),
             "Lines not shown: [(first, count, label)], one row with the label standing for each (empty: "
             "how many lines). A press on it opens it, as does a caret, a jump or an edit that goes "
             "in; the arrow keys go over. Ranges that meet become one. Edits move them. Each call "
             "replaces all of them. Any thread: posted.")
        .def_prop_ro("folds", &BoundDocument::folds, "The folds now: without those opened since. A read.")
        .def("set_sections", &BoundDocument::set_sections, nb::arg("sections"),
             "Lines the user can close: [(head, count, closed)], a line that stays and how many under it "
             "hide. A triangle beside the line opens and closes it. One closed before stays closed; "
             "edits move them. Each call replaces all of them. Any thread: posted.")
        .def("set_sections_by_indent", &BoundDocument::set_sections_by_indent, nb::arg("on") = true,
             "Code folding: a section under each line whose next one is further in, kept so as the "
             "text changes. Any thread: posted.")
        .def_prop_rw("kept_heads", &BoundDocument::kept_heads, &BoundDocument::set_kept_heads,
             "Of the open sections the first shown line is in, how many first lines at most stay at the top, the "
             "outermost first, over the text that scrolls under them. A press on one goes there. 0, as at first: none. "
             "Any thread: posted.")
        .def_prop_ro("sections", &BoundDocument::sections, "The sections now: [(head, count, closed)]. A read.")
        .def("close_section", &BoundDocument::close_section, nb::arg("block"),
             "Closes the innermost open section that line `block` begins or is in. Any thread: posted.")
        .def("open_section", &BoundDocument::open_section, nb::arg("block"),
             "Opens the closed section that line `block` begins, or that hides it. Any thread: posted.")
        .def("observe_sections", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_sections(cb), cb);
        }, nb::arg("callback"),
             "Call callback(sections) when sections are opened or closed, by the user or the app, with .sections as it "
             "is then: to keep which are closed.")
        .def_prop_ro("section_ids", &BoundDocument::section_ids,
                     "Of a Markdown text's <details id=\"...\"> folds, by id, whether each is closed. A read.")
        .def("observe_section_ids", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_section_ids(cb), cb);
        }, nb::arg("callback"),
             "Call callback({id: closed}) when a <details id=\"...\"> fold is opened or closed, by the user or the app. "
             "A fold keeps its state by its id through set_text(), wherever it moves; one with no id, by its summary "
             "and its order.")
        .def("close_sections", &BoundDocument::close_sections, "Closes every section. Any thread: posted.")
        .def("open_sections", &BoundDocument::open_sections, "Opens every section. Any thread: posted.")
        .def("set_changed_words", &BoundDocument::set_changed_words, nb::arg("words"),
             "What changed within lines: [(block, begin, end)] in bytes, shown stronger than the tint of "
             "set_line_changes. An edited line loses its own. Each call replaces all of them. Any "
             "thread: posted.")
        .def("set_lit_lines", &BoundDocument::set_lit_lines, nb::arg("blocks"),
             "Lines the app points at (those an assembly line comes from), by their numbers from 0: shaded across in a "
             "colour of their own, moved by edits. Replaces those set before; [] for none. Any thread: posted.")
        .def_prop_ro("lit_lines", &BoundDocument::lit_lines, "The lines lit now, in order; they follow edits. A read.")
        .def("set_uses", &BoundDocument::set_uses, nb::arg("uses"),
             "The other uses of the name under the caret: [(block, begin, end)] in bytes, a wash behind them "
             "until the next edit. Each call replaces all of them. Any thread: posted.")
        .def_prop_ro("uses", &BoundDocument::uses, "The uses lit now, as set_uses gave them. A read.")
        .def("set_call_hint", &BoundDocument::set_call_hint, nb::arg("at"), nb::arg("text"),
             nb::arg("lit") = BlockByte{0, 0}, nb::arg("note") = "",
             "What a call takes, on a card above *at*, the (block, byte) of its opening bracket, in the editor that "
             "has the keyboard. *lit*: the bytes (begin, end) of *text* that are the argument typed now, drawn bold; "
             "*note* goes under it. Shown until end_call_hint() or Escape. Any thread: posted.")
        .def("end_call_hint", &BoundDocument::end_call_hint, "Takes the call hint away. Any thread: posted.")
        .def_prop_ro("call_hint", &BoundDocument::call_hint, "The text of the call hint shown, None without one.")
        .def_prop_ro("phantom_lines", &BoundDocument::phantom_lines,
                     "The phantom lines now, as set_phantom_lines gave them, after edits moved them. A read.")
        .def("set_phantom_click", &BoundDocument::set_phantom_click, nb::arg("fn"),
             "Call fn(tag, word) when a word of a header phantom line is pressed, word the clicked "
             "string. The press moves no caret and selects nothing. Logic thread, like set_gutter_click().")
        .def("undo", &BoundDocument::undo,
             "Any thread. Takes back the last edit, as Ctrl+Z in the editor; False when there is none.")
        .def("redo", &BoundDocument::redo,
             "Any thread. Makes the last undone edit again, as Ctrl+Shift+Z; False when there is none.")
        .def("break_undo_group", &BoundDocument::break_undo_group,
             "What was edited until now and what is edited next are undone apart. Without it an edit on the lines the "
             "last one changed joins its undo step, so Ctrl+Z also takes back what was typed before it. Any thread: posted.")
        .def("replace", &BoundDocument::replace, nb::arg("start"), nb::arg("end"), nb::arg("with_"),
             "Replace the range (block, byte) to (block, byte) by with_, which may hold newlines, as one "
             "undo step: a formatter's edits, or any edit list, made into one change.")
        .def("replace_each", &BoundDocument::replace_each, nb::arg("ranges"), nb::arg("with_"),
             "Replace each range ((block, byte), (block, byte)) by with_, as one undo step: a rename. "
             "Any order; each within one line, none overlapping, else ValueError and nothing changes. "
             "Returns how many.")
        .def("observe", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe(cb), cb);
        }, nb::arg("callback"), kObserveDoc)
        .def_prop_ro("caret", &BoundDocument::caret,
                     "The caret of the editor showing this document, as (block, byte); with no "
                     "editor, the one the next editor opens at. Any thread: waits for the logic "
                     "thread's answer.")
        .def_prop_ro("selection", &BoundDocument::selection,
                     "The selected text's ((block, byte), (block, byte)), in document order; both "
                     "ends equal when nothing is selected. Read as caret is.")
        .def_prop_ro("selections", &BoundDocument::selections,
                     "Every selection of the editor last used, as ((block, byte), (block, byte)): where it "
                     "started, then its caret; the main one last. More than one with several carets. Read as caret is.")
        .def("set_selections", &BoundDocument::set_selections, nb::arg("ranges"),
             "Select in the editor last used, [((block, byte), (block, byte)), ...] as `selections` gives them: where "
             "each starts, then its caret; the main one last. Any thread: posted.")
        .def("set_key_handler", &BoundDocument::set_key_handler, nb::arg("handler").none(),
             "For modal editing: handler(kind, value) gets what is pressed, typed or pasted in an editor of this document "
             "before the menus, Tab and the editor: (\"key\", \"Ctrl+D\"), (\"text\", \"a\"), (\"paste\", \"...\"). True: taken, "
             "nobody else sees it. A press that types comes only as its text. The keys that move in an open completion "
             "list stay its own, and those of the find bar. None: no handler. Called on the logic thread; it must not block.")
        .def("set_paste_image", &BoundDocument::set_paste_image, nb::arg("handler").none(),
             "For a picture pasted in an editor of this document, which holds only text: handler(mime, data), \"image/png\" and its "
             "bytes, saves it and writes its name, say. None: such a paste does nothing. Called on the logic thread.")
        .def("set_caret_shape", &BoundDocument::set_caret_shape, nb::arg("shape"),
             "\"bar\" (the usual one), \"block\" or \"underline\", as wide as the character under it. Any thread: posted.")
        .def_prop_ro("visible_lines", &BoundDocument::visible_lines,
                     "The lines wholly in sight in the editor last used: (the first, how many). Read as caret is.")
        .def("scroll_to_line", &BoundDocument::scroll_to_line, nb::arg("block"), nb::arg("place") = "middle",
             "Bring a line to the \"top\", \"middle\" or \"bottom\" of the editor last used; its caret stays. Any thread: posted.")
        .def("suggest", &BoundDocument::suggest, nb::arg("block"), nb::arg("byte"), nb::arg("text"),
             "Propose a text for what comes next at a position, one line or several. It is drawn greyed in the editor that has the "
             "caret there: Tab writes it, Ctrl+Right (Option+Right) its next word. Typing its letters keeps the rest of it; any "
             "other edit, a caret that goes elsewhere and Escape drop it. An empty text: none. Any thread: posted.")
        .def_prop_ro("suggestion", &BoundDocument::suggestion,
                     "What suggest() proposed and is still there: (block, byte, text), or None. A read.")
        .def("go_to_bracket", &BoundDocument::go_to_bracket, nb::arg("select") = false,
             "From the bracket at the caret of the editor last used to the one that goes with it, or to the one open around "
             "the caret; select=True: select from one to the other, both too. Any thread: posted.")
        .def("complete", &BoundDocument::complete, nb::arg("asked") = false,
             "Open the completions at the caret, as a letter typed does; asked=True: as Ctrl+Space, even with no word there. "
             "Any thread: posted.")
        .def("set_caret", &BoundDocument::set_caret, nb::arg("block"), nb::arg("byte"),
             nb::arg("extend") = false,
             "Move the caret of every editor showing this document and scroll it into view "
             "(go-to-definition). extend=True keeps the anchor where the caret was: a selection. "
             "Any thread: posted to the logic thread.")
        .def("jump_to", &BoundDocument::jump_to, nb::arg("block"), nb::arg("byte"), nb::arg("end") = nb::none(),
             "Go to a place the user asked for (a definition, a search hit, an error): every editor "
             "showing this document brings its line to the middle, unless it is near it already, and "
             "lights it for a moment. `end`, a (block, byte): the text up to there is selected. "
             "Any thread: posted to the logic thread.")
        .def("focus", &BoundDocument::focus,
             "Give the keyboard to the editor showing this document that was last used, so that typing "
             "goes to the text: for a file just opened. Before an editor shows it, the first one takes it. "
             "Any thread: posted to the logic thread.")
        .def_prop_ro("has_selection", &BoundDocument::has_selection,
                     "Whether text is selected in the view last used, a page to read (vb.text_view, a transcript) too.")
        .def_prop_ro("selected_text", &BoundDocument::selected_text, "The text selected there; empty when none.")
        .def("observe_selection", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_selection(cb), cb);
        }, nb::arg("callback"),
             "Call callback(((block, byte), (block, byte))) whenever what is selected changes, in document order; "
             "callback(None) when nothing is selected any more. A page to read tells it too.")
        .def("observe_caret", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_caret(cb), cb);
        }, nb::arg("callback"),
             "Call callback((block, byte)) whenever this document's caret moves.")
        .def("observe_focus", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_focus(cb), cb);
        }, nb::arg("callback"),
             "Call callback() whenever the keyboard comes to an editor or a page showing this document: by a "
             "click, by Tab or by focus().")
        .def("set_marks", &BoundDocument::set_marks, nb::arg("marks"),
             "Replace the document's marks, as [(block, begin_byte, end_byte, kind, message)] "
             "with kind \"error\", \"warning\" or \"info\". Every view of the document draws "
             "them as an underline in the kind's colour plus a dot in the gutter. Any thread: "
             "posted to the logic thread.")
        .def("set_completer", &BoundDocument::set_completer, nb::arg("source"),
             "Call source(block, byte) when completion opens, returning [(label, insert, "
             "detail)] or [(label, insert, detail, snippet)]: with snippet True, insert is one, as "
             "insert_snippet() takes it. A fifth, (before, after), says how many bytes around the caret it "
             "replaces, else the word typed; a sixth, True, that taking it does more than write it (it adds "
             "an import), so it is offered even when typed whole. Called on the logic thread; it must not block — call "
             "refresh_completion() when a later answer arrives.")
        .def("set_completes_after", &BoundDocument::set_completes_after, nb::arg("endings"),
             "Once one of these strings is typed the list opens by itself, as after a word's letter: \".\", \"->\" and "
             "\"::\" for members. With nothing typed the list is in the completer's order. Any thread: posted.")
        .def("refresh_completion", &BoundDocument::refresh_completion,
             "Re-ask the completer for an open completion list. Any thread: posted.")
        .def("set_completion_about", &BoundDocument::set_completion_about, nb::arg("source"), nb::arg("markdown") = false,
             "Call source((label, insert, detail, snippet)) for the completion picked in the open list: the string it returns "
             "(None: nothing) shows beside the list. markdown=True: it is Markdown. Same threading as set_hover(); "
             "refresh_completion_about() asks again.")
        .def("refresh_completion_about", &BoundDocument::refresh_completion_about)
        .def("set_hover", &BoundDocument::set_hover, nb::arg("source"), nb::arg("markdown") = false,
             "Call source(block, byte) after the pointer rests on text, returning a string to "
             "show in a tooltip or None. markdown=True: the string is Markdown (a language "
             "server's docs), drawn with its headings, code and emphasis. Called on the logic "
             "thread; it must not block — call refresh_hover() when the answer arrives.")
        .def("set_gutter_hover", &BoundDocument::set_gutter_hover, nb::arg("source"),
             nb::arg("markdown") = false,
             "Call source(block) after the pointer rests on a line's number gutter (code_editor "
             "with line numbers), returning a string to show in a tooltip or None: the line's "
             "diagnostics. markdown=True: the string is Markdown. Same threading as set_hover(); "
             "refresh_hover() asks it again.")
        .def("set_gutter_click", &BoundDocument::set_gutter_click, nb::arg("fn"),
             "Call fn(block) when a line's number gutter is pressed (code_editor with line numbers): "
             "toggle a breakpoint. The press moves no caret and selects nothing. Logic thread, like "
             "set_hover().")
        .def("set_margin_texts", &BoundDocument::set_margin_texts, nb::arg("texts"), nb::arg("limit") = 30,
             "Short muted texts in a column left of the line numbers (code_editor), who wrote the lines and when: "
             "[(first, count, text)] or [(first, count, text, tooltip)] for lines first to first + count - 1. Neighbours "
             "that say the same show it once. The column is as wide as the longest text, *limit* characters at most: a "
             "longer one ends with an ellipsis, and its tooltip says it whole. Edits move them; a new line has none. Each "
             "call replaces all of them, [] takes the column away. Any thread: posted.")
        .def_prop_ro("margin_texts", &BoundDocument::margin_texts,
                     "The margin texts now: [(first, count, text, tooltip)], after edits moved them. A read.")
        .def("set_margin_click", &BoundDocument::set_margin_click, nb::arg("fn"),
             "Call fn(block) when a line's margin text is pressed; the press moves no caret. Logic thread, like "
             "set_gutter_click().")
        .def("set_inlay_hints", &BoundDocument::set_inlay_hints, nb::arg("hints"),
             "Small muted texts shown within the lines, [(block, byte, text)]: types, the names of arguments. They are no "
             "part of the text: the caret, a selection, a copy and the find pass over them, and the lines wrap with them. "
             "Write the spaces around one in its text. Edits move them; erasing the text around one takes it away. Each "
             "call replaces all of them. Any thread: posted.")
        .def_prop_ro("inlay_hints", &BoundDocument::inlay_hints,
                     "The inlay hints now: [(block, byte, text)], after edits moved them. A read.")
        .def("set_semantic_spans", &BoundDocument::set_semantic_spans, nb::arg("spans"),
             "Colours laid over the language's, [(block, begin, end, style)] with byte offsets and the style names of "
             "highlighted(): a language server's semantic tokens. They win where they are; highlighted(), folding, brackets "
             "and the find do not know of them. Edits move them, and take those whose text they change. Each call replaces "
             "all of them. ValueError for an unknown style. Any thread: posted.")
        .def_prop_ro("semantic_spans", &BoundDocument::semantic_spans,
                     "The semantic spans now: [(block, begin, end, style)], after edits moved them. A read.")
        .def("set_link_click", &BoundDocument::set_link_click, nb::arg("fn"),
             "Call fn(target) when a link in the text is clicked (a log_view's links, or any "
             "document with link spans): a press and release without moving. The click moves no "
             "caret. Logic thread, like set_gutter_click().")
        .def("append", &BoundDocument::append, nb::arg("lines"), nb::arg("max_lines") = 0,
             "Add lines at the end, no undo step. Each line is a str or (text, spans), a span "
             "(start, end, style) with byte offsets, or (start, end, \"link\", target); style is a "
             "name such as \"ansi_red\" (see AnsiDecoder.line). max_lines > 0 drops the oldest lines "
             "to stay within it. ValueError for an unknown style or offsets outside the text. Any "
             "thread: posted.")
        .def("spans", &BoundDocument::spans, nb::arg("block"),
             "The spans stored on one block, as (start, end, style) or (start, end, \"link\", target) "
             "with byte offsets: what append(), Markdown or rich editing put there. IndexError for a "
             "block past the end.")
        .def("clear", &BoundDocument::clear, "Empty the document, no undo step. Any thread: posted.")
        .def("set_gutter_marks", &BoundDocument::set_gutter_marks, nb::arg("marks"),
             "Replace the marks beside the line numbers, as [(block, kind)] or [(block, kind, tag)], tag an int of the app's choosing, with kind \"breakpoint\" (a filled "
             "dot), \"breakpoint-disabled\" (hollow), \"breakpoint-conditional\" (a dot with a mark "
             "inside), \"logpoint\" (a diamond) or \"bookmark\" (a ribbon left of the number, beside any other mark); another "
             "kind raises ValueError. A breakpoint hides a diagnostic's dot on its line; an edit above moves the dot with its line, and its tag with it (the tag is gone "
             "only with the dot). Any thread: posted.")
        .def("gutter_marks", &BoundDocument::gutter_marks,
             "The marks beside the line numbers now, as [(block, kind, tag)] (tag None when the app gave none): after "
             "edits moved them, not just what set_gutter_marks gave. Waits for the logic thread's answer.")
        .def("paused_line", &BoundDocument::paused_line, "The paused line, or None; follows edits.")
        .def("observe_gutter_marks", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_gutter_marks(cb), cb);
        }, nb::arg("callback"),
             "Call callback([(block, kind, tag)]) on the logic thread after an edit moved or dropped a "
             "breakpoint; not for the app's own set_gutter_marks.")
        .def("set_line_notes", &BoundDocument::set_line_notes, nb::arg("notes"),
             "Replace the notes drawn after the end of lines, as [(block, text)] or [(block, text, tone)] "
             "with tone one of normal, muted (the default), error, warning, info; an unknown tone raises "
             "ValueError: a debugger's inline values (\"x = 42\"). After the line's last row, clipped at the view's right edge; "
             "not part of the text, not selected or copied; several on one line are joined with two spaces, in the most severe of their tones. They do NOT follow edits: set them again, "
             "or [] to clear them (on every resume). Any thread: posted.")
        .def("set_paused_line", &BoundDocument::set_paused_line, nb::arg("block").none(),
             "Shade the whole line `block` and put an arrow in its gutter (the line a debugger is "
             "stopped on); every view scrolls it into view. None clears it. Any thread: posted.")
        .def("observe_completing", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_completing(cb), cb);
        }, nb::arg("callback"),
             "Call callback((label, insert, detail, snippet)) once a completion of the list was taken, just before "
             "it is written. What the callback changes in the document undoes with it: the import the name needs.")
        .def("observe_follow", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_follow(cb), cb);
        }, nb::arg("callback"),
             "Call callback((block, byte)) on a Ctrl+click (Cmd+click) in an editor of this "
             "document: follow the symbol there (go to its definition). The caret is already there.")
        .def("refresh_hover", &BoundDocument::refresh_hover,
             "Re-ask the hover source at the pointer. Any thread: posted.");
#ifdef PRISM_PYTHON_MARKDOWN
    m.attr("has_markdown") = true;
#else
    m.attr("has_markdown") = false;
#endif

    prism_py::bind_plot_hits(m);
    auto bound_plot = nb::class_<BoundPlot>(m, "BoundPlot", nb::dynamic_attr(), nb::is_weak_referenceable(),
                          "Bound handle for a Model's plot field. All mutation methods may "
                          "be called from any thread — each is one posted operation on the "
                          "logic thread (replace_series and the set_...() are a single post, so "
                          "concurrent calls never leave the plot mid-update); series_count/series_len "
                          "are dispatched reads that block until the logic thread answers.");
    prism_py::bind_plot_methods(bound_plot);
    auto plot_handle = nb::class_<PlotHandle>(m, "PlotHandle", nb::dynamic_attr(), nb::is_weak_referenceable(),
                           "Standalone plot (owns its state) — for quick tests and non-model "
                           "usage. Same methods and thread rules as BoundPlot.");
    plot_handle.def(nb::init<>());
    prism_py::bind_plot_methods(plot_handle);
}

void bind_tree_table(nb::module_& m) {
    g_tree_row_type = new nb::object(
        nb::module_::import_("collections").attr("namedtuple")(
            "TreeRow",
            nb::make_tuple("label", "depth", "has_children", "expanded", "selected", "checked", "note")));
    // namedtuple() infers __module__ from the calling frame — meaningless from
    // C++; point it at the public package instead.
    nb::setattr(*g_tree_row_type, "__module__", nb::str("prism"));
    m.attr("TreeRow") = *g_tree_row_type;

    nb::class_<BoundTable>(m, "BoundTable", nb::dynamic_attr(), nb::is_weak_referenceable(),
                           "Bound handle for a Model's table over a Python object "
                           "(prism.table_field): place it with vb.table(handle).")
        .def("refresh", &BoundTable::refresh,
             "The source changed: the table reads it again. Any thread; posted to the logic thread.")
        .def_prop_rw("columns", &BoundTable::get_columns, &BoundTable::set_columns,
                     "The columns shown, by source index, left to right ([]: all). Dragging a "
                     "header rewrites it; setting it hides or reorders columns. Any thread.")
        .def_prop_rw("filter", &BoundTable::get_filter, &BoundTable::set_filter,
                     "The filter box's text (vb.table(..., filter=True)): the rows shown hold every "
                     "word of it, in some shown column, ignoring case. Setting it filters. Any thread.")
        .def_prop_rw("filter_fuzzy", &BoundTable::get_filter_fuzzy, &BoundTable::set_filter_fuzzy,
                     "Whether the filter matches letters in order (\"gw\": get_widget) instead of "
                     "substrings: the Fuzzy button's state. Any thread.")
        .def_prop_rw("sort", &BoundTable::get_sort, &BoundTable::set_sort, nb::arg("sort").none(),
                     "What the rows are sorted by: (column, descending), or None for the source's "
                     "order. A click on a header changes it; setting it sorts. Any thread.")
        .def_prop_rw("selection", &BoundTable::get_selection, &BoundTable::set_selection,
                     "The selected rows, by their row in the source, ascending. Setting it selects rows. Any thread.")
        .def("reveal", &BoundTable::reveal, nb::arg("row"),
             "Selects a row alone, by its place in the source, and scrolls to it, clearing the filter when it hides "
             "the row; past the end, does nothing. A table not shown yet does it when it is. Any thread: posted.")
        .def("observe_selection", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundTable&>(self).observe_selection(cb), cb);
        }, nb::arg("callback"), kObserveDoc)
        .def("observe_activate", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundTable&>(self).observe_activate(cb), cb);
        }, nb::arg("callback"),
           "cb(row) when a row is opened, with its row in the source: double-clicked (a cell that "
           "can be edited is edited instead), or Enter on the current row. Subscribe before the app "
           "runs. The subscription lives as long as this handle (or its Model) does.")
        .def("observe_cell_click", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundTable&>(self).observe_cell_click(cb), cb);
        }, nb::arg("callback"),
           "cb(row, column) on a plain click on a cell, with its place in the source; the click also selects "
           "the row. Subscribe before the app runs. The subscription lives as long as this handle (or its Model) does.");

    nb::class_<BoundTree>(m, "BoundTree", nb::dynamic_attr(), nb::is_weak_referenceable(),
                          "Bound handle for a Model's tree field. refresh() may be called "
                          "from any thread (posted to the logic thread); rows() is a "
                          "dispatched read that blocks until the logic thread answers.")
        .def("refresh", &BoundTree::refresh,
             "Any thread; posted to the logic thread. Re-pulls rows from the tree source.")
        .def_prop_rw("filter", &BoundTree::get_filter, &BoundTree::set_filter,
                     "The filter box's text (vb.tree(..., filter=True)): the rows shown are the nodes "
                     "whose label holds every word of it, ignoring case, and the nodes holding them. "
                     "Setting it filters. Any thread.")
        .def_prop_rw("filter_fuzzy", &BoundTree::get_filter_fuzzy, &BoundTree::set_filter_fuzzy,
                     "Whether the filter matches letters in order (\"mcpp\": main.cpp) instead of "
                     "substrings: the Fuzzy button's state. Any thread.")
        .def_prop_rw("selected", &BoundTree::get_selected, &BoundTree::set_selected,
                     "The current node's id (None: none). Setting it selects that node alone. Any thread.")
        .def_prop_ro("selection", &BoundTree::selection,
                     "Every selected node's id, in the order the rows show (Ctrl/Shift-click, Shift+arrows).")
        .def("observe_selection", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundTree&>(self).observe_selection(cb), cb);
        }, nb::arg("callback"), kObserveDoc)
        .def("observe_activate", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundTree&>(self).observe_activate(cb), cb);
        }, nb::arg("callback"),
           "cb(node_id) when a row is opened: double-clicked, or Enter on the current row. Any "
           "thread. The subscription lives as long as this handle (or its Model) does.")
        .def("expand", &BoundTree::expand, nb::arg("node_id"),
             "Any thread; posted to the logic thread. Opens the node and the nodes above it so its "
             "children show, pulled from the source as a click pulls them. A leaf only has its "
             "ancestors opened; an unknown id does nothing (no exception). It does not scroll.")
        .def("expand_all", &BoundTree::expand_all, nb::arg("node_ids"),
             "Any thread; posted to the logic thread. expand() for many nodes at once: the rows are read "
             "again one time, not once a node. A large tree's source should have parent(nid).")
        .def("reveal", &BoundTree::reveal, nb::arg("node_id"),
             "Any thread; posted to the logic thread. Shows the node: opens the nodes above it (not the "
             "node itself), clears the filter when it hides the node, selects it alone and scrolls "
             "its row into view. An unknown id does nothing.")
        .def("collapse", &BoundTree::collapse, nb::arg("node_id"),
             "Any thread; posted to the logic thread. Closes the node; an unknown id does nothing.")
        .def("is_expanded", &BoundTree::is_expanded, nb::arg("node_id"),
             "Any thread; dispatched read. Whether the node is open (False for a node never opened).")
        .def("rows", &BoundTree::rows,
             "Any thread; dispatched read. Returns the visible rows as a list of TreeRow "
             "namedtuples (label, depth, has_children, expanded, selected, checked, note).");
    nb::class_<TreeHandle>(m, "TreeHandle", nb::type_slots(tree_handle_type_slots), nb::dynamic_attr(), nb::is_weak_referenceable(),
                           "Standalone tree controller (owns its source) — for quick tests "
                           "and non-model usage. Same thread rules as BoundTree.")
        .def(nb::init<nb::object>(), nb::arg("source"))
        .def("refresh", [](TreeHandle& h){ auto* p=h.ctrl.get(); list_op_dispatch(h.ctrl, [p](){ p->refresh(); }); },
             "Any thread; posted to the logic thread. Re-pulls rows from the tree source.")
        .def("expand", [](TreeHandle& h, prism::ui::TreeNodeId id){ auto* p=h.ctrl.get(); list_op_dispatch(h.ctrl, [p, id](){ p->expand(id); }); },
             nb::arg("node_id"),
             "Any thread; posted to the logic thread. Opens the node and the nodes above it so its "
             "children show, pulled from the source as a click pulls them. A leaf only has its "
             "ancestors opened; an unknown id does nothing (no exception). It does not scroll.")
        .def("expand_all", [](TreeHandle& h, std::vector<prism::ui::TreeNodeId> ids){
            auto* p = h.ctrl.get();
            list_op_dispatch(h.ctrl, [p, ids = std::move(ids)](){ p->expand_all(ids); });
         }, nb::arg("node_ids"),
             "Any thread; posted to the logic thread. expand() for many nodes at once: the rows are read "
             "again one time, not once a node. A large tree's source should have parent(nid).")
        .def("reveal", [](TreeHandle& h, prism::ui::TreeNodeId id){ auto* p=h.ctrl.get(); list_op_dispatch(h.ctrl, [p, id](){ p->reveal(id); }); },
             nb::arg("node_id"),
             "Any thread; posted to the logic thread. Shows the node: opens the nodes above it (not the "
             "node itself), clears the filter when it hides the node, selects it alone and scrolls "
             "its row into view. An unknown id does nothing.")
        .def("collapse", [](TreeHandle& h, prism::ui::TreeNodeId id){ auto* p=h.ctrl.get(); list_op_dispatch(h.ctrl, [p, id](){ p->collapse(id); }); },
             nb::arg("node_id"),
             "Any thread; posted to the logic thread. Closes the node; an unknown id does nothing.")
        .def("is_expanded", [](TreeHandle& h, prism::ui::TreeNodeId id){
            auto* p = h.ctrl.get();
            return dispatch_sync_read<bool>([p, id](){ return p->is_expanded(id); });
         }, nb::arg("node_id"),
             "Any thread; dispatched read. Whether the node is open (False for a node never opened).")
        .def("rows", [](TreeHandle& h){
            auto* p = h.ctrl.get();
            auto snapshot = dispatch_sync_read<std::vector<prism::ui::TreeRow>>([p](){ return snapshot_tree_rows(p); });
            return tree_rows_to_pylist(snapshot);
         },
         "Any thread; dispatched read. Returns the visible rows as a list of TreeRow "
         "namedtuples (label, depth, has_children, expanded, selected, checked, note).");
}

void bind_diagram(nb::module_& m) {
    nb::class_<PyDiagram>(m, "Diagram", nb::is_weak_referenceable(), nb::type_slots(py_diagram_type_slots),
                          "A read-only board of cards and the links between them (a call graph, a class "
                          "diagram), shown with vb.diagram(d). Every method works from any thread: writes are "
                          "posted to the logic thread, reads wait for it. Card ids are ints; an unknown id "
                          "in link() or tidy() is ignored.")
        .def(nb::init<>())
        .def("add", &PyDiagram::add, nb::arg("title") = "", nb::arg("subtitle") = "", nb::arg("family") = "",
             nb::arg("at") = std::pair{0.f, 0.f}, nb::arg("tooltip") = "",
             nb::arg("lines") = std::vector<std::string>{}, nb::arg("group") = 0u, nb::arg("emphasis") = "normal",
             nb::arg("shape") = "card",
             "Adds a card and returns its id. family picks the header colour; at is where it starts "
             "(cards stack at (0, 0) until tidy() when it is not given); lines are labels under the "
             "subtitle; group is an add_group() id (0: none); emphasis is \"normal\", \"flagged\" or "
             "\"muted\"; shape is \"card\", \"decision\" (a question: its sides point outwards), \"store\" (a "
             "cylinder's rim) or \"terminal\" (round ends, where something starts or stops). An unknown "
             "emphasis or shape raises ValueError.")
        .def("connect", &PyDiagram::connect, nb::arg("from_"), nb::arg("to"), nb::arg("label") = "",
             nb::arg("style") = "solid", nb::arg("head") = "arrow", nb::arg("emphasis") = "normal", nb::arg("span") = 1,
             nb::arg("both_ways") = false, nb::arg("from_group") = 0u, nb::arg("to_group") = 0u,
             "A link from_ to to, returning its id (0 for an unknown card). Unlike link(), repeating "
             "a pair makes another link. style: \"solid\", \"dashed\", \"thick\", \"hidden\" (not drawn: only tidy() counts it); head: \"arrow\", "
             "\"triangle\", \"diamond\", \"open_diamond\", \"none\", \"open\" (a message nobody waits for), \"cross\" (one that is "
             "lost); emphasis: \"normal\", \"flagged\", \"muted\"; span: tidy() puts to at least that many ranks after from_; "
             "both_ways: a head at each end; from_group, to_group: the link leaves, or enters, the frame of that add_group(), "
             "which holds the card. An unknown string raises ValueError.")
        .def("links_between", &PyDiagram::links_between, nb::arg("from_"), nb::arg("to"),
             "The ids of the links from_ to to, made by connect() or link(), in the order made.")
        .def("set_card_emphasis", &PyDiagram::set_card_emphasis, nb::arg("card"), nb::arg("emphasis"),
             "\"normal\", \"flagged\" or \"muted\"; an unknown card is ignored.")
        .def("set_link_emphasis", &PyDiagram::set_link_emphasis, nb::arg("link"), nb::arg("emphasis"),
             "\"normal\", \"flagged\" or \"muted\"; an unknown link is ignored.")
        .def("add_group", &PyDiagram::add_group, nb::arg("title"), nb::arg("parent") = 0u, nb::arg("direction") = nb::none(),
             "A titled frame around the cards added with group=its id; parent nests it in another "
             "group (0: top level); direction, as set_direction()'s, is the way tidy() lays out what is "
             "inside (None: as around it). Returns its id.")
        .def("set_dependencies", &PyDiagram::set_dependencies, nb::arg("on"),
             "For a map of what uses what: tidy() cuts circles at their lightest links, so what everything uses goes "
             "last; a link others imply is faint, one that closes a circle is in the error colour.")
        .def("set_legend", &PyDiagram::set_legend, nb::arg("links") = PyDiagram::Texts{}, nb::arg("families") = PyDiagram::Texts{},
             "What the colours mean, in the board's lower left corner and in png() and svg(): links is "
             "[(emphasis, text), ...], families [(family, text), ...]. Only what the diagram shows is listed.")
        .def("set_direction", &PyDiagram::set_direction, nb::arg("direction"),
             "\"left_to_right\" (default) or \"top_to_bottom\": the way tidy() lays the cards out.")
        .def("set_sequence", [](PyDiagram& d, bool on) { d.post([on](prism::nodes::Diagram& g) { g.set_sequence(on); }); },
             nb::arg("on") = true,
             "A sequence diagram: the cards are its heads, in the order added, a lifeline under each; "
             "the links of connect(), a card's to itself too, are its messages, one row each in "
             "that order. note(), open_frame() and section() go between them.")
        .def("note", &PyDiagram::note, nb::arg("text"), nb::arg("from_"), nb::arg("to") = nb::none(), nb::arg("side") = "over",
             "In a sequence diagram, a note over the lifelines from_ to to (None: from_ alone), or at "
             "its \"left\" or \"right\". A line end starts a new line. An unknown side raises ValueError.")
        .def("open_frame", [](PyDiagram& d, std::string title) { d.post([title = std::move(title)](prism::nodes::Diagram& g) { g.open_frame(title); }); },
             nb::arg("title"), "In a sequence diagram, a frame round the steps until close_frame(): a loop, say. It may hold others.")
        .def("section", [](PyDiagram& d, std::string title) { d.post([title = std::move(title)](prism::nodes::Diagram& g) { g.add_section(title); }); },
             nb::arg("title"), "Cuts the innermost open frame in two: an alternative's \"else\".")
        .def("close_frame", [](PyDiagram& d) { d.post([](prism::nodes::Diagram& g) { g.close_frame(); }); }, "Ends the innermost open frame.")
        .def("selected_card", &PyDiagram::selected_card,
             "The id of the card last clicked, None when there is none (a click on the background or "
             "on a link clears it).")
        .def("select", &PyDiagram::select, nb::arg("card_id"),
             "Selects the card as if it had been clicked, without calling on_click; an unknown id does nothing.")
        .def("selected_link", &PyDiagram::selected_link,
             "The id of the link last clicked, None when there is none.")
        .def("link", [](PyDiagram& d, prism::nodes::CardId from, prism::nodes::CardId to, int weight) {
                 d.post([from, to, weight](prism::nodes::Diagram& g) { g.link(from, to, weight); });
             }, nb::arg("from_"), nb::arg("to"), nb::arg("weight") = 1,
             "from_ calls, uses or extends to: a wire from the right of from_ to the left of to, "
             "drawn thicker as weight grows. Repeating a pair sets its weight (one wire, not "
             "two); a weight under 1 is 1. A self-link is kept, not drawn.")
        .def("weight", &PyDiagram::weight, nb::arg("from_"), nb::arg("to"),
             "The weight of the link from_ to to, 0 when there is none (or it runs the other way).")
        .def("clear", [](PyDiagram& d) { d.post([](prism::nodes::Diagram& g) { g.clear(); }); },
             "Removes every card and link.")
        .def("cards", &PyDiagram::cards, "The ids of the cards, in the order they were added.")
        .def("position", &PyDiagram::position, nb::arg("card"),
             "(x, y) of the card now, hand moves and tidy included. IndexError for an unknown id.")
        .def("tidy", [](PyDiagram& d, std::map<prism::nodes::CardId, int> pinned) {
                 d.post([pinned = std::move(pinned)](prism::nodes::Diagram& g) { g.tidy(pinned); });
             }, nb::arg("pinned") = std::map<prism::nodes::CardId, int>{},
             "Glides the cards to a layered drawing. pinned maps a card id to a column: that card "
             "keeps the column relative to the others, so its callers land to its left.")
        .def("fit", [](PyDiagram& d) { d.post([](prism::nodes::Diagram& g) { g.request_fit(); }); },
             "Zooms and pans to show every card, at the next layout.")
        .def("png", &PyDiagram::png, nb::arg("max_side") = 1600,
             "The whole diagram as a PNG file's bytes, drawn without a window: as small as it fits, "
             "each side at most max_side pixels. It uses the diagram's own zoom and pan, so draw one "
             "that no window shows. Latin letters only.")
        .def("svg", &PyDiagram::svg, nb::kw_only(), nb::arg("light") = false,
             "The whole diagram as an SVG file's text, the cards where they are now, in the dark or the "
             "light look. One that a window shows does not move.")
        .def("on_click", &PyDiagram::on_click, nb::arg("callback"),
             "callback(card_id) when a card is clicked. Called on the logic thread with the GIL; an "
             "exception goes to prism.on_error. Replaces the earlier callback; it lives as long as "
             "the board showing the diagram does, even when no Python reference to d is left. It "
             "may rebuild the diagram or set another callback.")
        .def("on_activate", &PyDiagram::on_activate, nb::arg("callback"),
             "callback(card_id) when a card is double-clicked or Enter is pressed on the selected card.")
        .def("on_link_click", &PyDiagram::on_link_click, nb::arg("callback"),
             "callback(link_id) when a link is clicked; it becomes selected_link(). Same threading and "
             "lifetime as on_click.");
}

void bind_family_color(nb::module_& m) {
    m.def("set_family_color", [](std::string name, const std::string& dark, std::optional<std::string> light) {
              const auto parse = [](const std::string& hex) {
                  const auto c = prism::ui::color_detail::parse_hex(hex);
                  if (!c) throw nb::value_error("set_family_color: expected \"#RRGGBB\"");
                  return *c;
              };
              const auto on_dark = parse(dark);
              prism::ui::set_family_color(std::move(name), on_dark, light ? parse(*light) : on_dark);
          }, nb::arg("name"), nb::arg("dark"), nb::arg("light") = nb::none(),
          "Colours the cards and node headers of a family, by name: dark and light are \"#RRGGBB\" for "
          "the dark and the light look (light defaults to dark). Applies to every board, now and later; "
          "a family never set keeps the default grey. Any thread.");
}
