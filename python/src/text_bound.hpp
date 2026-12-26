#pragma once
// prism.document(): a text::Document as a model field (doc/design/text-stack.md). Reads and edits
// are dispatched to the logic thread like a list's; vb.text_editor / code_editor / text_view show it.

#include "common.hpp"
#include "runtime.hpp"
#include "bound_handles.hpp"

#include <map>
#include <prism/core/enum_names.hpp>
#include <prism/text/ansi.hpp>
#include <prism/text/document.hpp>
#include <prism/text/find.hpp>
#include <prism/text/highlight.hpp>
#include <prism/render/image_decoder.hpp>
#include <prism/text/to_markdown.hpp>
#ifdef PRISM_PYTHON_MARKDOWN
#include <prism/text/markdown.hpp>
#endif

#include <algorithm>
#include <array>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

// The document a model owns. Without a view(), it shows as a text editor.
struct SlotDocument : SlotBase {
    prism::text::Document doc;
    nb::object completer = nb::none();
    nb::object hover = nb::none();
    nb::object gutter_hover = nb::none();
    nb::object completion_about = nb::none();
    nb::object gutter_click = nb::none();
    nb::object margin_click = nb::none();
    nb::object link_click = nb::none();
    nb::object phantom_click = nb::none();
    nb::object key_handler = nb::none();
    nb::object paste_image = nb::none();
    explicit SlotDocument(prism::text::Document d) : doc(std::move(d)) {}
    void build(ViewBuilder& vb) override { vb.text_editor(doc); }
    void traverse(visitproc visit, void* arg) override {
        if (PyObject* o = completer.ptr()) visit(o, arg);
        if (PyObject* o = hover.ptr()) visit(o, arg);
        if (PyObject* o = gutter_hover.ptr()) visit(o, arg);
        if (PyObject* o = completion_about.ptr()) visit(o, arg);
        if (PyObject* o = gutter_click.ptr()) visit(o, arg);
        if (PyObject* o = margin_click.ptr()) visit(o, arg);
        if (PyObject* o = link_click.ptr()) visit(o, arg);
        if (PyObject* o = phantom_click.ptr()) visit(o, arg);
        if (PyObject* o = key_handler.ptr()) visit(o, arg);
        if (PyObject* o = paste_image.ptr()) visit(o, arg);
    }
    void clear() override {
        completer = nb::none();
        hover = nb::none();
        gutter_hover = nb::none();
        completion_about = nb::none();
        gutter_click = nb::none();
        margin_click = nb::none();
        link_click = nb::none();
        phantom_click = nb::none();
        key_handler = nb::none();
        paste_image = nb::none();
    }
    ~SlotDocument() override {
        release_py_object_guarded(completer);
        release_py_object_guarded(hover);
        release_py_object_guarded(gutter_hover);
        release_py_object_guarded(completion_about);
        release_py_object_guarded(gutter_click);
        release_py_object_guarded(margin_click);
        release_py_object_guarded(link_click);
        release_py_object_guarded(phantom_click);
        release_py_object_guarded(key_handler);
        release_py_object_guarded(paste_image);
    }
};

inline prism::text::MarkKind mark_kind_from(const std::string& name) {
    using Kind = prism::text::MarkKind;
    if (name == "error") return Kind::error;
    if (name == "warning") return Kind::warning;
    if (name == "info") return Kind::info;
    throw nb::value_error(("unknown mark kind \"" + name + "\" (expected error, warning or info)").c_str());
}

using PyMark = std::tuple<std::size_t, std::size_t, std::size_t, std::string, std::string>;

using PyLineChange = std::tuple<std::size_t, std::size_t, std::string>;
constexpr std::array<std::string_view, 3> line_change_kinds{"added", "modified", "deleted"};

using PyFold = std::tuple<std::size_t, std::size_t, std::string>;   // first, count, label
using PySection = std::tuple<std::size_t, std::size_t, bool>;   // head, count, closed
using PyWord = std::tuple<std::size_t, std::size_t, std::size_t>;   // block or row, begin, end
using PyPhantomLine = std::tuple<std::size_t, std::string, std::vector<std::string>, std::int64_t>;
constexpr std::array<std::string_view, 2> phantom_kinds{"removed", "header"};

inline std::vector<prism::text::PhantomLine> phantom_lines_from(const std::vector<PyPhantomLine>& given,
                                                                const std::map<std::int64_t, std::vector<PyWord>>& words) {
    std::vector<prism::text::PhantomLine> out;
    for (const auto& [block, name, rows, tag] : given) {
        const auto at = std::ranges::find(phantom_kinds, name);
        if (at == phantom_kinds.end())
            throw nb::value_error(("unknown phantom kind \"" + name + "\" (expected removed or header)").c_str());
        std::vector<std::vector<prism::text::Word>> changed(words.contains(tag) ? rows.size() : 0);
        if (!changed.empty())
            for (const auto& [row, begin, end] : words.at(tag))
                if (row < rows.size() && begin < end && end <= rows[row].size()) changed[row].push_back({begin, end});
        out.push_back({block, static_cast<prism::text::PhantomKind>(at - phantom_kinds.begin()), rows, tag, std::move(changed)});
    }
    return out;
}

inline std::vector<prism::text::LineChange> line_changes_from(const std::vector<PyLineChange>& given) {
    std::vector<prism::text::LineChange> out;
    for (const auto& [first, count, name] : given) {
        const auto at = std::ranges::find(line_change_kinds, name);
        if (at == line_change_kinds.end())
            throw nb::value_error(("unknown line change \"" + name + "\" (expected added, modified or deleted)").c_str());
        out.push_back({first, count, static_cast<prism::text::LineChangeKind>(at - line_change_kinds.begin())});
    }
    return out;
}

using PyMarginText = std::tuple<std::size_t, std::size_t, std::string, std::string>;   // first, count, text, tooltip

using PySemanticSpan = std::tuple<std::size_t, std::size_t, std::size_t, std::string>;   // block, begin, end, style
using PyInlayHint = std::tuple<std::size_t, std::size_t, std::string>;   // block, byte, text

inline prism::text::MarginText margin_text_from(const nb::tuple& t) {
    if (t.size() != 3 && t.size() != 4) throw nb::type_error("a margin text is (first, count, text) or (first, count, text, tooltip)");
    return {nb::cast<std::size_t>(t[0]), nb::cast<std::size_t>(t[1]), nb::cast<std::string>(t[2]),
            t.size() == 4 ? nb::cast<std::string>(t[3]) : std::string{}};
}

