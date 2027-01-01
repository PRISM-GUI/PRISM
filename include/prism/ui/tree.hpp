#pragma once

#include <prism/core/field.hpp>
#include <prism/core/list.hpp>
#include <prism/core/reflect_leaf.hpp>
#include <prism/core/types.hpp>
#include <prism/delegates/text_delegates.hpp>
#include <prism/input/input_event.hpp>
#include <prism/ui/delegate.hpp>
#include <prism/ui/filter_words.hpp>

#include <any>
#include <cstdint>
#include <fmt/format.h>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#if __cpp_impl_reflection
#include <meta>
#endif

namespace prism::ui {
using namespace prism::core;

using TreeNodeId = uint64_t;

struct TreeSource {
    std::function<size_t()> root_count;
    std::function<TreeNodeId(size_t)> root_at;
    std::function<size_t(TreeNodeId)> child_count;
    std::function<TreeNodeId(TreeNodeId, size_t)> child_at;
    std::function<std::string(TreeNodeId)> label;
    std::function<bool(TreeNodeId)> has_children;
    // More about the node, dimmed after its label (a file's folder); the filter reads it too.
    std::function<std::string(TreeNodeId)> note{};
    std::function<Tone(TreeNodeId)> tone{};   // the icon's colour (ui/tone.hpp)
    std::function<Tone(TreeNodeId)> label_tone{};   // the label's colour; normal: the text's
    std::function<bool(TreeNodeId)> bold{};          // the label in bold: the one that stands out
    std::function<std::optional<std::string>(TreeNodeId)> icon{};   // a glyph from the icon font
    // An image icon (render::load_image reads one from a file); it wins over the glyph. Images
    // draw the same everywhere, while the web build ships only a few of the font's glyphs.
    std::function<std::shared_ptr<const Image>(TreeNodeId)> image{};
    std::function<std::vector<std::pair<std::string, std::string>>(TreeNodeId)> attributes{};
    // A checkbox on the node (nullopt: none), and what a click on it does.
    std::function<std::optional<bool>(TreeNodeId)> checked{};
    // A node not ticked, but some of what is under it is: its box holds a dash. A click ticks it.
    std::function<bool(TreeNodeId)> partly_checked{};
    std::function<void(TreeNodeId, bool)> set_checked{};
    // Renames the node in place (F2, double-click); false refuses the name and keeps the editor.
    std::function<bool(TreeNodeId, std::string_view)> rename{};
    // One-character buttons for the row, left to right; a click on the i-th one calls
    // run_action(id, i). Shown after the row's words while it is hovered (or selected).
    std::function<std::vector<std::string>(TreeNodeId)> actions{};
    std::function<void(TreeNodeId, std::size_t)> run_action{};
    // The node above `id`; nullopt for a root, and for an id the tree does not hold. With it,
    // expand() and reveal() go straight up from the node; without, they search down from the roots
    // and give up on a large tree.
    // What a row carries when dragged out of the tree (a file's path, an app's object); an empty
    // any: nothing. With on_move too, the row still moves inside the tree (ui::CarryingDrag).
    std::function<std::any(TreeNodeId)> drag{};
    std::function<std::optional<TreeNodeId>(TreeNodeId)> parent{};
};

template <typename T>
concept TreeStorage = requires(const T& t, TreeNodeId id, size_t i) {
    { t.root_count() } -> std::convertible_to<size_t>;
    { t.root_at(i) } -> std::convertible_to<TreeNodeId>;
    { t.child_count(id) } -> std::convertible_to<size_t>;
    { t.child_at(id, i) } -> std::convertible_to<TreeNodeId>;
    { t.label(id) } -> std::convertible_to<std::string>;
    { t.has_children(id) } -> std::convertible_to<bool>;
};

template <TreeStorage T>
TreeSource wrap_tree_storage(T& data) {
    TreeSource src;
    src.root_count = [&data] { return data.root_count(); };
    src.root_at = [&data](size_t i) { return data.root_at(i); };
    src.child_count = [&data](TreeNodeId id) { return data.child_count(id); };
    src.child_at = [&data](TreeNodeId id, size_t i) { return data.child_at(id, i); };
    src.label = [&data](TreeNodeId id) { return data.label(id); };
    src.has_children = [&data](TreeNodeId id) { return data.has_children(id); };
    if constexpr (requires(const T& t, TreeNodeId id) { { t.note(id) } -> std::convertible_to<std::string>; }) {
        src.note = [&data](TreeNodeId id) { return data.note(id); };
    }
    if constexpr (requires(const T& t, TreeNodeId id) { { t.tone(id) } -> std::same_as<Tone>; }) {
        src.tone = [&data](TreeNodeId id) { return data.tone(id); };
    }
    if constexpr (requires(const T& t, TreeNodeId id) { { t.label_tone(id) } -> std::same_as<Tone>; }) {
        src.label_tone = [&data](TreeNodeId id) { return data.label_tone(id); };
    }
    if constexpr (requires(const T& t, TreeNodeId id) { { t.bold(id) } -> std::convertible_to<bool>; }) {
        src.bold = [&data](TreeNodeId id) { return static_cast<bool>(data.bold(id)); };
    }
    if constexpr (requires(const T& t, TreeNodeId id) { t.drag(id); }) {
        src.drag = [&data](TreeNodeId id) -> std::any { return data.drag(id); };
    }
    if constexpr (requires(const T& t, TreeNodeId id) { t.icon(id); }) {
        src.icon = [&data](TreeNodeId id) { return data.icon(id); };
    }
    if constexpr (requires(const T& t, TreeNodeId id) { t.image(id); }) {
        src.image = [&data](TreeNodeId id) { return data.image(id); };
    }
    if constexpr (requires(const T& t, TreeNodeId id) { { t.parent(id) } -> std::convertible_to<std::optional<TreeNodeId>>; }) {
        src.parent = [&data](TreeNodeId id) { return data.parent(id); };
    }
    if constexpr (requires(const T& t, TreeNodeId id) { t.attributes(id); }) {
        src.attributes = [&data](TreeNodeId id) { return data.attributes(id); };
    }
    if constexpr (requires(T& t, TreeNodeId id) { t.checked(id); t.set_checked(id, true); }) {
        src.checked = [&data](TreeNodeId id) { return data.checked(id); };
        src.set_checked = [&data](TreeNodeId id, bool on) { data.set_checked(id, on); };
        if constexpr (requires(T& t, TreeNodeId id) { { t.partly_checked(id) } -> std::convertible_to<bool>; })
            src.partly_checked = [&data](TreeNodeId id) { return static_cast<bool>(data.partly_checked(id)); };
    }
    if constexpr (requires(T& t, TreeNodeId id, std::string_view s) { { t.rename(id, s) } -> std::convertible_to<bool>; }) {
        src.rename = [&data](TreeNodeId id, std::string_view s) { return data.rename(id, s); };
    }
    if constexpr (requires(T& t, TreeNodeId id, std::size_t i) {
                      { t.actions(id) } -> std::convertible_to<std::vector<std::string>>;
                      t.run_action(id, i);
                  }) {
        src.actions = [&data](TreeNodeId id) { return data.actions(id); };
        src.run_action = [&data](TreeNodeId id, std::size_t i) { data.run_action(id, i); };
    }
    return src;
}

// A node's name being edited in place.
struct TreeRename {
    TextEdit text{};
    bool rejected = false;   // the source refused the last commit
    LineView view{};
    bool operator==(const TreeRename&) const = default;
};

struct TreeRow {
    TreeNodeId id = 0;
    std::string label;
    std::optional<std::string> icon{};
    int depth = 0;
    bool has_children = false;
    bool expanded = false;
    bool selected = false;
    std::shared_ptr<const Image> image{};   // drawn in the icon slot instead of `icon`
    std::optional<bool> checked{};          // the node's checkbox, if it has one
    std::optional<TreeRename> rename{};     // the editor over the label, while renaming
    std::vector<std::string> actions{};     // one-character buttons, left to right
    Tone tone = Tone::normal;               // the icon's colour
    Tone label_tone = Tone::normal;         // the label's colour; normal: the text's
    bool bold = false;                      // the label in bold
    std::string note{};                     // dimmed, after the label
    bool partly_checked = false;            // not ticked, but something under it is: a dash in the box

    bool operator==(const TreeRow&) const = default;
};

struct TreeDetail {
    std::string label;
    std::vector<std::pair<std::string, std::string>> attributes;

    bool operator==(const TreeDetail&) const = default;
};

template <>
struct Widget<TreeRow> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;
    static constexpr Role access_role = Role::TreeItem;
    static void describe(const Field<TreeRow>& f, AccessInfo& a) {
        const auto& r = f.get();
        a.name = r.note.empty() ? r.label : r.label + ", " + r.note;
        a.selected = r.selected;
        a.checked = r.checked;
        if (r.partly_checked) a.name += ", partly checked";   // no third state in AccessInfo::checked
        if (r.has_children) a.expanded = r.expanded;
        a.level = static_cast<std::size_t>(r.depth) + 1;
    }
    static constexpr Height row_h{22.f};
    static constexpr float font = 13.f, marker_slot = 14.f, check_slot = 20.f, box = 16.f;
    static constexpr float icon_slot = 1.6f * font, right_pad = 4.f, note_gap = 8.f;
    static constexpr float action_w = 22.f;   // one action's square slot
    static constexpr float action_gap = 12.f, action_margin = 12.f;   // from the words; from the row's end, where a scroll bar lies

    // Where a row's checkbox starts, and whether a click at `x` (row-local) lands on it.
    static float marker_x(const TreeRow& row) { return 8.f + static_cast<float>(row.depth) * 16.f; }
    static float check_x(const TreeRow& row) { return marker_x(row) + marker_slot; }
    static bool on_marker(const TreeRow& row, float x) {
        return row.has_children && x >= marker_x(row) && x < check_x(row);
    }
    static bool on_check(const TreeRow& row, float x) {
        return row.checked && x >= check_x(row) && x < check_x(row) + box;
    }

    // Where the actions start: after the words, so the pointer has no way to go; at the row's end,
    // over the words, when they leave no room; never over the arrow or the check box.
    static float actions_x(const TreeRow& row, float row_w, const TextMeasurer* m) {
        const float words = text_width(m, row.label, font, render::FontStyle{render::FontRole::Ui, row.bold})
                          + (row.note.empty() ? 0.f : note_gap + text_width(m, row.note, font));
        const float at_end = row_w - action_margin - static_cast<float>(row.actions.size()) * action_w;
        return std::max(words_x(row).raw(), std::min(words_x(row).raw() + words + action_gap, at_end));
    }

    // Which action a row-local x lands on; none beside them or when the row has none.
    static std::optional<std::size_t> action_at(const TreeRow& row, float x, float row_w, const TextMeasurer* m) {
        const float slot = (x - actions_x(row, row_w, m)) / action_w;
        if (slot < 0.f || slot >= static_cast<float>(row.actions.size())) return std::nullopt;
        return static_cast<std::size_t>(slot);
    }

    static void draw_chevron(DrawList& dl, Point c, bool open, Color color) {
        constexpr float reach = 4.f, depth = 2.f;   // half its length, half its thickness
        auto at = [&](float along, float across) {
            return open ? Point{c.x + DX{along}, c.y + DY{across}} : Point{c.x + DX{across}, c.y + DY{along}};
        };
        dl.polyline({at(-reach, -depth), at(0.f, depth), at(reach, -depth)}, color, 1.5f);
    }

    // Where the label starts, after the indent, the marker, the check box and the icon.
    static X words_x(const TreeRow& row) {
        float x = 8.f + static_cast<float>(row.depth) * 16.f + marker_slot;
        if (row.checked) x += check_slot;
        if (row.image || row.icon) x += icon_slot;
        return X{x};
    }

    // The editor's box, in a row `w` wide.
    static Rect rename_box(const TreeRow& row, Width w) {
        const X x = words_x(row);
        return Rect{delegate_detail::make_point(x - DX{4.f}, Y{1.f}), Size{Width{w.raw() - x.raw() + 2.f}, Height{row_h.raw() - 2.f}}};
    }