inline std::vector<prism::text::Mark> marks_from(const std::vector<PyMark>& marks) {
    std::vector<prism::text::Mark> out;
    out.reserve(marks.size());
    for (const auto& [block, begin, end, kind, message] : marks)
        out.push_back({{.begin = {block, begin}, .end = {block, end}}, mark_kind_from(kind), message});
    return out;
}

inline prism::text::Completion completion_from(nb::handle item) {
    prism::text::Completion c;
    if (nb::isinstance<nb::str>(item)) {
        c.label = nb::cast<std::string>(item);
        return c;
    }
    nb::sequence parts = nb::borrow<nb::sequence>(item);
    const auto n = nb::len(parts);
    if (n > 0) c.label = nb::cast<std::string>(parts[0]);
    if (n > 1) c.insert = nb::cast<std::string>(parts[1]);
    if (n > 2) c.detail = nb::cast<std::string>(parts[2]);
    if (n > 3) c.snippet = nb::cast<bool>(parts[3]);
    if (n > 4 && !parts[4].is_none()) {
        const auto [before, after] = nb::cast<std::pair<std::size_t, std::size_t>>(parts[4]);
        c.around = {before, after};
    }
    if (n > 5) c.does_more = nb::cast<bool>(parts[5]);
    return c;
}

inline std::vector<prism::text::Completion> completions_from(nb::handle result) {
    std::vector<prism::text::Completion> out;
    for (nb::handle item : nb::borrow<nb::object>(result)) out.push_back(completion_from(item));
    return out;
}

inline prism::text::Completer python_completer(SlotDocument* slot) {
    return [slot](const prism::text::Document&, prism::text::Position at) {
        if (!Py_IsInitialized()) return std::vector<prism::text::Completion>{};
        nb::gil_scoped_acquire gil;
        if (slot->completer.is_none()) return std::vector<prism::text::Completion>{};
        try {
            return completions_from(slot->completer(at.block, at.byte));
        } catch (...) {
            report_python_callback_error();
            return std::vector<prism::text::Completion>{};
        }
    };
}

inline prism::text::HoverSource python_hover(SlotDocument* slot) {
    return [slot](const prism::text::Document&, prism::text::Position at) {
        if (!Py_IsInitialized()) return std::string{};
        nb::gil_scoped_acquire gil;
        if (slot->hover.is_none()) return std::string{};
        try {
            nb::object answer = slot->hover(at.block, at.byte);
            return answer.is_none() ? std::string{} : nb::cast<std::string>(answer);
        } catch (...) {
            report_python_callback_error();
            return std::string{};
        }
    };
}

// What the callbacks are told of a completion.
inline auto told_completion(const prism::text::Completion& c) { return std::make_tuple(c.label, c.insert, c.detail, c.snippet); }

inline prism::text::CompletionAbout python_completion_about(SlotDocument* slot) {
    return [slot](const prism::text::Completion& picked) {
        if (!Py_IsInitialized()) return std::string{};
        nb::gil_scoped_acquire gil;
        if (slot->completion_about.is_none()) return std::string{};
        try {
            nb::object answer = slot->completion_about(told_completion(picked));
            return answer.is_none() ? std::string{} : nb::cast<std::string>(answer);
        } catch (...) {
            report_python_callback_error();
            return std::string{};
        }
    };
}

inline prism::text::GutterHoverSource python_gutter_hover(SlotDocument* slot) {
    return [slot](const prism::text::Document&, std::size_t block) {
        if (!Py_IsInitialized()) return std::string{};
        nb::gil_scoped_acquire gil;
        if (slot->gutter_hover.is_none()) return std::string{};
        try {
            nb::object answer = slot->gutter_hover(block);
            return answer.is_none() ? std::string{} : nb::cast<std::string>(answer);
        } catch (...) {
            report_python_callback_error();
            return std::string{};
        }
    };
}

// A press on a line's number or its margin text: `fn` is the member that holds which.
inline prism::text::GutterClick python_line_click(SlotDocument* slot, nb::object SlotDocument::* fn) {
    return [slot, fn](const prism::text::Document&, std::size_t block) {
        if (!Py_IsInitialized()) return;
        nb::gil_scoped_acquire gil;
        if ((slot->*fn).is_none()) return;
        try {
            (slot->*fn)(block);
        } catch (...) {
            report_python_callback_error();
        }
    };
}

inline prism::text::PhantomClick python_phantom_click(SlotDocument* slot) {
    return [slot](std::int64_t tag, std::size_t, const std::string& text) {
        if (!Py_IsInitialized()) return;
        nb::gil_scoped_acquire gil;
        if (slot->phantom_click.is_none()) return;
        try {
            slot->phantom_click(tag, text);
        } catch (...) {
            report_python_callback_error();
        }
    };
}

inline prism::text::LinkClick python_link_click(SlotDocument* slot) {
    return [slot](const prism::text::Document&, const std::string& target) {
        if (!Py_IsInitialized()) return;
        nb::gil_scoped_acquire gil;
        if (slot->link_click.is_none()) return;
        try {
            slot->link_click(target);
        } catch (...) {
            report_python_callback_error();
        }
    };
}

// What a key handler is told: ("key", "Ctrl+D"), ("text", "é") or ("paste", "...").
inline std::pair<const char*, std::string> told_of(const InputEvent& ev) {
    if (const auto* k = std::get_if<prism::input::KeyPress>(&ev)) return {"key", prism::ui::pressed_text(*k)};
    if (const auto* p = std::get_if<prism::input::Paste>(&ev)) return {"paste", p->text};
    return {"text", std::get<prism::input::TextInput>(ev).text};
}

inline prism::text::KeyHandler python_key_handler(SlotDocument* slot) {
    return [slot](const InputEvent& ev) {
        if (!Py_IsInitialized()) return false;
        nb::gil_scoped_acquire gil;
        if (slot->key_handler.is_none()) return false;
        try {
            const auto [kind, value] = told_of(ev);
            return nb::cast<bool>(slot->key_handler(kind, value));
        } catch (...) {
            report_python_callback_error();
            return false;
        }
    };
}

inline prism::text::PasteImageHandler python_paste_image(SlotDocument* slot) {
    return [slot](const prism::input::PasteImage& image) {
        if (!Py_IsInitialized()) return;
        nb::gil_scoped_acquire gil;
        if (slot->paste_image.is_none()) return;
        try {
            slot->paste_image(image.mime, nb::bytes(reinterpret_cast<const char*>(image.data.data()), image.data.size()));
        } catch (...) {
            report_python_callback_error();
        }
    };
}

inline prism::text::Style style_from(const std::string& name) {
    for (std::size_t i = 0; i < prism::core::enum_count<prism::text::Style>(); ++i)
        if (name == prism::core::enum_label<prism::text::Style>(i)) return static_cast<prism::text::Style>(i);
    throw nb::value_error(("unknown style \"" + name + "\"").c_str());
}