    // The label and the note in full when a row `w` wide cuts one of them, else empty.
    static std::string cut_words(const TreeRow& row, Width w, const Theme& t) {
        const float room = w.raw() - right_pad - words_x(row).raw();
        const float label_w = text_width(t.measurer, row.label, font);
        const float note_w = row.note.empty() ? 0.f : note_gap + text_width(t.measurer, row.note, font);
        if (label_w + note_w <= room) return {};
        return row.note.empty() ? row.label : row.label + "\n" + row.note;
    }

    // The label, then the note in what is left of the row; either ends in an ellipsis when cut.
    static void draw_words(DrawList& dl, const TreeRow& row, X x, Width w, const Theme& t) {
        const float room = w.raw() - right_pad - x.raw();
        const render::FontStyle look{render::FontRole::Ui, row.bold};
        std::string label = fit_text(t.measurer, row.label, room, font, look);
        const float used = text_width(t.measurer, label, font, look) + note_gap;
        dl.text(std::move(label), delegate_detail::make_point(x, Y{4.f}), font,
                row.label_tone == Tone::normal ? t.text : tone_color(row.label_tone, t), 0.f, render::TextAnchor::TopLeft, look);
        if (std::string note = fit_text(t.measurer, row.note, room - used, font); !note.empty())
            dl.text(std::move(note), delegate_detail::make_point(x + DX{used}, Y{4.f}), font, t.text_muted);
    }

    static void record(DrawList& dl, const Field<TreeRow>& field, WidgetNode& node) {
        auto& row = field.get();
        auto& vs = node_vs(node);
        auto& t = node_theme(node);
        bool highlight = vs.hovered || row.selected;
        // An ordinary row is clear, so the rows do not end in a visible edge; still drawn, as what a
        // widget draws is what takes the clicks.
        auto bg = highlight ? t.surface_hover : Color::rgba(0, 0, 0, 0);
        auto w = delegate_detail::widget_w(node);
        dl.filled_rect(delegate_detail::make_rect(X{0}, Y{0}, w, row_h), bg);

        // Marker, icon and label are separate commands in fixed slots: icon glyphs (Nerd Font,
        // via the mono fallback) ink wider than their advance, so in one string they ran into
        // the label once the UI font's space was narrower than the mono font's.
        X x = X{8.f} + DX{static_cast<float>(row.depth) * 16.f};
        if (row.has_children)
            draw_chevron(dl, Point{x + DX{4.f}, Y{row_h.raw() / 2 + 1.f}}, row.expanded, t.text_muted);
        x = x + DX{marker_slot};
        if (row.checked) {
            draw_check_box(dl, x, Y{(row_h.raw() - box) / 2}, row.partly_checked ? CheckMark::some : *row.checked ? CheckMark::all : CheckMark::none, WidgetVisualState{}, t);
            x = x + DX{check_slot};
        }
        if (row.image) {
            constexpr float image_size = 16.f;
            dl.image(row.image, Rect{delegate_detail::make_point(x, Y{(row_h.raw() - image_size) / 2}),
                                     Size{Width{image_size}, Height{image_size}}},
                     icon_tint(row.image, tone_color(row.tone, t)));
        } else if (row.icon) {
            dl.text(*row.icon, delegate_detail::make_point(x, Y{4.f}), font, tone_color(row.tone, t));
        }
        x = words_x(row);
        if (row.rename)
            draw_line_editor(dl, row.rename->text, row.rename->rejected,
                             rename_box(row, w),
                             font, t, row.rename->view);
        else
            draw_words(dl, row, x, w, t);

        // The row's actions: each glyph centred in its slot, on a background in the row's colour
        // up to the row's end, so a long label never shows through. Shown while the row is hovered, or selected (a
        // touch screen has no hover).
        if (highlight && !row.actions.empty() && !row.rename) {
            const float left = actions_x(row, w.raw(), t.measurer);
            dl.filled_rect(delegate_detail::make_rect(X{left}, Y{0}, Width{w.raw() - left}, row_h), bg);
            for (std::size_t i = 0; i < row.actions.size(); ++i)
                dl.text(row.actions[i],
                        delegate_detail::make_point(X{left + (static_cast<float>(i) + 0.5f) * action_w}, Y{row_h.raw() / 2}),
                        font, t.text, 0.f, render::TextAnchor::Center);
        }
    }

    // Selection/expand/keyboard nav are handled centrally by TreeController via the
    // container's row-click and container-level keyboard wiring (see ViewBuilder::tree(),
    // Task 5/6) -- an individual row has nothing of its own to mutate on input.
    static void handle_input(Field<TreeRow>&, const InputEvent&, WidgetNode&) {}
};

template <>
struct Widget<std::optional<TreeDetail>> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;
    // Fallback only, used before layout has ever run (node_allocated() still zero) --
    // vb.tree() places this widget in an hstack alongside the row list, so its real
    // allocated height is the full viewport height (the hstack's cross axis), not a fixed
    // size. Drawing to a hardcoded height regardless of allocation left the rest of the
    // column unpainted -- showing raw canvas background as the list (and its window) grew
    // taller.
    static constexpr Height panel_h{200.f};

    static void record(DrawList& dl, const Field<std::optional<TreeDetail>>& field, WidgetNode& node) {
        auto& t = node_theme(node);
        auto w = delegate_detail::widget_w(node);
        auto allocated_h = node_allocated(node).h;
        auto h = allocated_h.raw() > 0.f ? allocated_h : panel_h;
        dl.filled_rect(delegate_detail::make_rect(X{0}, Y{0}, w, h), t.surface);

        auto& value = field.get();
        if (!value) {
            dl.text("No selection", delegate_detail::make_point(X{8.f}, Y{8.f}), 13, t.text);
            return;
        }
        Y y{8.f};
        dl.text(value->label, delegate_detail::make_point(X{8.f}, y), 13, t.text);
        y = y + DY{18.f};
        for (auto& [k, v] : value->attributes) {
            dl.text(k + ": " + v, delegate_detail::make_point(X{8.f}, y), 13, t.text);
            y = y + DY{18.f};
        }
    }

    static void handle_input(Field<std::optional<TreeDetail>>&, const InputEvent&, WidgetNode&) {}
};

namespace tree_detail {
inline TreeRow make_row(const TreeSource& source, TreeNodeId id, int depth,
                        const std::set<TreeNodeId>& expanded, const std::set<TreeNodeId>& selected) {
    TreeRow row;
    row.id = id;
    row.label = source.label(id);
    if (source.note) row.note = source.note(id);
    if (source.tone) row.tone = source.tone(id);
    if (source.label_tone) row.label_tone = source.label_tone(id);
    row.bold = source.bold && source.bold(id);
    row.icon = source.icon ? source.icon(id) : std::nullopt;
    row.image = source.image ? source.image(id) : nullptr;
    row.depth = depth;
    row.has_children = source.has_children(id);
    row.expanded = expanded.contains(id);
    row.selected = selected.contains(id);
    row.checked = source.checked ? source.checked(id) : std::nullopt;
    row.partly_checked = row.checked == std::optional{false} && source.partly_checked && source.partly_checked(id);
    if (source.actions) row.actions = source.actions(id);
    return row;
}

inline void flatten_node(const TreeSource& source, TreeNodeId id, int depth,
                          const std::set<TreeNodeId>& expanded,
                          const std::set<TreeNodeId>& selected,
                          std::vector<TreeRow>& out) {
    out.push_back(make_row(source, id, depth, expanded, selected));
    if (out.back().has_children && out.back().expanded) {
        size_t n = source.child_count(id);
        for (size_t i = 0; i < n; ++i)
            flatten_node(source, source.child_at(id, i), depth + 1, expanded, selected, out);
    }
}

inline std::string words_of(const TreeRow& row) { return row.note.empty() ? row.label : row.label + " " + row.note; }

// Appends `id`'s rows when it matches `words` or holds a node that does; returns whether it did.
// A node holding a match shows open on its matching rows; a matching node holding none shows as
// the user left it (open: all its children).
// simplify: walks the whole tree on each filter change; a source of ~100k nodes wants an index.
inline bool flatten_matching(const TreeSource& source, TreeNodeId id, int depth,
                             std::span<const std::string> words, const std::set<TreeNodeId>& expanded,
                             const std::set<TreeNodeId>& selected, bool fuzzy, std::vector<TreeRow>& out) {
    const size_t at = out.size();
    out.push_back(make_row(source, id, depth, expanded, selected));
    bool holds = false;
    if (out[at].has_children) {
        size_t n = source.child_count(id);
        for (size_t i = 0; i < n; ++i)
            holds = flatten_matching(source, source.child_at(id, i), depth + 1, words, expanded, selected, fuzzy, out) || holds;
    }
    if (holds) {
        out[at].expanded = true;
        return true;
    }
    out.resize(at + 1);
    if (!filter_match::holds_words(words_of(out[at]), words, fuzzy)) {
        out.pop_back();
        return false;
    }
    if (out[at].has_children && out[at].expanded) {
        size_t n = source.child_count(id);
        for (size_t i = 0; i < n; ++i)
            flatten_node(source, source.child_at(id, i), depth + 1, expanded, selected, out);
    }
    return true;
}
} // namespace tree_detail

inline std::vector<TreeRow> visible_rows(const TreeSource& source,
                                          const std::set<TreeNodeId>& expanded,
                                          const std::set<TreeNodeId>& selected = {}) {
    std::vector<TreeRow> rows;
    size_t n = source.root_count();
    for (size_t i = 0; i < n; ++i)
        tree_detail::flatten_node(source, source.root_at(i), 0, expanded, selected, rows);
    return rows;
}

// The rows a filter leaves: every row when it has no words.
inline std::vector<TreeRow> filtered_rows(const TreeSource& source, std::string_view filter,
                                          const std::set<TreeNodeId>& expanded,
                                          const std::set<TreeNodeId>& selected = {}, bool fuzzy = false) {
    const auto words = filter_match::filter_words(filter);
    if (words.empty()) return visible_rows(source, expanded, selected);
    std::vector<TreeRow> rows;
    size_t n = source.root_count();
    for (size_t i = 0; i < n; ++i)
        tree_detail::flatten_matching(source, source.root_at(i), 0, words, expanded, selected, fuzzy, rows);
    return rows;
}

// Where a dragged tree node goes, relative to the node it is dropped on.
enum class TreeDrop { Before, After, Inside };

inline Button fuzzy_toggle(bool on) { return Button{.text = "Fuzzy", .primary = false, .checked = on}; }

class TreeController {
public:
    explicit TreeController(TreeSource source) : source_(std::move(source)) {
        // The app setting `selected` selects that node alone (the controller's own moves go
        // through set_current and keep the selection they make).
        follow_ = selected.on_change().connect([this](const std::optional<TreeNodeId>& s) {
            if (setting_current_) return;
            selection.set(s ? std::vector<TreeNodeId>{*s} : std::vector<TreeNodeId>{});
            refresh();
        });
        follow_filter_ = filter.on_change().connect([this](const TextField<>&) {
            show_fuzzy_button();
            refresh();
        });
        follow_fuzzy_ = filter_fuzzy.on_change().connect([this](bool on) {
            if (fuzzy_button.get().checked != std::optional{on}) fuzzy_button.set(fuzzy_toggle(on));
            show_fuzzy_button();
            refresh();
        });
        follow_fuzzy_button_ = fuzzy_button.on_change().connect([this](const Button& b) {
            if (b.checked && *b.checked != filter_fuzzy.get()) filter_fuzzy.set(*b.checked);
        });
        refresh();
    }