inline std::string style_name(prism::text::Style style) {
    return prism::core::enum_label<prism::text::Style>(prism::core::enum_index(style));
}

// One element of a span, or a ValueError saying which span of which line and what was expected.
template <class T>
T span_field(nb::handle h, const std::string& where, const char* expected) {
    try {
        return nb::cast<T>(h);
    } catch (const nb::cast_error&) {
        throw nb::value_error((where + ": " + expected).c_str());
    }
}

// A span as (start, end, style) or, for a link, (start, end, "link", target). `where` names it in errors.
inline prism::text::Span span_from(nb::handle given, std::size_t text_size, const std::string& where) {
    const std::string shape = where + ": a span is (start, end, style) or (start, end, \"link\", target)";
    if (!nb::isinstance<nb::tuple>(given)) throw nb::value_error(shape.c_str());
    const auto t = nb::borrow<nb::tuple>(given);
    if (t.size() < 3 || t.size() > 4) throw nb::value_error(shape.c_str());
    prism::text::Span s{span_field<std::size_t>(t[0], where, "start must be a non-negative int"),
                        span_field<std::size_t>(t[1], where, "end must be a non-negative int"),
                        style_from(span_field<std::string>(t[2], where, "style must be a str"))};
    if (s.begin > s.end || s.end > text_size)
        throw nb::value_error((where + ": span offsets must satisfy start <= end <= len(text in bytes)").c_str());
    const bool is_link = s.style == prism::text::Style::link;
    if (is_link && t.size() < 4) throw nb::value_error((where + ": a link span needs a target: (start, end, \"link\", target)").c_str());
    if (!is_link && t.size() > 3) throw nb::value_error((where + ": only a link span has a fourth element, its target").c_str());
    if (is_link) s.target = span_field<std::string>(t[3], where, "a link target must be a str");
    return s;
}

inline prism::text::AnsiLine ansi_line_from(const nb::object& given, std::size_t index) {
    const std::string line_name = "line " + std::to_string(index);
    if (nb::isinstance<nb::str>(given)) return {nb::cast<std::string>(given), {}};
    if (!nb::isinstance<nb::tuple>(given)) throw nb::value_error((line_name + ": a line is a str or (text, spans)").c_str());
    const auto pair = nb::borrow<nb::tuple>(given);
    if (pair.size() != 2) throw nb::value_error((line_name + ": a line is a str or (text, spans)").c_str());
    prism::text::AnsiLine line{span_field<std::string>(pair[0], line_name, "the text must be a str"), {}};
    if (!nb::isinstance<nb::list>(pair[1])) throw nb::value_error((line_name + ": spans must be a list").c_str());
    std::size_t k = 0;
    for (nb::handle h : nb::borrow<nb::list>(pair[1]))
        line.spans.push_back(span_from(h, line.text.size(), line_name + ", span " + std::to_string(k++)));
    return line;
}

inline nb::list spans_to_python(const std::vector<prism::text::Span>& spans) {
    nb::list out;
    for (const auto& s : spans) {
        auto name = style_name(s.style);
        out.append(s.style == prism::text::Style::link ? nb::make_tuple(s.begin, s.end, name, s.target)
                                                       : nb::make_tuple(s.begin, s.end, name));
    }
    return out;
}

inline nb::tuple ansi_line_to_python(const prism::text::AnsiLine& line) {
    return nb::make_tuple(line.text, spans_to_python(line.spans));
}

inline constexpr std::array<std::pair<std::string_view, prism::text::GutterMarkKind>, 5> gutter_mark_names{{
    {"breakpoint", prism::text::GutterMarkKind::breakpoint},
    {"breakpoint-disabled", prism::text::GutterMarkKind::breakpoint_disabled},
    {"breakpoint-conditional", prism::text::GutterMarkKind::breakpoint_conditional},
    {"logpoint", prism::text::GutterMarkKind::logpoint},
    {"bookmark", prism::text::GutterMarkKind::bookmark},
}};

inline std::string_view gutter_mark_name(prism::text::GutterMarkKind kind) {
    return std::ranges::find(gutter_mark_names, kind, &decltype(gutter_mark_names)::value_type::second)->first;
}

inline prism::text::GutterMark gutter_mark_from(const nb::tuple& given) {
    if (given.size() != 2 && given.size() != 3)
        throw nb::value_error("a gutter mark is (block, kind) or (block, kind, tag)");
    const auto name = nb::cast<std::string>(given[1]);
    const auto known = std::ranges::find(gutter_mark_names, name, &decltype(gutter_mark_names)::value_type::first);
    if (known == gutter_mark_names.end())
        throw nb::value_error(("unknown gutter mark \"" + name + "\" (expected breakpoint, breakpoint-disabled, "
                               "breakpoint-conditional, logpoint or bookmark)").c_str());
    const auto tag = given.size() == 3 && !given[2].is_none() ? std::optional{nb::cast<std::int64_t>(given[2])} : std::nullopt;
    return {nb::cast<std::size_t>(given[0]), known->second, tag};
}

inline std::vector<prism::text::GutterMark> gutter_marks_from(const std::vector<nb::tuple>& given) {
    std::vector<prism::text::GutterMark> out;
    for (const auto& mark : given) out.push_back(gutter_mark_from(mark));
    return out;
}

inline prism::text::Document document_from(const std::string& text, bool markdown) {
#ifdef PRISM_PYTHON_MARKDOWN
    if (markdown) return prism::text::markdown(text);
#else
    if (markdown) throw nb::value_error("document(markdown=True): this build has no prism-markdown");
#endif
    return prism::text::Document{text};
}

using BlockByte = std::pair<std::size_t, std::size_t>;

inline std::vector<prism::text::Range> sorted_ranges(const std::vector<std::pair<BlockByte, BlockByte>>& given) {
    std::vector<prism::text::Range> ranges;
    for (const auto& [a, z] : given) ranges.push_back({{a.first, a.second}, {z.first, z.second}});
    std::ranges::sort(ranges, {}, [](const prism::text::Range& r) { return std::pair{r.begin.block, r.begin.byte}; });
    return ranges;
}

// Why Document::replace_each cannot take these sorted ranges, or nullptr.
// replace_each and replace_all put their text inside one line: a line break there would end up
// inside a block. doc.replace takes one.
inline void refuse_line_break(std::string_view with, const char* who) {
    if (with.find('\n') != std::string_view::npos)
        throw nb::value_error((std::string(who) + ": the text holds a line break; use doc.replace").c_str());
}