    List<TreeRow> rows;
    Field<std::optional<TreeNodeId>> selected;          // the current node (keys move from it)
    Field<std::vector<TreeNodeId>> selection;           // every selected node, in the rows' order
    Field<std::optional<TreeDetail>> detail;
    // The filter box's text (vb.tree(ctrl, detail, true) shows it): the rows shown are the nodes
    // whose label holds every word, in any case, and the nodes holding them.
    Field<TextField<>> filter{TextField<>{.placeholder = "Filter"}};
    // With filter_fuzzy the words match as letters in order ("mcpp": main.cpp) instead of as
    // substrings; fuzzy_button is the Fuzzy toggle beside the box, kept in step with it.
    Field<bool> filter_fuzzy{};
    Field<Button> fuzzy_button{fuzzy_toggle(false)};
    // The toggle shows once it has something to act on (some text, or fuzzy on): an empty box
    // takes the whole width.
    Field<bool> fuzzy_button_shown{false};
    // A double click or Enter on a row: open it (as opposed to selecting it).
    core::SenderHub<TreeNodeId> activated;
    // reveal() asks the view to scroll the row at this index into view.
    core::SenderHub<std::size_t> reveal_row;
    // What a double click and Enter do: activate the row (a file tree opening files), or, by
    // default, rename it when the source can (double click) and act as a click (Enter). F2 renames
    // either way.
    bool double_click_activates = false;
    // Set it to let the user drag nodes (doc/design/drag-and-docking.md): called with the node,
    // the node it was dropped on and where; the app moves it in its data, then the rows refresh.
    std::function<void(TreeNodeId node, TreeNodeId target, TreeDrop where)> on_move;
    // vb.tree without a detail pane: as tall as its rows, up to this many, then it scrolls; no room at all without
    // rows. None: it takes the room there is. Read when the view is built.
    std::optional<std::size_t> fit_rows{};

    // A drop on the middle half of a node that can hold children goes inside it; nearer an
    // edge, before or after it.
    [[nodiscard]] static TreeDrop drop_zone(const TreeRow& target, float y, float height) {
        if (target.has_children && y > height * 0.25f && y < height * 0.75f) return TreeDrop::Inside;
        return y < height / 2 ? TreeDrop::Before : TreeDrop::After;
    }

    // Whether row `from` may be dropped on row `to`: not on itself, not inside its own subtree
    // (the rows right after it that are deeper).
    [[nodiscard]] bool can_move(std::size_t from, std::size_t to) const {
        if (!on_move || from >= rows.size() || to >= rows.size() || from == to) return false;
        if (to < from) return true;
        for (std::size_t i = from + 1; i <= to; ++i)
            if (rows[i].depth <= rows[from].depth) return true;
        return false;
    }

    void move_row(std::size_t from, std::size_t to, TreeDrop where) {
        if (!can_move(from, to)) return;
        on_move(rows[from].id, rows[to].id, where);
        refresh();
    }

    void refresh() {
        auto sel = selection.get();
        auto fresh = filtered_rows(source_, filter.get().value, expanded_, std::set<TreeNodeId>(sel.begin(), sel.end()),
                                  filter_fuzzy.get());
        if (rename_)
            for (auto& r : fresh)
                if (r.id == rename_->first) r.rename = rename_->second;
        rows.clear();
        for (auto& r : fresh) rows.push_back(r);
    }

    // Opens the nodes above `id`, so it shows, and `id` itself when it has children; the children
    // are pulled from the source the way a click pulls them. A leaf only gets its ancestors opened
    // (reveal a file). An unknown id does nothing. It does not scroll.
    // The source's `parent` gives the ancestors. Without one they are found by walking the source
    // from the roots until `id` turns up, visiting each node once and giving up after
    // expand_search_budget nodes (then it does nothing), so a cycle or a huge lazy source costs a
    // bounded number of pulls.
    void expand(TreeNodeId id) { expand_all(std::span{&id, 1}); }

    // expand() for many nodes, with the rows read again once: one at a time, each would read them all.
    // Give a large tree's source a `parent`.
    void expand_all(std::span<const TreeNodeId> ids) {
        const auto roots = source_.parent ? root_ids() : std::set<TreeNodeId>{};
        for (const TreeNodeId id : ids) {
            auto path = source_.parent ? path_up(id, roots) : path_to(id);
            if (path.empty()) continue;
            if (!source_.has_children(id)) path.pop_back();
            expanded_.insert(path.begin(), path.end());
        }
        refresh();
    }

    // Shows node `id` (a file tree's "show in files"): opens the nodes above it, not `id` itself;
    // clears the filter when it hides `id`; selects `id` alone and asks the view to scroll its row
    // into view (reveal_row). An unknown id does nothing.
    void reveal(TreeNodeId id) {
        auto path = path_to(id);
        if (path.empty()) return;
        path.pop_back();
        expanded_.insert(path.begin(), path.end());
        selection.set({id});
        selected.set(id);
        refresh();
        if (!row_of(id) && !filter.get().value.empty()) {
            auto box = filter.get();
            box.value.clear();
            filter.set(box);   // refreshes
        }
        revealed_ = id;
        if (auto row = row_of(id)) reveal_row.emit(*row);
    }

    // The row the last reveal() asked for, told once: a view made after it takes it too.
    std::optional<std::size_t> take_revealed() {
        const auto id = std::exchange(revealed_, std::nullopt);
        return id ? row_of(*id) : std::nullopt;
    }

    // Closes `id` (its descendants keep their own state). An unknown id does nothing.
    void collapse(TreeNodeId id) {
        if (expanded_.erase(id) > 0) refresh();
    }

    [[nodiscard]] bool is_expanded(TreeNodeId id) const { return expanded_.contains(id); }

    [[nodiscard]] bool renaming() const { return rename_.has_value(); }
    [[nodiscard]] bool drags_out() const { return static_cast<bool>(source_.drag); }
    [[nodiscard]] std::any dragged(std::size_t row) const {
        return source_.drag && row < rows.size() ? source_.drag(rows[row].id) : std::any{};
    }

    // A click on row `index` at `mb` (row-local), in a row `row_w` wide: on one of the row's
    // actions it runs it, without selecting or activating; on the checkbox it toggles it; on
    // the arrow of a row with children it selects the row and opens or closes it (the second click
    // of a double click on the arrow does nothing, so the row toggles once). A double-click
    // activates the node (double_click_activates) and opens or closes it, or renames it when the
    // source can; anything else selects (on_row_clicked), like Qt's QTreeView. A click on another
    // row ends a rename first.
    // A right press on row `index`: selects it, unless it is selected already (one of several),
    // so the tree's context menu acts on the rows the user sees selected.
    void on_row_context(size_t index) {
        if (index >= rows.size() || std::ranges::contains(selection.get(), rows[index].id)) return;
        on_row_clicked(index, rows[index], 0);
    }

    // The mouse over row `index`: in the editor of the row being renamed it places the caret and selects, and the
    // row hears nothing of it.
    bool rename_mouse(size_t index, const InputEvent& ev, Width row_w, const TextMeasurer* m) {
        if (!rename_ || index >= rows.size() || rows[index].id != rename_->first) return false;
        if (auto* dropped = std::get_if<Paste>(&ev)) {   // what a TextDrop before it made room for
            on_text(text_detail::single_line(dropped->text));
            return true;
        }
        if (!std::holds_alternative<MouseButton>(ev) && !std::holds_alternative<MouseMove>(ev) && !std::holds_alternative<TextDrop>(ev))
            return false;
        const Rect box = Widget<TreeRow>::rename_box(rows[index], row_w);
        if (auto after = text_detail::line_editor_mouse(m, rename_->second.text, rename_->second.view, ev, box.origin.x.raw(),
                                                        box.extent.w.raw(), Widget<TreeRow>::font)) {
            rename_->second.text = *after;
            show_rename();
        }
        return true;
    }

    void on_row_click(size_t index, const MouseButton& mb, Width row_w, const TextMeasurer* m, bool hovered) {
        if (index >= rows.size()) return;
        auto row = rows[index];
        if (rename_ && rename_->first == row.id) return;
        if (rename_ && !commit_rename()) cancel_rename();
        const bool buttons_shown = hovered || row.selected;   // a finger hovers nothing: its first tap selects
        if (auto action = Widget<TreeRow>::action_at(row, mb.position.x.raw(), row_w.raw(), m);
            action && buttons_shown && source_.run_action) {
            source_.run_action(row.id, *action);
            refresh();
            return;
        }
        if (Widget<TreeRow>::on_check(row, mb.position.x.raw())) return toggle_check(row.id);
        if (Widget<TreeRow>::on_marker(row, mb.position.x.raw())) {
            if (mb.clicks >= 2) return;
            flip_open(row);
            return on_row_clicked(index, row, mb.mods);
        }
        if (mb.clicks >= 2 && double_click_activates) {
            anchor_ = index;
            flip_open(row);
            select_row(row.id);
            activate(row.id);
            return;
        }
        if (mb.clicks >= 2 && source_.rename) {
            anchor_ = index;
            set_current(row.id);
            selection.set({row.id});
            return begin_rename(row.id);
        }
        if (mb.clicks >= 2) flip_open(row);
        on_row_clicked(index, row, mb.mods);
    }

    // A double click or Enter: open the node, as opposed to selecting it.
    void activate(TreeNodeId id) { activated.emit(id); }

    // Text typed or pasted while renaming.
    void on_text(std::string_view text) {
        if (!rename_) return;
        rename_->second.text = text_edit::insert(rename_->second.text, text, 0);
        rename_->second.rejected = false;
        rename_->second.view.preedit.clear();
        show_rename();
    }

    // An input method's text while renaming.
    void on_composition(const Composition& composition) {
        if (!rename_) return;
        text_detail::keep_composition(rename_->second.view, composition);
        show_rename();
    }

    void begin_rename(TreeNodeId id) {
        if (!source_.rename) return;
        rename_.emplace(id, TreeRename{text_edit::select_all(TextEdit{source_.label(id)})});
        refresh();
    }

    void cancel_rename() {
        rename_.reset();
        refresh();
    }

    // Hands the name to the source: true and closed if it took it, false and marked if not.
    bool commit_rename() {
        if (!rename_) return true;
        auto& [id, r] = *rename_;
        if (!source_.rename(id, r.text.text)) {
            r.rejected = true;
            show_rename();
            return false;
        }
        rename_.reset();
        refresh();
        return true;
    }

    void toggle_check(TreeNodeId id) {
        if (!source_.checked || !source_.set_checked) return;
        if (auto on = source_.checked(id)) source_.set_checked(id, !*on);
        refresh();
    }

    // A click on row `index`: Ctrl toggles it in the selection, Shift selects the range from the
    // last click, a plain click selects it alone. It never opens or closes the row.
    void on_row_clicked(size_t index, const TreeRow& row, std::uint16_t m = 0) {
        if (mods::shortcut(m)) {
            toggle(row.id);
            anchor_ = index;
            set_current(row.id);
            refresh();
            return;
        }
        if (m & mods::shift) {
            select_range(index);
            refresh();
            return;
        }
        anchor_ = index;
        set_current(row.id);
        selection.set({row.id});
        populate_detail(row.id);
        refresh();
    }

    // Opens or closes `row` if it has children; the caller refreshes.
    void flip_open(const TreeRow& row) {
        if (!row.has_children) return;
        if (!expanded_.erase(row.id)) expanded_.insert(row.id);
    }