inline const char* shape_refusal(const std::vector<prism::text::Range>& ranges) {
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        const auto& r = ranges[i];
        if (r.begin.block != r.end.block || r.end.byte < r.begin.byte)
            return "replace_each: each range must stay within one line";
        if (i > 0 && ranges[i - 1].end.block == r.begin.block && ranges[i - 1].end.byte > r.begin.byte)
            return "replace_each: two ranges overlap";
    }
    return nullptr;
}

// The find bar's toggles when a view starts with fuzzy on (the Fuzzy button, Alt+Z).
inline prism::text::FindOptions fuzzy_find_options() { return {.case_sensitive = false, .fuzzy = true}; }

// A text's height where nothing gives it one: `rows` lines, or, when it grows, as much as its text takes.
inline void set_height(prism::app::ViewBuilder::TextHandle&& handle, int rows, bool grows) {
    if (grows && rows > 0) throw nb::value_error("rows and grows: a text has one height");
    if (grows) std::move(handle).grows();
    else if (rows > 0) std::move(handle).rows(rows);
}

struct BoundDocument {
    std::shared_ptr<SlotBase> owner;
    prism::text::Document* doc = nullptr;

    prism::text::Document& bound() const {
        if (!doc) throw nb::value_error("document handle is not bound to a Model");
        return *doc;
    }
    std::string text() const {
        auto* d = &bound();
        return dispatch_sync_read<std::string>([d] { return d->text(); });
    }
    // A load, not an edit: no undo back to the text before.
    void set_text(std::string text, bool markdown) {
        auto* d = &bound();
        auto replacement = std::make_shared<prism::text::Document>(document_from(text, markdown));
        list_op_dispatch(owner, [d, replacement] { d->reset(std::move(*replacement)); });
    }
    std::vector<std::string> images() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<std::string>>([d] { return d->images(); });
    }
    // Decoded on the calling thread: a bad file raises here, and the window does not wait for it.
    void set_image(std::string address, std::optional<nb::bytes> data, float scale, std::optional<float> depth) {
        auto* d = &bound();
        if (!(scale > 0.f)) throw nb::value_error("set_image(): scale must be positive");
        prism::text::Picture picture{.image = nullptr, .scale = scale, .depth = depth};
        if (data) {
            picture.image = image_of_bytes(*data, "set_image()");
            picture.moving = frames_of_bytes(*data);
            picture.first_of_many = !picture.moving && prism::render::is_animated({static_cast<const std::byte*>(data->data()), data->size()});
        }
        list_op_dispatch(owner, [d, address = std::move(address), picture = std::move(picture)] { d->set_picture(address, picture); });
    }
    std::string to_markdown() const {
        auto* d = &bound();
        return dispatch_sync_read<std::string>([d] { return prism::text::to_markdown(*d); });
    }
    std::string language() const {
        auto* d = &bound();
        return dispatch_sync_read<std::string>([d] { return d->language(); });
    }
    // Any thread: posted to the logic thread, where every view of the document recolors.
    void set_language(std::string name) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, name = std::move(name)] { d->set_language(name); });
    }
    // One block's spans, as (start, end, style) with byte offsets in the block's text.
    std::vector<std::tuple<std::size_t, std::size_t, std::string>> highlighted(std::size_t block) const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<std::tuple<std::size_t, std::size_t, std::string>>>([d, block] {
            std::vector<std::tuple<std::size_t, std::size_t, std::string>> out;
            for (const auto& s : prism::text::highlighted_spans(*d, block))
                out.emplace_back(s.begin, s.end,
                                 prism::core::enum_label<prism::text::Style>(prism::core::enum_index(s.style)));
            return out;
        });
    }
    // The spans stored on one block (append, Markdown, rich editing), shaped as append takes them.
    nb::list spans(std::size_t block) const {
        auto* d = &bound();
        auto line = dispatch_sync_read<std::optional<prism::text::AnsiLine>>([d, block]() -> std::optional<prism::text::AnsiLine> {
            if (block >= d->size()) return std::nullopt;
            return prism::text::AnsiLine{(*d)[block].text, (*d)[block].spans};
        });
        if (!line) throw nb::index_error("spans(): block out of range");
        return spans_to_python(line->spans);
    }
    // Byte offsets (start, end) of every match, as Python sees the text.
    std::vector<std::pair<std::size_t, std::size_t>> find_all(std::string needle, bool case_sensitive, bool whole_word,
                                                              bool fuzzy) const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<std::pair<std::size_t, std::size_t>>>([d, needle, case_sensitive, whole_word, fuzzy] {
            std::vector<std::pair<std::size_t, std::size_t>> out;
            for (const auto& r : prism::text::find_all(*d, needle, {case_sensitive, whole_word, fuzzy}))
                out.emplace_back(d->offset_of(r.begin), d->offset_of(r.end));
            return out;
        });
    }
    std::size_t replace_all(std::string needle, std::string with, bool case_sensitive, bool whole_word) {
        refuse_line_break(with, "replace_all");
        auto* d = &bound();
        return dispatch_sync_read<std::size_t>([d, needle, with, case_sensitive, whole_word] {
            return prism::text::replace_all(*d, needle, with, {case_sensitive, whole_word});
        });
    }
    // Ranges (block, byte) to (block, byte), in any order, each within one line, none overlapping,
    // all replaced by `with` as one undo step: a rename. A refused list changes nothing.
    std::size_t replace_each(const std::vector<std::pair<BlockByte, BlockByte>>& given, std::string with) {
        refuse_line_break(with, "replace_each");
        auto ranges = sorted_ranges(given);
        if (const char* why = shape_refusal(ranges)) throw nb::value_error(why);
        auto* d = &bound();
        const bool inside = dispatch_sync_read<bool>([d, ranges, with] {
            const bool fits = std::ranges::all_of(ranges, [d](const prism::text::Range& r) {
                return r.begin.block < d->size() && r.end.byte <= (*d)[r.begin.block].text.size();
            });
            if (fits) d->replace_each(ranges, with);
            return fits;
        });
        if (!inside) throw nb::value_error("replace_each: a range is outside the document");
        return ranges.size();
    }
    // What Ctrl+Z and Ctrl+Shift+Z do in the editor; False when there is nothing to take back.
    bool undo() {
        auto* d = &bound();
        return dispatch_sync_read<bool>([d] { return d->undo(); });
    }
    bool redo() {
        auto* d = &bound();
        return dispatch_sync_read<bool>([d] { return d->redo(); });
    }
    void break_undo_group() {
        auto* d = &bound();
        list_op_dispatch(owner, [d] { d->break_undo_group(); });
    }
    void replace(BlockByte from, BlockByte to, std::string with) {
        const prism::text::Range r{{from.first, from.second}, {to.first, to.second}};
        if (to < from) throw nb::value_error("replace: the range ends before it begins");
        auto* d = &bound();
        const bool inside = dispatch_sync_read<bool>([d, r, with] {
            const bool fits = r.end.block < d->size() && r.end.byte <= (*d)[r.end.block].text.size()
                           && r.begin.byte <= (*d)[r.begin.block].text.size();
            if (fits) d->replace(r, with);
            return fits;
        });
        if (!inside) throw nb::value_error("replace: the range is outside the document");
    }
    Connection observe(nb::callable cb) {
        auto conn = bound().on_change().connect([w = WeakCallback(cb)](const prism::text::Change&) { w(); });
        if (owner) conn.keep_alive(owner);
        return conn;
    }
    using BlockBytePair = std::pair<std::pair<std::size_t, std::size_t>, std::pair<std::size_t, std::size_t>>;
    BlockBytePair selection() const {
        auto* d = &bound();
        return dispatch_sync_read<BlockBytePair>([d] {
            const auto r = d->selection().value_or(prism::text::Range{});
            return BlockBytePair{{r.begin.block, r.begin.byte}, {r.end.block, r.end.byte}};
        });
    }
    std::vector<BlockBytePair> selections() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<BlockBytePair>>([d] {
            std::vector<BlockBytePair> all;
            for (const auto& r : d->selections()) all.push_back({{r.begin.block, r.begin.byte}, {r.end.block, r.end.byte}});
            return all;
        });
    }
    std::pair<std::size_t, std::size_t> caret() const {
        auto* d = &bound();
        return dispatch_sync_read<std::pair<std::size_t, std::size_t>>([d] {
            const auto at = d->caret().value_or(prism::text::Position{});
            return std::pair{at.block, at.byte};
        });
    }
    // Any thread: posted, where every editor showing the document moves and reveals its caret.
    void set_caret(std::size_t block, std::size_t byte, bool extend) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, block, byte, extend] { d->set_caret({block, byte}, extend); });
    }
    // Any thread: posted.
    void jump_to(std::size_t block, std::size_t byte, std::optional<BlockByte> end) {
        auto* d = &bound();
        const prism::text::Position from{block, byte}, to = end ? prism::text::Position{end->first, end->second} : from;
        if (to < from) throw nb::value_error("jump_to: the target ends before it begins");
        list_op_dispatch(owner, [d, from, to] { d->jump_to({from, to}); });
    }
    std::optional<bool> wrap() const {
        auto* d = &bound();
        return dispatch_sync_read<std::optional<bool>>([d] { return d->wrap(); });
    }
    void set_wrap(bool on) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, on] { d->set_wrap(on); });
    }
    bool indent_guides() const {
        auto* d = &bound();
        return dispatch_sync_read<bool>([d] { return d->indent_guides(); });
    }
    bool spaces_shown() const {
        auto* d = &bound();
        return dispatch_sync_read<bool>([d] { return d->spaces_shown(); });
    }
    void set_indent_guides(bool on) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, on] { d->set_indent_guides(on); });
    }
    void set_spaces_shown(bool on) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, on] { d->set_spaces_shown(on); });
    }
    void suggest(std::size_t block, std::size_t byte, std::string text) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, block, byte, text = std::move(text)] { d->suggest({block, byte}, text); });
    }
    std::optional<std::tuple<std::size_t, std::size_t, std::string>> suggestion() const {
        auto* d = &bound();
        using Told = std::optional<std::tuple<std::size_t, std::size_t, std::string>>;
        return dispatch_sync_read<Told>([d] {
            const auto& s = d->suggestion();
            return s ? Told{std::tuple{s->at.block, s->at.byte, s->text}} : Told{};
        });
    }
    void go_to_bracket(bool select) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, select] { d->go_to_bracket(select); });
    }
    void set_indent(int width, bool tabs) {
        if (width < 1 || width > 16) throw nb::value_error("Document.set_indent: width is from 1 to 16");
        auto* d = &bound();
        list_op_dispatch(owner, [d, width, tabs] { d->set_indent({.width = width, .tabs = tabs}); });
    }
    void focus() {
        auto* d = &bound();
        list_op_dispatch(owner, [d] { d->focus(); });
    }
    void set_close_pairs(bool on) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, on] { d->set_close_pairs(on); });
    }
    void edit_lines(const std::string& what) {
        using enum prism::text::LineEdit;
        static const std::map<std::string, prism::text::LineEdit> names{
            {"indent", indent}, {"unindent", unindent}, {"comment", comment}, {"move_up", move_up},
            {"move_down", move_down}, {"duplicate", duplicate}, {"remove", remove}};
        const auto found = names.find(what);
        if (found == names.end())
            throw nb::value_error("Document.edit_lines: \"indent\", \"unindent\", \"comment\", \"move_up\", \"move_down\", \"duplicate\" or \"remove\"");
        auto* d = &bound();
        list_op_dispatch(owner, [d, edit = found->second] { d->edit_lines(edit); });
    }
    void add_carets(const std::string& where) {
        using enum prism::text::AddCaret;
        static const std::map<std::string, prism::text::AddCaret> names{
            {"above", above}, {"below", below}, {"next_match", next_match}, {"all_matches", all_matches}};
        const auto found = names.find(where);
        if (found == names.end())
            throw nb::value_error("Document.add_carets: \"above\", \"below\", \"next_match\" or \"all_matches\"");
        auto* d = &bound();
        list_op_dispatch(owner, [d, what = found->second] { d->add_carets(what); });
    }
    void insert_snippet(const std::string& source) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, source] { d->insert_snippet(source); });
    }
    void set_selections(const std::vector<BlockBytePair>& ranges) {
        if (ranges.empty()) throw nb::value_error("Document.set_selections: at least one selection");
        std::vector<prism::text::Range> all;
        for (const auto& [anchor, caret] : ranges) all.push_back({{anchor.first, anchor.second}, {caret.first, caret.second}});
        auto* d = &bound();
        list_op_dispatch(owner, [d, all = std::move(all)] { d->set_selections(all); });
    }
    void set_key_handler(std::optional<nb::callable> fn) {
        auto* d = &bound();
        auto* slot = dynamic_cast<SlotDocument*>(owner.get());
        if (!slot) throw nb::value_error("set_key_handler(): document handle is not bound to a Model");
        slot->key_handler = fn ? nb::object(*fn) : nb::none();
        list_op_dispatch(owner, [d, slot, on = fn.has_value()] {
            d->set_key_handler(on ? python_key_handler(slot) : prism::text::KeyHandler{});
        });
    }
    void set_paste_image(std::optional<nb::callable> fn) {
        auto* d = &bound();
        auto* slot = dynamic_cast<SlotDocument*>(owner.get());
        if (!slot) throw nb::value_error("set_paste_image(): document handle is not bound to a Model");
        slot->paste_image = fn ? nb::object(*fn) : nb::none();
        list_op_dispatch(owner, [d, slot, on = fn.has_value()] {
            d->set_paste_image(on ? python_paste_image(slot) : prism::text::PasteImageHandler{});
        });
    }
    void set_caret_shape(const std::string& shape) {
        using enum prism::text::CaretShape;
        static const std::map<std::string, prism::text::CaretShape> names{{"bar", bar}, {"block", block}, {"underline", underline}};
        const auto found = names.find(shape);
        if (found == names.end()) throw nb::value_error("Document.set_caret_shape: \"bar\", \"block\" or \"underline\"");
        auto* d = &bound();
        list_op_dispatch(owner, [d, to = found->second] { d->set_caret_shape(to); });
    }
    std::pair<std::size_t, std::size_t> visible_lines() const {
        auto* d = &bound();
        return dispatch_sync_read<std::pair<std::size_t, std::size_t>>([d] { return d->visible_lines(); });
    }
    void scroll_to_line(std::size_t block, const std::string& place) {
        using enum prism::text::LinePlace;
        static const std::map<std::string, prism::text::LinePlace> names{{"top", top}, {"middle", middle}, {"bottom", bottom}};
        const auto found = names.find(place);
        if (found == names.end()) throw nb::value_error("Document.scroll_to_line: \"top\", \"middle\" or \"bottom\"");
        auto* d = &bound();
        list_op_dispatch(owner, [d, block, to = found->second] { d->scroll_to(block, to); });
    }
    void complete(bool asked) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, asked] { d->complete(asked); });
    }
    void open_find(std::optional<std::string> query, bool replace) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, query = std::move(query), replace] { d->open_find(query, replace); });
    }
    void find_step(int direction) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, direction] { d->step_find(direction); });
    }
    void close_find() {
        auto* d = &bound();
        list_op_dispatch(owner, [d] { d->close_find(); });
    }
    Connection observe_caret(nb::callable cb) {
        auto conn = bound().on_caret().connect(
            [w = WeakCallback(cb)](const prism::text::Position& p) { w(std::make_pair(p.block, p.byte)); });
        if (owner) conn.keep_alive(owner);
        return conn;
    }
    Connection observe_focus(nb::callable cb) {
        auto conn = bound().on_focus().connect([w = WeakCallback(cb)] { w(); });
        if (owner) conn.keep_alive(owner);
        return conn;
    }
    void set_marks(const std::vector<PyMark>& marks) {
        auto* d = &bound();
        auto converted = marks_from(marks);
        list_op_dispatch(owner, [d, converted = std::move(converted)] { d->set_marks(converted); });
    }
    // Any thread: posted. Lines changed since a reference, as the gutter's bars.
    void set_line_changes(const std::vector<PyLineChange>& changes, bool tint) {
        auto* d = &bound();
        auto converted = line_changes_from(changes);
        list_op_dispatch(owner, [d, converted = std::move(converted), tint] { d->set_line_changes(converted, tint); });
    }
    // Any thread: posted. Lines tests ran or missed.
    void set_line_coverage(const std::vector<std::size_t>& covered, const std::vector<std::size_t>& missed) {
        auto* d = &bound();
        std::vector<prism::text::LineCoverage> lines;
        for (std::size_t block : covered) lines.push_back({block, true});
        for (std::size_t block : missed) lines.push_back({block, false});
        list_op_dispatch(owner, [d, lines = std::move(lines)] { d->set_line_coverage(lines); });
    }
    std::vector<std::pair<std::size_t, bool>> line_coverage() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<std::pair<std::size_t, bool>>>([d] {
            std::vector<std::pair<std::size_t, bool>> out;
            for (const auto& c : d->line_coverage()) out.emplace_back(c.block, c.covered);
            return out;
        });
    }
    bool line_changes_tinted() const {
        auto* d = &bound();
        return dispatch_sync_read<bool>([d] { return d->line_changes_tinted(); });
    }
    // Any thread: posted. Read-only rows shown above a block, moved by edits.
    void set_phantom_lines(const std::vector<PyPhantomLine>& lines, const std::map<std::int64_t, std::vector<PyWord>>& words) {
        auto* d = &bound();
        auto converted = phantom_lines_from(lines, words);
        list_op_dispatch(owner, [d, converted = std::move(converted)] { d->set_phantom_lines(converted); });
    }
    std::vector<PyPhantomLine> phantom_lines() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<PyPhantomLine>>([d] {
            std::vector<PyPhantomLine> out;
            for (const auto& p : d->phantom_lines())
                out.emplace_back(p.block, std::string(phantom_kinds[static_cast<std::size_t>(p.kind)]), p.rows, p.tag);
            return out;
        });
    }
    void set_folds(const std::vector<PyFold>& folds) {
        auto* d = &bound();
        std::vector<prism::text::Fold> converted;
        for (const auto& [first, count, label] : folds) converted.push_back({first, count, label});
        list_op_dispatch(owner, [d, converted = std::move(converted)] { d->set_folds(converted); });
    }
    std::vector<PyFold> folds() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<PyFold>>([d] {
            std::vector<PyFold> out;
            for (const auto& f : d->folds()) out.emplace_back(f.first, f.count, f.label);
            return out;
        });
    }
    void set_sections(const std::vector<PySection>& sections) {
        auto* d = &bound();
        std::vector<prism::text::Section> converted;
        for (const auto& [head, count, closed] : sections) converted.push_back({head, count, closed});
        list_op_dispatch(owner, [d, converted = std::move(converted)] { d->set_sections(converted); });
    }
    void set_sections_by_indent(bool on) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, on] { d->set_sections_by_indent(on); });
    }
    std::size_t kept_heads() const {
        auto* d = &bound();
        return dispatch_sync_read<std::size_t>([d] { return d->kept_heads(); });
    }
    void set_kept_heads(std::size_t most) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, most] { d->set_kept_heads(most); });
    }
    static std::vector<PySection> sections_of(const prism::text::Document& d) {
        std::vector<PySection> out;
        for (const auto& s : d.sections()) out.emplace_back(s.head, s.count, s.closed);
        return out;
    }
    std::vector<PySection> sections() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<PySection>>([d] { return sections_of(*d); });
    }
    Connection observe_sections(nb::callable cb) {
        auto* d = &bound();
        auto conn = d->on_folds_change().connect([d, call = WeakCallback(cb)] { call(sections_of(*d)); });
        if (owner) conn.keep_alive(owner);
        return conn;
    }
    void close_section(std::size_t block) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, block] { d->close_section(block); });
    }
    void open_section(std::size_t block) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, block] { d->open_section(block); });
    }
    void close_sections() {
        auto* d = &bound();
        list_op_dispatch(owner, [d] { d->close_sections(); });
    }
    void open_sections() {
        auto* d = &bound();
        list_op_dispatch(owner, [d] { d->open_sections(); });
    }
    void set_changed_words(const std::vector<PyWord>& words) {
        auto* d = &bound();
        std::vector<prism::text::Range> converted;
        for (const auto& [block, begin, end] : words) converted.push_back({{block, begin}, {block, end}});
        list_op_dispatch(owner, [d, converted = std::move(converted)] { d->set_changed_words(converted); });
    }
    void set_lit_lines(std::vector<std::size_t> blocks) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, blocks = std::move(blocks)] { d->set_lit_lines(blocks); });
    }
    std::vector<std::size_t> lit_lines() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<std::size_t>>([d] { return d->lit_lines(); });
    }
    void set_uses(const std::vector<PyWord>& uses) {
        auto* d = &bound();
        std::vector<prism::text::Range> converted;
        for (const auto& [block, begin, end] : uses) converted.push_back({{block, begin}, {block, end}});
        list_op_dispatch(owner, [d, converted = std::move(converted)] { d->set_uses(converted); });
    }
    std::vector<PyWord> uses() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<PyWord>>([d] {
            std::vector<PyWord> out;
            for (const auto& use : d->uses()) out.emplace_back(use.begin.block, use.begin.byte, use.end.byte);
            return out;
        });
    }
    void set_call_hint(BlockByte at, std::string text, BlockByte lit, std::string note) {
        auto* d = &bound();
        prism::text::CallHint hint{{at.first, at.second}, std::move(text), lit.first, lit.second, std::move(note)};
        list_op_dispatch(owner, [d, hint = std::move(hint)] { d->set_call_hint(hint); });
    }
    void end_call_hint() {
        auto* d = &bound();
        list_op_dispatch(owner, [d] { d->set_call_hint(std::nullopt); });
    }
    std::optional<std::string> call_hint() const {
        auto* d = &bound();
        return dispatch_sync_read<std::optional<std::string>>([d] {
            return d->call_hint() ? std::optional{d->call_hint()->text} : std::nullopt;
        });
    }
    void set_phantom_click(nb::callable fn) {
        auto* d = &bound();
        auto* slot = dynamic_cast<SlotDocument*>(owner.get());
        if (!slot) throw nb::value_error("set_phantom_click(): document handle is not bound to a Model");
        slot->phantom_click = fn;
        list_op_dispatch(owner, [d, slot] { d->set_phantom_click(python_phantom_click(slot)); });
    }
    std::vector<PyLineChange> line_changes() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<PyLineChange>>([d] {
            std::vector<PyLineChange> out;
            for (const auto& c : d->line_changes())
                out.emplace_back(c.first, c.count, std::string(line_change_kinds[static_cast<std::size_t>(c.kind)]));
            return out;
        });
    }
    void set_completer(nb::callable fn) {
        auto* d = &bound();
        auto* slot = dynamic_cast<SlotDocument*>(owner.get());
        if (!slot) throw nb::value_error("set_completer(): document handle is not bound to a Model");
        slot->completer = fn;
        list_op_dispatch(owner, [d, slot] { d->set_completer(python_completer(slot)); });
    }
    void set_completes_after(std::vector<std::string> endings) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, endings = std::move(endings)] { d->set_completes_after(endings); });
    }
    void refresh_completion() {
        auto* d = &bound();
        list_op_dispatch(owner, [d] { d->refresh_completion(); });
    }
    void set_completion_about(nb::callable fn, bool markdown) {
        auto* d = &bound();
        auto* slot = dynamic_cast<SlotDocument*>(owner.get());
        if (!slot) throw nb::value_error("set_completion_about(): document handle is not bound to a Model");
        if (markdown) (void)document_from("", true);   // no prism-markdown: raise here, not later
        slot->completion_about = fn;
        prism::text::HoverFormat format;
        if (markdown) format = [](std::string_view text) { return document_from(std::string{text}, true); };
        list_op_dispatch(owner, [d, slot, format = std::move(format)] { d->set_completion_about(python_completion_about(slot), format); });
    }
    void refresh_completion_about() {
        auto* d = &bound();
        list_op_dispatch(owner, [d] { d->refresh_completion_about(); });
    }
    void set_hover(nb::callable fn, bool markdown) {
        auto* d = &bound();
        auto* slot = dynamic_cast<SlotDocument*>(owner.get());
        if (!slot) throw nb::value_error("set_hover(): document handle is not bound to a Model");
        if (markdown) (void)document_from("", true);   // no prism-markdown: raise here, not later
        slot->hover = fn;
        prism::text::HoverFormat format;
        if (markdown) format = [](std::string_view text) { return document_from(std::string{text}, true); };
        list_op_dispatch(owner, [d, slot, format = std::move(format)] {
            d->set_hover(python_hover(slot));
            d->set_hover_format(format);
        });
    }
    void set_gutter_hover(nb::callable fn, bool markdown) {
        auto* d = &bound();
        auto* slot = dynamic_cast<SlotDocument*>(owner.get());
        if (!slot) throw nb::value_error("set_gutter_hover(): document handle is not bound to a Model");
        if (markdown) (void)document_from("", true);   // no prism-markdown: raise here, not later
        slot->gutter_hover = fn;
        prism::text::HoverFormat format;
        if (markdown) format = [](std::string_view text) { return document_from(std::string{text}, true); };
        list_op_dispatch(owner, [d, slot, format = std::move(format)] {
            d->set_gutter_hover(python_gutter_hover(slot));
            d->set_gutter_hover_format(format);
        });
    }
    void set_gutter_click(nb::callable fn) {
        auto* d = &bound();
        auto* slot = dynamic_cast<SlotDocument*>(owner.get());
        if (!slot) throw nb::value_error("set_gutter_click(): document handle is not bound to a Model");
        slot->gutter_click = fn;
        list_op_dispatch(owner, [d, slot] { d->set_gutter_click(python_line_click(slot, &SlotDocument::gutter_click)); });
    }
    // Any thread: posted.
    void set_margin_texts(const std::vector<nb::tuple>& texts, int limit) {
        if (limit < 1) throw nb::value_error("Document.set_margin_texts: limit is at least 1");
        auto* d = &bound();
        std::vector<prism::text::MarginText> converted;
        for (const auto& t : texts) converted.push_back(margin_text_from(t));
        list_op_dispatch(owner, [d, converted = std::move(converted), limit] { d->set_margin_texts(converted, limit); });
    }
    std::vector<PyMarginText> margin_texts() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<PyMarginText>>([d] {
            std::vector<PyMarginText> out;
            for (const auto& t : d->margin_texts()) out.emplace_back(t.first, t.count, t.text, t.tooltip);
            return out;
        });
    }
    // Any thread: posted.
    void set_inlay_hints(const std::vector<PyInlayHint>& hints) {
        auto* d = &bound();
        std::vector<prism::text::InlayHint> converted;
        converted.reserve(hints.size());
        for (const auto& [block, byte, text] : hints) converted.push_back({{block, byte}, text});
        list_op_dispatch(owner, [d, converted = std::move(converted)] { d->set_inlay_hints(converted); });
    }
    std::vector<PyInlayHint> inlay_hints() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<PyInlayHint>>([d] {
            std::vector<PyInlayHint> out;
            for (const auto& h : d->inlay_hints()) out.emplace_back(h.at.block, h.at.byte, h.text);
            return out;
        });
    }
    // Any thread: posted.
    void set_semantic_spans(const std::vector<PySemanticSpan>& spans) {
        auto* d = &bound();
        std::vector<prism::text::SemanticSpan> converted;
        converted.reserve(spans.size());
        for (const auto& [block, begin, end, style] : spans) converted.push_back({block, begin, end, style_from(style)});
        list_op_dispatch(owner, [d, converted = std::move(converted)]() mutable { d->set_semantic_spans(std::move(converted)); });
    }
    std::vector<PySemanticSpan> semantic_spans() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<PySemanticSpan>>([d] {
            std::vector<PySemanticSpan> out;
            for (const auto& s : d->semantic_spans()) out.emplace_back(s.block, s.begin, s.end, style_name(s.style));
            return out;
        });
    }
    void set_margin_click(nb::callable fn) {
        auto* d = &bound();
        auto* slot = dynamic_cast<SlotDocument*>(owner.get());
        if (!slot) throw nb::value_error("set_margin_click(): document handle is not bound to a Model");
        slot->margin_click = fn;
        list_op_dispatch(owner, [d, slot] { d->set_margin_click(python_line_click(slot, &SlotDocument::margin_click)); });
    }
    void set_link_click(nb::callable fn) {
        auto* d = &bound();
        auto* slot = dynamic_cast<SlotDocument*>(owner.get());
        if (!slot) throw nb::value_error("set_link_click(): document handle is not bound to a Model");
        slot->link_click = fn;
        list_op_dispatch(owner, [d, slot] { d->set_link_click(python_link_click(slot)); });
    }
    void append(const std::vector<nb::object>& given, std::size_t max_lines) {
        auto* d = &bound();
        std::vector<prism::text::AnsiLine> lines;
        for (const auto& l : given) lines.push_back(ansi_line_from(l, lines.size()));
        list_op_dispatch(owner, [d, lines = std::move(lines), max_lines]() mutable { d->append(std::move(lines), max_lines); });
    }
    void clear() {
        auto* d = &bound();
        list_op_dispatch(owner, [d] { d->clear(); });
    }
    void set_gutter_marks(const std::vector<nb::tuple>& marks) {
        auto* d = &bound();
        auto converted = gutter_marks_from(marks);
        list_op_dispatch(owner, [d, converted = std::move(converted)] { d->set_gutter_marks(converted); });
    }
    using PyGutterMark = std::tuple<std::size_t, std::string, std::optional<std::int64_t>>;
    static std::vector<PyGutterMark> py_gutter_marks(const std::vector<prism::text::GutterMark>& marks) {
        std::vector<PyGutterMark> out;
        for (const auto& m : marks)
            out.emplace_back(m.block, std::string(gutter_mark_name(m.kind)), m.tag);
        return out;
    }
    std::vector<PyGutterMark> gutter_marks() const {
        auto* d = &bound();
        return dispatch_sync_read<std::vector<PyGutterMark>>([d] { return py_gutter_marks(d->gutter_marks()); });
    }
    std::optional<std::size_t> paused_line() const {
        auto* d = &bound();
        return dispatch_sync_read<std::optional<std::size_t>>([d] { return d->paused_line(); });
    }
    Connection observe_gutter_marks(nb::callable cb) {
        auto conn = bound().on_gutter_marks_edited().connect(
            [w = WeakCallback(cb)](const std::vector<prism::text::GutterMark>& m) { w(py_gutter_marks(m)); });
        if (owner) conn.keep_alive(owner);
        return conn;
    }
    static prism::text::LineNote line_note_of(const nb::object& item) {
        const nb::tuple t(item);
        if (t.size() != 2 && t.size() != 3) throw nb::type_error("a line note is (block, text) or (block, text, tone)");
        const auto tone = t.size() == 3 ? prism_py::tone_from_name(nb::cast<std::string>(t[2])) : prism::ui::Tone::muted;
        return {nb::cast<std::size_t>(t[0]), nb::cast<std::string>(t[1]), tone};
    }
    void set_line_notes(const std::vector<nb::object>& notes) {
        auto* d = &bound();
        std::vector<prism::text::LineNote> converted;
        for (const auto& item : notes) converted.push_back(line_note_of(item));
        list_op_dispatch(owner, [d, converted = std::move(converted)] { d->set_line_notes(converted); });
    }
    void set_paused_line(std::optional<std::size_t> block) {
        auto* d = &bound();
        list_op_dispatch(owner, [d, block] { d->set_paused_line(block); });
    }
    Connection observe_completing(nb::callable cb) {
        auto conn = bound().on_completing().connect(
            [w = WeakCallback(cb)](const prism::text::Completion& c) { w(told_completion(c)); });
        if (owner) conn.keep_alive(owner);
        return conn;
    }
    Connection observe_follow(nb::callable cb) {
        auto conn = bound().on_follow().connect(
            [w = WeakCallback(cb)](const prism::text::Position& p) { w(std::make_pair(p.block, p.byte)); });
        if (owner) conn.keep_alive(owner);
        return conn;
    }
    void refresh_hover() {
        auto* d = &bound();
        list_op_dispatch(owner, [d] { d->refresh_hover(); });
    }
};

inline BoundDocument& as_document(nb::object h, const char* what) {
    if (!nb::isinstance<BoundDocument>(h))
        throw nb::type_error((std::string(what) + ": expected a document field (prism.document())").c_str());
    return nb::cast<BoundDocument&>(h);
}