    // Returns the index in `rows` that should be scrolled into view, if selection moved or
    // an expand/collapse happened; nullopt if `ev` wasn't a handled KeyPress.
    std::optional<size_t> on_key(const InputEvent& ev) {
        auto* kp = std::get_if<KeyPress>(&ev);
        if (!kp) return std::nullopt;
        if (rename_) {
            rename_key(*kp);
            return std::nullopt;
        }

        std::vector<TreeRow> snapshot;
        for (size_t i = 0; i < rows.size(); ++i) snapshot.push_back(rows[i]);
        if (snapshot.empty()) return std::nullopt;

        auto sel = selected.get();
        size_t cur = 0;
        bool has_cur = false;
        if (sel) {
            for (size_t i = 0; i < snapshot.size(); ++i)
                if (snapshot[i].id == *sel) { cur = i; has_cur = true; break; }
        }

        bool extend = (kp->mods & mods::shift) != 0;
        if (kp->key == keys::down || kp->key == keys::up) {
            bool down = kp->key == keys::down;
            if (!down && (!has_cur || cur == 0)) return std::nullopt;
            size_t next = down ? (has_cur ? cur + 1 : 0) : cur - 1;
            if (next >= snapshot.size()) return std::nullopt;
            if (extend && has_cur) {
                if (!anchor_) anchor_ = cur;
                select_range(next);
                refresh();
            } else {
                anchor_ = next;
                select_row(snapshot[next].id);
            }
            return next;
        }
        if (kp->key == keys::right) {
            if (!has_cur) return std::nullopt;
            auto& row = snapshot[cur];
            if (row.has_children && !row.expanded) {
                expanded_.insert(row.id);
                refresh();
                return cur;
            }
            if (row.expanded && cur + 1 < snapshot.size()) {
                select_row(snapshot[cur + 1].id);
                return cur + 1;
            }
            return std::nullopt;
        }
        if (kp->key == keys::left) {
            if (!has_cur) return std::nullopt;
            auto& row = snapshot[cur];
            if (row.expanded) {
                expanded_.erase(row.id);
                refresh();
                return cur;
            }
            for (size_t i = cur; i-- > 0; ) {
                if (snapshot[i].depth < row.depth) {
                    select_row(snapshot[i].id);
                    return i;
                }
            }
            return std::nullopt;
        }
        if (kp->key == keys::f2) {
            if (!has_cur) return std::nullopt;
            begin_rename(snapshot[cur].id);
            return cur;
        }
        if (kp->key == keys::space && has_cur && snapshot[cur].checked) {
            toggle_check(snapshot[cur].id);
            return cur;
        }
        if (kp->key == keys::enter || kp->key == keys::space) {
            if (!has_cur) return std::nullopt;
            if (kp->key == keys::enter && double_click_activates) {
                select_row(snapshot[cur].id);
                activate(snapshot[cur].id);
            } else {
                flip_open(snapshot[cur]);
                on_row_clicked(cur, snapshot[cur]);
            }
            return cur;
        }
        return std::nullopt;
    }

private:
    // Keys while renaming: Enter commits, Escape cancels, the rest edit the text. Every key
    // stays in the editor (the container keeps them, see vb.tree).
    void rename_key(const KeyPress& kp) {
        auto& e = rename_->second.text;
        if (kp.key == keys::enter) commit_rename();
        else if (kp.key == keys::escape) cancel_rename();
        else if (auto after = text_detail::common_edit_key(e, kp)) {
            e = *after;
            show_rename();
        }
    }

    // Puts the editor's state into its row alone (a keystroke changes one row).
    void show_rename() {
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].id != rename_->first) continue;
            auto r = rows[i];
            r.rename = rename_->second;
            rows.set(i, r);
        }
    }

    void select_row(TreeNodeId id) {
        set_current(id);
        selection.set({id});
        populate_detail(id);
        refresh();
    }

    static constexpr size_t expand_search_budget = 4096;

    std::optional<TreeNodeId> revealed_;

    std::optional<std::size_t> row_of(TreeNodeId id) const {
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].id == id) return i;
        return std::nullopt;
    }

    // `id` and every node above it, root first (empty: not found within the budget).
    std::vector<TreeNodeId> path_to(TreeNodeId id) const {
        if (source_.parent) return path_up(id, root_ids());
        std::set<TreeNodeId> seen;
        size_t budget = expand_search_budget;
        for (size_t i = 0; i < source_.root_count() && budget > 0; ++i)
            if (auto p = path_below(source_.root_at(i), id, seen, budget); !p.empty()) return p;
        return {};
    }

    std::set<TreeNodeId> root_ids() const {
        std::set<TreeNodeId> ids;
        for (size_t i = 0, n = source_.root_count(); i < n; ++i) ids.insert(source_.root_at(i));
        return ids;
    }

    // From the root down to `id`; empty when what is reached going up is not one of `roots`, or on a cycle.
    std::vector<TreeNodeId> path_up(TreeNodeId id, const std::set<TreeNodeId>& roots) const {
        std::vector<TreeNodeId> path{id};
        std::set<TreeNodeId> seen{id};
        for (auto up = source_.parent(id); up; up = source_.parent(*up)) {
            if (!seen.insert(*up).second) return {};
            path.push_back(*up);
        }
        std::ranges::reverse(path);
        return roots.contains(path.front()) ? path : std::vector<TreeNodeId>{};
    }

    std::vector<TreeNodeId> path_below(TreeNodeId node, TreeNodeId id, std::set<TreeNodeId>& seen,
                                       size_t& budget) const {
        if (node == id) return {node};
        if (budget == 0 || !seen.insert(node).second) return {};
        --budget;
        if (!source_.has_children(node)) return {};
        for (size_t i = 0; i < source_.child_count(node) && budget > 0; ++i)
            if (auto p = path_below(source_.child_at(node, i), id, seen, budget); !p.empty()) {
                p.insert(p.begin(), node);
                return p;
            }
        return {};
    }

    void set_current(TreeNodeId id) {
        setting_current_ = true;
        selected.set(id);
        setting_current_ = false;
    }

    void toggle(TreeNodeId id) {
        auto s = selection.get();
        if (std::erase(s, id) == 0) s.push_back(id);
        selection.set(in_row_order(std::move(s)));
    }

    // The rows from the anchor (the last plain or Ctrl click) to `to`, both included; `to`
    // becomes the current node.
    void select_range(size_t to) {
        if (to >= rows.size()) return;
        size_t from = anchor_.value_or(to);
        if (from >= rows.size()) from = to;
        std::vector<TreeNodeId> s;
        for (size_t i = std::min(from, to); i <= std::max(from, to); ++i) s.push_back(rows[i].id);
        selection.set(std::move(s));
        set_current(rows[to].id);
    }

    // `ids` sorted as the rows show them (ids not shown keep their place at the end).
    std::vector<TreeNodeId> in_row_order(std::vector<TreeNodeId> ids) const {
        auto pos = [&](TreeNodeId id) {
            for (size_t i = 0; i < rows.size(); ++i)
                if (rows[i].id == id) return i;
            return rows.size();
        };
        std::ranges::stable_sort(ids, {}, pos);
        return ids;
    }

    void populate_detail(TreeNodeId id) {
        TreeDetail d;
        d.label = source_.label(id);
        d.attributes = source_.attributes ? source_.attributes(id)
                                           : std::vector<std::pair<std::string, std::string>>{};
        detail.set(d);
    }

    TreeSource source_;
    std::set<TreeNodeId> expanded_;
    std::optional<size_t> anchor_;   // the row a Shift-click or Shift+arrow range starts from
    std::optional<std::pair<TreeNodeId, TreeRename>> rename_;
    bool setting_current_ = false;
    Connection follow_;
    Connection follow_filter_;
    Connection follow_fuzzy_;
    void show_fuzzy_button() { fuzzy_button_shown.set(filter_fuzzy.get() || !filter.get().value.empty()); }
    Connection follow_fuzzy_button_;
};

#if __cpp_impl_reflection

namespace tree_detail {

// Matches std::optional<X> where X is a reflectable class (excluding std::string, which is
// itself a class type but must be treated as a plain value, not something to recurse into).
template <typename T>
struct IsOptionalOfClass : std::false_type {};
template <typename X>
struct IsOptionalOfClass<std::optional<X>>
    : std::bool_constant<std::is_class_v<X> && !std::is_same_v<X, std::string>> {};

// std::vector is itself a class type, so it must be excluded explicitly from the
// "directly-nested class member" branch below -- otherwise it would be misclassified as an
// always-present child slot and recursed into via reflection on its (implementation-defined)
// internal layout, instead of being skipped per the documented container-of-children non-goal.
template <typename T>
struct IsVector : std::false_type {};
template <typename X>
struct IsVector<std::vector<X>> : std::true_type {};

// Recursively classifies every member of X: a pointer/std::optional to a reflectable class is
// a child slot (descend only if non-null); a directly-nested reflectable class member is always
// a child slot; everything else (int, string, enum, bool, ...) becomes an attribute, never a
// tree row. std::vector<...> members (including vector-of-reflectable-class -- the documented
// v1 non-goal) match none of these branches and are silently skipped.
//
// Node identity is a monotonically-increasing counter (`next_id`), NOT the object's address.
// Addresses collide whenever a nested-class member sits at offset 0 of its parent -- in a
// standard-layout struct, `&outer == &outer.inner` when `inner` is the first member -- which
// would make the parent and that child share one cache slot and silently drop whichever entry
// lost the race to `cache.emplace()`. A fresh id assigned at the start of each call, threaded
// through the recursion, has no such collision no matter how members are laid out.
//
// `entry` is built up as a LOCAL value and inserted into `cache` only once, at the very end --
// never held as a reference across the recursive calls below. cache[id] / cache.emplace(...)
// can rehash std::unordered_map and invalidate references to every other element; taking a
// reference up front and using it after a nested populate_struct_tree_cache() call (which also
// inserts into the same cache) would be a dangling-reference bug.
//
// No cycle detection (documented v1 non-goal): a self-referential structure recurses until a
// real leaf or the stack overflows.
template <typename X, typename Cache>
TreeNodeId populate_struct_tree_cache(X& obj, std::string_view label, Cache& cache,
                                       TreeNodeId& next_id) {
    TreeNodeId id = next_id++;

    typename Cache::mapped_type entry;
    entry.label = std::string(label);

    static constexpr auto members = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^X, std::meta::access_context::unchecked()));

    template for (constexpr auto m : members) {
        auto member_name = std::meta::identifier_of(m);
        auto& member = obj.[:m:];
        using M = std::remove_cvref_t<decltype(member)>;

        if constexpr (std::is_pointer_v<M> && std::is_class_v<std::remove_pointer_t<M>>
                      && !std::is_same_v<std::remove_pointer_t<M>, std::string>) {
            if (member != nullptr) {
                entry.children.push_back(
                    populate_struct_tree_cache(*member, member_name, cache, next_id));
            }
        } else if constexpr (IsOptionalOfClass<M>::value) {
            if (member.has_value()) {
                entry.children.push_back(
                    populate_struct_tree_cache(*member, member_name, cache, next_id));
            }
        } else if constexpr (std::is_class_v<M> && !std::is_same_v<M, std::string>
                              && !IsVector<M>::value) {
            entry.children.push_back(
                populate_struct_tree_cache(member, member_name, cache, next_id));
        } else if constexpr (LeafType<M>) {
            entry.attributes.emplace_back(std::string(member_name), format_leaf_value(member));
        }
    }

    cache.emplace(id, std::move(entry));
    return id;
}

} // namespace tree_detail

template <typename T>
TreeSource wrap_struct_tree(T& root) {
    struct Entry {
        std::string label;
        std::vector<std::pair<std::string, std::string>> attributes;
        std::vector<TreeNodeId> children;
    };
    auto cache = std::make_shared<std::unordered_map<TreeNodeId, Entry>>();
    auto next_id = std::make_shared<TreeNodeId>(1);
    TreeNodeId root_id
        = tree_detail::populate_struct_tree_cache(root, std::meta::identifier_of(^^T), *cache,
                                                   *next_id);

    TreeSource src;
    src.root_count = [] { return size_t{1}; };
    src.root_at = [root_id](size_t) { return root_id; };
    src.label = [cache](TreeNodeId id) { return cache->at(id).label; };
    src.has_children = [cache](TreeNodeId id) { return !cache->at(id).children.empty(); };
    src.child_count = [cache](TreeNodeId id) { return cache->at(id).children.size(); };
    src.child_at = [cache](TreeNodeId id, size_t i) { return cache->at(id).children[i]; };
    src.attributes = [cache](TreeNodeId id) { return cache->at(id).attributes; };
    return src;
}

#endif // __cpp_impl_reflection

} // namespace prism::ui
