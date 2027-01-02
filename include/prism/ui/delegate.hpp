#pragma once

#include <prism/ui/mnemonic.hpp>
#include <prism/ui/shortcut.hpp>
#include <prism/ui/cursor.hpp>
#include <prism/ui/context.hpp>
// Kept for app/widget_tree.hpp, which names UrlOpener without including this header.
#include <prism/ui/url_opener.hpp>
#include <prism/ui/text_metrics.hpp>
#include <prism/ui/text_edit.hpp>
#include <prism/ui/access.hpp>
#include <prism/render/draw_list.hpp>
#include <prism/core/enum_names.hpp>
#include <prism/core/field.hpp>
#include <prism/core/visibility.hpp>
#include <prism/input/input_event.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <any>
#include <cmath>
#include <chrono>
#include <charconv>
#include <concepts>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace prism::ui {
using namespace prism::core;
using namespace prism::render;
using namespace prism::input;

// The enum helpers live in core (enum_names.hpp). Named here as well so ui::enum_label and
// friends keep resolving, and so a file that pulls in both core and ui sees one entity, not two.
using core::ScopedEnum;
using core::enum_count;
using core::enum_from_index;
using core::enum_index;
using core::enum_label;

struct WidgetVisualState {
    bool hovered = false;
    bool pressed = false;
    bool focused = false;
    // The focus ring shows: the focus came from the keyboard (Tab), not from a click.
    bool focus_visible = false;
    CursorShape cursor = CursorShape::Default;
};

template <typename T>
concept Numeric = std::integral<T> || std::floating_point<T>;

template <typename T>
concept StringLike = requires(const T& t) {
    { t.data() } -> std::convertible_to<const char*>;
    { t.size() } -> std::convertible_to<std::size_t>;
};

// A string a field can be given new text in: an owned one (std::string). A borrowed view can be
// shown but never typed into -- assigning it a new string would leave it pointing at a dead one.
template <typename T>
concept EditableString = StringLike<T> && std::same_as<std::remove_cv_t<T>, std::string>;

// A plain value, edited where it is shown: a number, or a string that owns its text. Not a bool
// (a checkbox), an enum (a dropdown) or a sentinel (which has a widget of its own).
template <typename T>
concept PlainValue = (Numeric<T> && !std::same_as<std::remove_cv_t<T>, bool>) || EditableString<T>;

// click: focused by a click only, Tab passes it by (a node board, which takes Delete).
enum class FocusPolicy : uint8_t { none, tab_and_click, click };

// Layers, how the places are read. places: rectangles. corner: none, all lie in the top right corner. share: a point of 0..1 each
// way, the share of the room a layer leaves; both of these as big as what they hold asks.
enum class LayersAt : uint8_t { places, corner, share };
// Layers: the first child fills it, the others lie over it where layer_places says (a dock's
// floating cards). Board: the first child fills it, the others lie at their natural size where
// board_places says, unclamped and clipped to it (a node editor's cards).
enum class LayoutKind : uint8_t { Default, Row, Column, Spacer, Canvas, Scroll, VirtualList, Table, Tabs, Handle, Layers, Board, Flow };

// Auto: over the content, when it overflows. Always: its strip is kept free beside the content, which so
// never lies under it nor changes width when it comes. Never: none is drawn; the wheel and the keys scroll.
enum class ScrollBarPolicy : uint8_t { Auto, Always, Never };
enum class ScrollEventPolicy : uint8_t { ConsumeAlways, BubbleAtBounds };

// Sentinel: read-only label
template <StringLike T = std::string>
struct Label {
    T value{};
    bool heading = false;   // a title: larger and brighter, with no box behind it
    bool wrap = false;      // breaks into lines to fit its width, and grows as tall as they are
    bool flat = false;      // no box behind it: it sits on a surface that is already drawn
    bool operator==(const Label&) const = default;
};

// Concept: type wrapping a StringLike value (for editable text delegates)
template <typename T>
concept TextEditable = requires(const T& t) {
    { t.value } -> StringLike;
};

// Sentinel: single-line editable text field
template <StringLike T = std::string>
struct TextField {
    T value{};
    std::string placeholder{};
    size_t max_length = 0;
    bool operator==(const TextField&) const = default;
};

// Sentinel: masked text field (displays bullets instead of actual text)
template <StringLike T = std::string>
struct Password {
    T value{};
    std::string placeholder{};
    size_t max_length = 0;
    bool operator==(const Password&) const = default;
};

// A byte range [begin, end) of a text value.
struct TextRange {
    size_t begin = 0, end = 0;
    bool operator==(const TextRange&) const = default;
};

// Sentinel: multiline text editor with character wrapping
template <StringLike T = std::string>
struct TextArea {
    T value{};
    std::string placeholder{};
    size_t max_length = 0;   // 0 = unlimited
    size_t rows = 6;         // visible lines, determines widget height
    std::vector<TextRange> highlights{};   // e.g. search matches; drawn under the text
    bool read_only = false;   // selectable and copyable, but the user cannot change the text
    FontRole font = FontRole::Mono;   // Ui for prose (a dialog's message), Mono for code
    size_t max_rows = 0;      // above `rows`: it grows with its text up to this many lines
    bool operator==(const TextArea&) const = default;
};

// Per-character width of the no-measurer estimate (see text_width in ui/text_metrics.hpp).
// Widgets measure through Theme::measurer; this remains as a shorthand for tests.
inline Width char_width(float font_size) { return Width{0.6f * font_size}; }

// Ephemeral cursor state for text editing delegates
struct PRISM_SHARED_TYPE TextEditState {
    PRISM_SHARED_TYPE_TAG
    size_t cursor = 0;
    std::optional<size_t> anchor;   // selection start; empty when nothing is selected
    bool dragging = false;   // a mouse press started a selection drag
    EditHistory history;
    std::string preedit;          // input-method composition shown at the caret, not in the value
    std::size_t preedit_caret = 0;   // byte offset of the IME caret inside preedit
    DX scroll_offset{0};
    // Suggestions under a ComboBox: the highlighted one, and whether Escape or a pick closed the
    // list (an edit reopens it).
    std::size_t completion_index = 0;
    bool completion_closed = false;
    // A hash of the value this state last saw. A different value was set by the program: the
    // caret goes to its end, as typed there, not to an offset into text the field never showed.
    // Empty until the first edit.
    std::optional<std::size_t> seen_text;
    bool follows_end = false;   // no key or click has moved the caret yet: it stays after the text, whatever the program sets
};

// Ephemeral cursor state for multiline text editing
struct PRISM_SHARED_TYPE TextAreaEditState {
    PRISM_SHARED_TYPE_TAG
    size_t cursor = 0;
    std::optional<size_t> anchor;
    bool dragging = false;
    EditHistory history;
    std::string preedit;
    std::size_t preedit_caret = 0;
    DY scroll_y{0};
    // Where Up/Down aim, in pixels from the line start: kept across a run of Up/Down so a short
    // line on the way does not pull the caret left; any other input forgets it.
    std::optional<float> goal_x;
    std::size_t goal_cursor = 0;   // the caret goal_x was last used for: moved since, it is stale
    // At a soft wrap one offset is both the end of a line and the start of the next: true when
    // the caret means the end (it got there by End, or a click or Up/Down past a line's end).
    bool upstream = false;
    // For the scrollbar and the wheel (app::get_scroll_view), refreshed by each record().
    Height viewport_h{0};
    Height content_h{0};
    std::uint8_t show_ticks = 0;
    std::optional<std::size_t> seen_text;   // as TextEditState::seen_text
};

struct ScrollArea;

// Ephemeral scroll state (stored in WidgetNode::edit_state)
struct PRISM_SHARED_TYPE ScrollState {
    PRISM_SHARED_TYPE_TAG
    DY offset_y{0};
    DX offset_x{0};
    Height content_h{0};
    Width content_w{0};
    Height viewport_h{0};
    Width viewport_w{0};
    ScrollBarPolicy scrollbar = ScrollBarPolicy::Auto;
    ScrollEventPolicy event_policy = ScrollEventPolicy::BubbleAtBounds;
    uint8_t show_ticks = 0;
    std::optional<float> max_height;   // as tall as what it holds, up to this; unset: what it is given
    core::Field<ScrollArea>* area = nullptr;   // vb.scroll(field, fn): read at each layout, told each scroll
};

// Ephemeral split-pane state (stored in WidgetNode::edit_state on a Row/Column container)
struct PRISM_SHARED_TYPE SplitState {
    PRISM_SHARED_TYPE_TAG
    bool engaged = false;           // true once the user has dragged a handle at least once
    std::vector<float> pane_sizes;  // main-axis size per pane (excludes Handle thickness); valid when engaged
};

// The pane sizes of a split container, along its axis (vb.remember_split): kept in the app's
// settings so the panes reopen as the user left them.
struct SplitSizes {
    std::vector<float> value;
    bool operator==(const SplitSizes&) const = default;
};

// A scroll area's options and its position, which follows the user's scrolling and scrolls when set.
struct ScrollArea {
    ScrollBarPolicy scrollbar = ScrollBarPolicy::Auto;
    ScrollEventPolicy event_policy = ScrollEventPolicy::BubbleAtBounds;
    DY scroll_y{0};
    bool operator==(const ScrollArea&) const = default;
};

// Sentinel: dropdown with optional custom labels
// One entry of a menu or context menu. Plain data: the app changes an item (greys it out,
// ticks it) by setting the menu field again.
struct MenuItem {
    std::string text{};          // "&Save": Alt+S opens it, see ui/mnemonic.hpp
    Shortcut shortcut{};         // chooses the item from anywhere in the window, shown on its right
    // Drawn left of the text (render::load_image reads one from a file).
    std::shared_ptr<const Image> icon{};
    bool enabled = true;         // false: shown greyed, cannot be chosen
    std::optional<bool> checked{};   // set: a check item; choosing it flips the mark
    bool separator = false;      // a thin line between groups; the other fields are ignored
    std::vector<MenuItem> items{};   // a submenu: opens beside the item, which is not chosen itself
    bool operator==(const MenuItem&) const = default;
};

// A menu: a title that opens a popup list of items (see doc/design/menus-and-dialogs.md).
// `activations` bumps on every choice, so choosing the same item again still notifies.
// `chosen` is the top-level item; `chosen_path` goes down through submenus ({1, 0}: the first
// item of the second item's submenu).
struct Menu {
    std::string title;
    std::vector<MenuItem> items;
    std::optional<std::size_t> chosen{};
    std::vector<std::size_t> chosen_path{};
    std::uint64_t activations = 0;
    bool operator==(const Menu&) const = default;
};

// The highlighted item of each open panel: the popup, then each submenu open beside it.
struct PRISM_SHARED_TYPE MenuEditState {
    PRISM_SHARED_TYPE_TAG
    std::vector<std::size_t> path{0};
    bool opener_highlighted = false;   // the last panel's highlighted item has a submenu
    std::optional<Point> pointer{};    // where the last pointer move was
    std::vector<float> scroll{};       // of each open panel: one taller than the window scrolls
};

// A popup menu with no title, opened by a right click anywhere in the container it is
// declared in (vb.context_menu). It takes no layout space.
struct ContextMenu {
    std::vector<MenuItem> items;
    std::optional<std::size_t> chosen{};
    std::vector<std::size_t> chosen_path{};
    std::uint64_t activations = 0;
    std::uint64_t opened = 0;   // counts the times it opened (ui::on_open hears them)
    bool operator==(const ContextMenu&) const = default;
};

// A modal dialog: a card centered over a dimmed window. The app opens it by setting `open`;
// a button (click, or Enter on the highlighted one) closes it with `chosen` set, Escape closes
// it with no choice. Either way `activations` counts up. It takes no layout space.
struct Dialog {
    std::string title;
    std::string message;
    std::vector<std::string> buttons;
    bool open = false;
    std::optional<std::size_t> chosen{};
    std::uint64_t activations = 0;
    bool operator==(const Dialog&) const = default;
};

// A popup that holds widgets (doc/design/popup-content.md): `vb.popup(field, builder)` places
// the builder's widgets in it. The app opens and closes it with `open`; Escape, or a press
// outside a non-modal one, closes it. A modal one is centred and blocks the window behind it.
struct Popup {
    bool open = false;
    bool modal = true;
    Width min_width{320.f};   // the card's, narrowed to the window
    Height min_height{0.f};   // the card's: it then keeps its size while its content grows and shrinks below that
    bool near_top = false;    // of a modal one: a tenth of the window from the top, where its first line stays put
    bool operator==(const Popup&) const = default;
};

// show(dialog): opens it with no answer yet, keeping its title, message and buttons. show(popup):
// opens it, keeping whether it is modal. Escape or a button closes them.
inline void show(Field<Dialog>& dialog) {
    dialog.update([](Dialog& d) { d.open = true; d.chosen.reset(); });
}
inline void show(Field<Popup>& popup) {
    popup.update([](Popup& p) { p.open = true; });
}


template <ScopedEnum T>
struct Dropdown {
    T value{};
    std::vector<std::string> labels{};  // empty = use reflection
    bool operator==(const Dropdown&) const = default;
};

// A fixed choice among strings known only at run time (serial ports, recent files): a dropdown
// that, unlike ComboBox, takes nothing else. `selected` indexes `options`; none (or one past
// their end, once the app shortened them) is no choice, and `placeholder` shows.
struct Choice {
    std::vector<std::string> options{};
    std::optional<std::size_t> selected{};
    std::string placeholder{};
    bool operator==(const Choice&) const = default;

    // The chosen option, if there is one.
    [[nodiscard]] const std::string* chosen() const {
        return selected && *selected < options.size() ? &options[*selected] : nullptr;
    }

    // Replaces the options, keeping the chosen *text*: a list that gains, loses or reorders
    // entries keeps the same option chosen, or none once its text is gone. Assigning `options`
    // directly keeps the index instead, which is what a plain reload of the same names wants.
    Choice& set_options(std::vector<std::string> new_options) {
        auto keep = chosen() ? std::optional<std::string>(*chosen()) : std::nullopt;
        options = std::move(new_options);
        selected = keep ? index_of(*keep) : std::nullopt;
        return *this;
    }

private:
    [[nodiscard]] std::optional<std::size_t> index_of(const std::string& text) const {
        for (std::size_t i = 0; i < options.size(); ++i)
            if (options[i] == text) return i;
        return std::nullopt;
    }
};

// Ephemeral state for open dropdown popup
struct PRISM_SHARED_TYPE DropdownEditState {
    PRISM_SHARED_TYPE_TAG
    bool open = false;
    size_t highlighted = 0;
    Rect popup_rect{Point{X{0}, Y{0}}, Size{Width{0}, Height{0}}};
};

// A color as hue (degrees, [0, 360)), saturation and value ([0, 1]).
struct Hsv {
    float h = 0, s = 0, v = 0;
};

// Ephemeral state for an open color picker. `hsv` is the color being picked: it keeps a hue that
// the color itself has lost (black, greys). `square` is the saturation/value image, drawn for
// `square_hue`.
struct PRISM_SHARED_TYPE ColorEditState {
    PRISM_SHARED_TYPE_TAG
    enum class Drag { none, square, bar };
    bool open = false;
    Hsv hsv{};
    Drag drag = Drag::none;
    Rect popup_rect{Point{X{0}, Y{0}}, Size{Width{0}, Height{0}}};
    std::shared_ptr<const Image> square{};
    float square_hue = -1;
};

// Sentinel: tab bar — selected index only; tab names defined in view()
template <typename S = void>
struct TabBar {
    size_t selected = 0;
    std::vector<size_t> news{};   // tabs with a dot after their title: something there is not seen yet
    std::vector<size_t> busy{};   // tabs with a ring that turns, in the dot's place: something is at work there
    std::vector<std::string> says{};   // by tab, instead of its tooltip; shorter or empty: the tooltip
    // By title, a dot of that tone before it: what is going on there (working, waiting, done). By title, not
    // by place, so a mark stays on its tab as tabs are moved or closed. normal: no dot.
    std::vector<std::pair<std::string, Tone>> marks{};
    // By tab, what an app changes often without building the tabs again (a dock sets them from its layout):
    std::vector<std::string> titles{};   // instead of the title the tab was built with; empty: that one
    std::vector<std::string> icons{};    // a glyph before the title (the icon font's, as a tree row's); empty: none
    std::vector<Tone> tones{};           // the icon's colour, or the title's when it has none; normal: the usual
    bool operator==(const TabBar&) const = default;
};

template <typename S>
    requires (!std::is_void_v<S>)
struct TabBar<S> {
    size_t selected = 0;
    S pages{};
    // Only compare selected — pages contains non-copyable sub-components
    bool operator==(const TabBar& other) const { return selected == other.selected; }
};

// Ephemeral state for tab bar hover tracking and header hit regions
struct PRISM_SHARED_TYPE TabBarEditState {
    PRISM_SHARED_TYPE_TAG
    std::optional<size_t> hovered_tab;
    std::vector<std::pair<X, X>> header_x_ranges;
    // Closing tabs (vb.tabs with TabActions::close): which have a button, what it does, and where
    // each button was drawn (empty range: none).
    std::function<bool(size_t)> closable{};
    std::function<void(size_t)> close{};
    std::vector<std::pair<X, X>> close_x_ranges{};
    bool close_hovered = false;
    // Detaching (a dock's tab into a window of its own): a double click on a tab, or the button
    // drawn at the bar's right end for the tab shown.
    std::function<void(size_t)> detach{};
    std::pair<X, X> detach_x_range{};
    // Auto-hiding (a dock's tab onto a side bar): the button left of the detach one, for the tab shown.
    std::function<void(size_t)> auto_hide{};
    std::pair<X, X> auto_hide_x_range{};
    // More tabs than room: how far they are moved to the left, where their strip ends, and the two
    // arrows there. `kept_in_sight`: what the bar was when it last moved to show the selected tab.
    DX scroll{0};
    float max_scroll = 0.f;
    float tabs_w = 0.f;   // all the tabs side by side
    std::optional<X> strip_end{};
    std::pair<X, X> back_x_range{}, forward_x_range{};
    struct InSight { size_t selected; float room, tabs; bool operator==(const InSight&) const = default; };
    std::optional<InSight> kept_in_sight{};
    // A right press in the bar: the tab under it, none past the last one (its menu, see vb.tabs).
    std::function<void(std::optional<size_t>)> menu_tab{};
};

// Type-erased ephemeral widget state stored in WidgetNode::edit_state.
// Any default-constructible type can be stored; get_or_create<S>() provides
// typed access with lazy initialization.
// A state type must carry PRISM_SHARED_TYPE (core/visibility.hpp): libc++ compares type_info by
// address, and a client built with hidden symbols (the Python extension) would otherwise hold a
// private type_info and miss state libprism wrote.
using EditState = std::any;

// WidgetNode is defined in widget_tree.hpp; declared here so delegate
// signatures can take WidgetNode& without creating a circular include.
// The accessor below lets delegate bodies reach visual_state without
// needing the complete type in this header.
struct WidgetNode;

// Declared here, defined in widget_node.hpp (after WidgetNode is complete).
const WidgetVisualState& node_vs(const WidgetNode& n);
void set_node_cursor(WidgetNode& n, CursorShape c);   // the pointer's shape over the widget
Size node_allocated(const WidgetNode& n);
const Theme& node_theme(const WidgetNode& n);

namespace delegate_detail {
inline Rect make_rect(X x, Y y, Width w, Height h) {
    return {Point{x, y}, Size{w, h}};
}
inline Point make_point(X x, Y y) {
    return {x, y};
}
} // namespace delegate_detail

namespace delegate_detail {
inline constexpr Height default_widget_h{30.f};
inline constexpr Width default_widget_w{200.f};

inline Width widget_w(const WidgetNode& node) {
    auto sz = node_allocated(node);
    return sz.w.raw() > 0 ? sz.w : default_widget_w;
}
inline Height widget_h(const WidgetNode& node) {
    auto sz = node_allocated(node);
    return sz.h.raw() > 0 ? sz.h : default_widget_h;
}

// A box and its outline in the theme's shape: square at corner radius 0 (the classic look),
// rounded otherwise. The one place a widget's box shape is decided.
inline void fill_box(DrawList& dl, Rect r, Color c, float radius) {
    if (radius > 0.f) dl.rounded_rect(r, c, radius);
    else dl.filled_rect(r, c);
}
inline void outline_box(DrawList& dl, Rect r, Color c, float thickness, float radius) {
    if (radius > 0.f) dl.rounded_rect(r, c, radius, thickness);
    else dl.rect_outline(r, c, thickness);
}

// A theme's fill in the theme's shape: a solid gradient is a plain fill, so a theme that has no
// gradients draws exactly what it drew before.
inline void fill_gradient(DrawList& dl, Rect r, const Gradient& g, float radius) {
    if (g.solid()) return fill_box(dl, r, g.from, radius);
    dl.gradient_rect(r, g, radius);
}

// The fill a control shows: its theme gradient, or the flat colour a state asks for when the
// theme has no gradient (the classic looks). On a gradient, hover and press pull both ends
// toward that colour, so the control keeps its shape while the pointer is over it.
inline Gradient gradient_state(const Gradient& g, Color state, bool changed) {
    if (g.solid()) return Gradient{state, state};
    if (!changed) return g;
    return Gradient{render::mix_color(g.from, state, 0.5f), render::mix_color(g.to, state, 0.5f), g.axis};
}

// A text field's, a dropdown's or a popup's box: the fill and, in a rounded theme, a light border.
// A clear fill (read-only text) draws nothing at all.
inline void draw_field_box(DrawList& dl, Rect box, Color bg, const Theme& t, bool hovered) {
    if (bg.a == 0) return;
    fill_box(dl, box, bg, t.corner_radius);
    if (t.corner_radius > 0.f)
        outline_box(dl, Rect{Point{X{box.origin.x.raw() + 0.5f}, Y{box.origin.y.raw() + 0.5f}},
                             Size{Width{box.extent.w.raw() - 1.f}, Height{box.extent.h.raw() - 1.f}}},
                    hovered ? t.border_hover : t.border, 1.f, t.corner_radius);
}

// Shared surface/hover background fill used by the box-style delegates.
inline void fill_widget_bg(DrawList& dl, const WidgetNode& node, Height h) {
    auto& vs = node_vs(node);
    auto& t = node_theme(node);
    auto bg = vs.hovered ? t.surface_hover : t.surface;
    fill_box(dl, make_rect(X{0}, Y{0}, widget_w(node), h), bg, t.corner_radius);
}

// Behind something shown but not edited (a value, a group of radios): a box like a label's in
// a theme with idle boxes, else nothing -- the clear rect still gives the widget its size.
inline void fill_idle_bg(DrawList& dl, const WidgetNode& node, Height h) {
    if (node_theme(node).idle_boxes) return fill_widget_bg(dl, node, h);
    dl.filled_rect(make_rect(X{0}, Y{0}, widget_w(node), h), Color::rgba(0, 0, 0, 0));
}

// Inset inside the widget's own box on purpose: Leaf measurement sizes widgets from
// draws.bounding_box(), so a ring painted outside the box feeds back into layout and
// grows the widget on every publish (see commit 9d0e78c).
inline void draw_focus_ring(DrawList& dl, Width w, Height h, const Theme& t) {
    outline_box(dl, make_rect(X{1}, Y{1}, w - Width{2.f}, h - Height{2.f}), t.focus_ring, 2.0f, t.corner_radius);
}

// The framework's activation gesture: mouse press, or space/enter.
// A click activates on the release, over the widget that was pressed, as on every platform:
// sliding off before letting go cancels it, and a drag that starts on the widget is no click.
// The routing delivers that release while the widget still shows as pressed.
inline bool is_activation_event(const InputEvent& ev, const WidgetNode& node) {
    if (auto* mb = std::get_if<MouseButton>(&ev)) {
        if (mb->pressed || mb->button != buttons::left || !node_vs(node).pressed) return false;
        float x = mb->position.x.raw(), y = mb->position.y.raw();
        return x >= 0.f && y >= 0.f && x < widget_w(node).raw() && y < widget_h(node).raw();
    }
    if (auto* kp = std::get_if<KeyPress>(&ev))
        return (kp->key == keys::space || kp->key == keys::enter);
    return false;
}
} // namespace delegate_detail

// Primary template: default widget for any Field<T>.
// Renders a filled rect, ignores input.
template <typename T>
struct Widget {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;

    static void record(DrawList& dl, const Field<T>&, WidgetNode& node) {
        delegate_detail::fill_widget_bg(dl, node, delegate_detail::widget_h(node));
    }

    static void handle_input(Field<T>&, const InputEvent&, WidgetNode&) {}
};

/// True if Widget<T> has been specialized with record() and handle_input().
template <typename T>
concept is_widget_v = requires(DrawList& dl, const Field<T>& cf, Field<T>& f,
                                const InputEvent& ev, WidgetNode& node) {
    Widget<T>::record(dl, cf, node);
    Widget<T>::handle_input(f, ev, node);
};

// A plain number edits as a spin box over the whole range of its type, one step at a time. Its
// body is in delegates/form_delegates.hpp, where it shares the SpinBox delegate's code.
template <Numeric T>
struct Widget<T> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr Role access_role = Role::SpinButton;
    static void describe(const Field<T>& f, AccessInfo& a);
    static float intrinsic_width(const Field<T>& f, const WidgetNode& n);
    static void record(DrawList& dl, const Field<T>& f, WidgetNode& node);
    static void handle_input(Field<T>& f, const InputEvent& ev, WidgetNode& node);
};

// A plain string edits as a single-line text field with no placeholder. Its body is in
// delegates/text_delegates.hpp, where it runs the TextField editing core over the string.
template <EditableString T>
struct Widget<T> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr bool expand = true;   // fills its row, as a text field does
    static constexpr ExpandAxis expand_axis = ExpandAxis::Horizontal;
    static constexpr Role access_role = Role::TextInput;
    static void describe(const Field<T>& f, AccessInfo& a) {
        a.value = std::string(f.get().data(), f.get().size());
    }
    static void record(DrawList& dl, const Field<T>& f, WidgetNode& node);
    static void handle_input(Field<T>& f, const InputEvent& ev, WidgetNode& node);
};

namespace delegate_detail {
// A value drawn as text and nothing else: how a read-only plain number or string looks.
inline void draw_value_text(DrawList& dl, std::string_view text, WidgetNode& node, Color ink) {
    fill_idle_bg(dl, node, widget_h(node));
    dl.text(std::string(text), make_point(X{4}, Y{4}), 14, ink);
}

inline void draw_value_text(DrawList& dl, std::string_view text, WidgetNode& node) {
    draw_value_text(dl, text, node, node_theme(node).text);
}
} // namespace delegate_detail

// A string that cannot be typed into (a borrowed view): shown as its text, no input.
template <StringLike T>
    requires (!EditableString<T>)
struct Widget<T> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;
    static float intrinsic_width(const Field<T>& f, const WidgetNode& n) {
        return 8.f + text_width(node_theme(n).measurer, std::string_view(f.get().data(), f.get().size()), 14.f);
    }
    static constexpr Role access_role = Role::Label;
    static void describe(const Field<T>& f, AccessInfo& a) { a.value = std::string(f.get().data(), f.get().size()); }

    static void record(DrawList& dl, const Field<T>& field, WidgetNode& node) {
        delegate_detail::draw_value_text(dl, std::string_view(field.get().data(), field.get().size()), node,
                                         node_theme(node).text);
    }

    static void handle_input(Field<T>&, const InputEvent&, WidgetNode&) {}
};

// The text a plain value shows: a number as its digits, a string as it stands.
template <Numeric T>
std::string value_text(T v) { return std::to_string(v); }
template <StringLike T>
std::string value_text(const T& s) { return std::string(s.data(), s.size()); }

// A line of text with a tone, for a log: List<TonedText> in vb.list shows each row in the colour
// of its tone (Qt's foreground role). Read-only, like a plain string row.

struct TonedText {
    std::string text;
    Tone tone = Tone::normal;
    bool operator==(const TonedText&) const = default;
};

template <>
struct Widget<TonedText> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;
    static constexpr Role access_role = Role::Label;
    static void describe(const Field<TonedText>& f, AccessInfo& a) { a.value = f.get().text; }
    static float intrinsic_width(const Field<TonedText>& f, const WidgetNode& n) {
        return 8.f + text_width(node_theme(n).measurer, f.get().text, 14.f);
    }
    static void record(DrawList& dl, const Field<TonedText>& field, WidgetNode& node) {
        delegate_detail::draw_value_text(dl, field.get().text, node, tone_color(field.get().tone, node_theme(node)));
    }
    static void handle_input(Field<TonedText>&, const InputEvent&, WidgetNode&) {}
};

// Sentinel: checkbox with label
struct Checkbox {
    bool checked = false;
    std::string label;
    bool operator==(const Checkbox&) const = default;
};

// Shared checkbox box rendering for Widget<bool> and Widget<Checkbox>
enum class CheckMark : std::uint8_t { none, some, all };   // some: a dash, for a box standing for several

inline constexpr Height check_box_size{16.f};

inline void draw_check_box(DrawList& dl, X x, Y y, CheckMark mark,
                           const WidgetVisualState& vs, const Theme& t) {
    const Width box_w{check_box_size.raw()};
    const Height box_h{check_box_size};
    constexpr float border = 1.5f;

    if (mark != CheckMark::none) {
        auto fill = vs.pressed  ? t.accent_active
                  : vs.hovered  ? t.accent_hover
                  :               t.accent;
        delegate_detail::fill_gradient(dl, delegate_detail::make_rect(x, y, box_w, box_h),
                                       delegate_detail::gradient_state(t.accent_fill, fill, vs.pressed || vs.hovered),
                                       std::min(t.corner_radius, 4.f));
        if (mark == CheckMark::some)
            dl.rounded_rect(delegate_detail::make_rect(x + DX{4.f}, y + DY{7.f}, Width{8.f}, Height{2.f}), t.text_on_primary, 1.f);
        else
            dl.text("\xe2\x9c\x93", delegate_detail::make_point(x + DX{2.f}, y + DY{1.f}), 13, t.text_on_primary);
    } else {
        auto fill = vs.pressed  ? t.surface_active
                  : vs.hovered  ? t.surface_hover
                  :               t.surface;
        delegate_detail::fill_box(dl, delegate_detail::make_rect(x, y, box_w, box_h), fill, std::min(t.corner_radius, 4.f));
    }
    delegate_detail::outline_box(dl, delegate_detail::make_rect(x, y, box_w, box_h),
                                 vs.hovered ? t.border_hover : t.border, border, std::min(t.corner_radius, 4.f));
}
inline void draw_check_box(DrawList& dl, X x, Y y, bool checked, const WidgetVisualState& vs, const Theme& t) {
    draw_check_box(dl, x, y, checked ? CheckMark::all : CheckMark::none, vs, t);
}

inline constexpr float line_editor_pad = 4.f;

// How a box shows the text edited in it, kept beside the edit from one event to the next.
struct LineView {
    float scroll = 0.f;       // how far left the text was at the last click: a click moves the caret, not the text
    bool dragging = false;    // a press in the box is held
    std::string preedit{};    // an input method's text, not typed yet, and its own caret
    std::size_t preedit_caret = 0;
    bool operator==(const LineView&) const = default;
};

// How far the text is shifted left: what a click in the box adds to its x to find the text's. `from`, or as
// little away from it as shows the caret and leaves no room after the text.
inline float line_editor_scroll(const TextMeasurer* m, const TextEdit& e, float box_w, float size, float from = 0.f) {
    const float room = box_w - 2.f * line_editor_pad;
    const float caret = text_width(m, std::string_view{e.text}.substr(0, e.cursor), size);
    const float least = std::max(0.f, caret - room), most = std::max(0.f, text_width(m, e.text, size) - room);
    return std::max(least, std::min({from, caret, most}));
}

// The text's top in a box `box_h` tall, so a box drawing its text without an editor can match it.
inline float line_editor_text_y(float box_h, float size) { return (box_h - size) / 2 - 1.f; }

// A one-line text editor drawn over a table cell or a tree row: a field in `box`, the
// selection, the text and the caret; outlined in the error colour when the last commit was refused.
// The text is clipped to the box and shifted left, as far as the caret needs, to keep the caret in it.
// `composing`: an input method's text at the caret, not typed yet, with the method's own caret in it.
struct Composing {
    std::string_view text{};
    std::size_t caret = 0;
};
inline void draw_line_editor(DrawList& dl, const TextEdit& edited, bool rejected, Rect box, float size, const Theme& t,
                             Composing composing = {}, float scroll = 0.f) {
    TextEdit e = edited;
    const std::size_t begin = std::min(e.cursor, e.text.size());
    if (!composing.text.empty()) {
        e.text.insert(begin, composing.text);
        e.cursor = e.anchor = begin + std::min(composing.caret, composing.text.size());
    }
    std::string_view text = e.text;
    auto [lo, hi] = text_edit::selection(e);
    const float w = box.extent.w.raw(), h = box.extent.h.raw();
    auto x_at = [&](size_t i) { return text_width(t.measurer, text.substr(0, i), size); };
    const float x0 = line_editor_pad - line_editor_scroll(t.measurer, e, w, size, scroll);
    delegate_detail::fill_box(dl, box, t.surface, t.corner_radius);
    dl.clip_push(box.origin, box.extent);   // the origin moves to the box's corner
    if (lo != hi)
        dl.filled_rect(Rect{Point{X{x0 + x_at(lo)}, Y{3}}, Size{Width{x_at(hi) - x_at(lo)}, Height{h - 6.f}}}, t.text_selection);
    dl.text(std::string(text), Point{X{x0}, Y{line_editor_text_y(h, size)}}, size, t.text);
    if (!composing.text.empty())
        dl.filled_rect(Rect{Point{X{x0 + x_at(begin)}, Y{h - 4.f}},
                            Size{Width{x_at(begin + composing.text.size()) - x_at(begin)}, Height{1.f}}}, t.text);
    const float caret = x0 + x_at(e.cursor);
    dl.line(Point{X{caret}, Y{4}}, Point{X{caret}, Y{h - 4.f}}, t.text, 1.f);
    dl.clip_pop();
    delegate_detail::outline_box(dl, Rect{Point{X{box.origin.x.raw() + 0.5f}, Y{box.origin.y.raw() + 0.5f}}, Size{Width{w - 1}, Height{h - 1}}},
                                 rejected ? t.error : t.accent, 1.f, t.corner_radius);
}

inline void draw_line_editor(DrawList& dl, const TextEdit& edited, bool rejected, Rect box, float size, const Theme& t,
                             const LineView& view) {
    draw_line_editor(dl, edited, rejected, box, size, t, Composing{view.preedit, view.preedit_caret}, view.scroll);
}

template <>
struct Widget<Checkbox> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static float intrinsic_width(const Field<Checkbox>& f, const WidgetNode& n) {
        return 32.f + text_width(node_theme(n).measurer, f.get().label, 14.f) + 8.f;   // box, gap, label, margin
    }
    static constexpr Role access_role = Role::CheckBox;
    static void describe(const Field<Checkbox>& f, AccessInfo& a);
    static constexpr Height box_size = check_box_size;

    static void record(DrawList& dl, const Field<Checkbox>& field, WidgetNode& node);
    static void handle_input(Field<Checkbox>& field, const InputEvent& ev, WidgetNode& node);
};

// bool specialization: toggle widget
template <>
struct Widget<bool> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr Role access_role = Role::CheckBox;
    static void describe(const Field<bool>& f, AccessInfo& a) { a.checked = f.get(); }
    static float intrinsic_width(const Field<bool>&, const WidgetNode&) { return 32.f; }   // the box and 8 on each side

    static void record(DrawList& dl, const Field<bool>& field, WidgetNode& node);
    static void handle_input(Field<bool>& field, const InputEvent& ev, WidgetNode& node);
};

namespace delegate_detail {
// A label laid out in its widget's box: wrapped when asked; a heading is larger, brighter, and
// has no box behind it; a flat one draws no box either. One that does not wrap is cut. Defined in delegate.cpp.
void draw_label(DrawList& dl, WidgetNode& node, std::string_view text, float size,
                bool heading, bool wrap, bool flat);
// `text` as it is drawn in `room`: cut with an ellipsis when it is wider, the node's tooltip then its whole.
std::string cut_to(WidgetNode& node, std::string_view text, float room, float size);
}

template <StringLike T>
struct Widget<Label<T>> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;
    static constexpr float body_size = 14.f, heading_size = 17.f;
    static float size_of(const Label<T>& l) { return l.heading ? heading_size : body_size; }
    static float intrinsic_width(const Field<Label<T>>& f, const WidgetNode& n) {
        return 8.f + text_width(node_theme(n).measurer, std::string_view(f.get().value.data(), f.get().value.size()),
                                size_of(f.get()));
    }
    static GivesWay gives_way(const Field<Label<T>>& f) { return f.get().wrap ? GivesWay::Wraps : GivesWay::Cut; }
    static constexpr Role access_role = Role::Label;
    static void describe(const Field<Label<T>>& f, AccessInfo& a) {
        a.value = std::string(f.get().value.data(), f.get().value.size());
    }

    static void record(DrawList& dl, const Field<Label<T>>& field, WidgetNode& node) {
        const auto& l = field.get();
        delegate_detail::draw_label(dl, node, std::string_view(l.value.data(), l.value.size()), size_of(l),
                                    l.heading, l.wrap, l.flat);
    }

    static void handle_input(Field<Label<T>>&, const InputEvent&, WidgetNode&) {}
};

// An image shown on its own: a logo, a preview, a plot rendered elsewhere. Drawn in a box of
// `size` (none: the image's own size), scaled to fit it with its proportions kept, centred.
// render::load_image reads one from a file.
struct Picture {
    std::shared_ptr<const Image> image{};
    std::optional<Size> size{};
    std::string description{};   // what it shows, for assistive tech
    bool operator==(const Picture&) const = default;
};

template <>
struct Widget<Picture> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;
    static constexpr Role access_role = Role::Image;
    static void describe(const Field<Picture>& f, AccessInfo& a) { a.name = f.get().description; }

    static Size box(const Picture& p);
    static float intrinsic_width(const Field<Picture>& f, const WidgetNode&) { return box(f.get()).w.raw(); }

    // The image's rect inside `area`: as large as fits, proportions kept, centred.
    static Rect fitted(const Image& img, Size area);

    static void record(DrawList& dl, const Field<Picture>& field, WidgetNode& node);
    static void handle_input(Field<Picture>&, const InputEvent&, WidgetNode&) {}
};

// Text that opens `url` when clicked (or Enter while focused), in the user's browser through
// the backend's opener (Theme::url_opener). `click_count` counts the clicks either way: a link
// with no URL is the app's to act on, as a button is.
struct Link {
    std::string text;
    std::string url{};
    std::uint64_t click_count = 0;
    bool operator==(const Link&) const = default;
};

template <>
struct Widget<Link> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr float font_size = 14.f;
    static constexpr Role access_role = Role::Link;
    static void describe(const Field<Link>& f, AccessInfo& a) { a.name = f.get().text; }
    static float intrinsic_width(const Field<Link>& f, const WidgetNode& n) {
        return 8.f + text_width(node_theme(n).measurer, f.get().text, font_size);
    }

    static void record(DrawList& dl, const Field<Link>& field, WidgetNode& node);
    static void handle_input(Field<Link>& field, const InputEvent& ev, WidgetNode& node);
};

// A line to click, for a page of things to do: an icon, what it does, a note in muted text and its key on the right (Qt's
// command link). It lights up under the pointer. As wide as its room, up to a width that still reads as one line.
struct CommandLink {
    std::string text;
    std::string note{};
    std::string keys{};   // shown, not listened to: the menu or the button that has the shortcut does
    std::shared_ptr<const Image> icon{};
    std::string glyph{};   // of an icon font (Nerd Font), when there is no icon
    std::uint64_t click_count = 0;
    bool operator==(const CommandLink&) const = default;
};

template <>
struct Widget<CommandLink> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr bool expand = true;
    static constexpr ExpandAxis expand_axis = ExpandAxis::Horizontal;
    static constexpr float font_size = 14.f;
    static constexpr Height row_h{34};   // 2 of them between two rows
    static constexpr Width widest{560};
    static constexpr Role access_role = Role::Button;
    static void describe(const Field<CommandLink>& f, AccessInfo& a) {
        a.name = f.get().note.empty() ? f.get().text : f.get().text + ", " + f.get().note;
    }

    static void record(DrawList& dl, const Field<CommandLink>& field, WidgetNode& node);
    static void handle_input(Field<CommandLink>& field, const InputEvent& ev, WidgetNode& node);
};

// A small rounded label with a close button, one of a row of them: an attached file, a filter, a
// recipient. An optional thumbnail goes before the text (an attached picture). A click on it
// counts in click_count (open the file); its x, or Delete and Backspace with the focus, in
// close_count: the app then takes it away.
struct Chip {
    std::string text;
    std::shared_ptr<const Image> thumbnail{};
    bool closable = true;
    std::uint64_t click_count = 0;
    std::uint64_t close_count = 0;
    bool operator==(const Chip&) const = default;
};

struct PRISM_SHARED_TYPE ChipEditState {
    PRISM_SHARED_TYPE_TAG
    bool close_hovered = false;
};

template <>
struct Widget<Chip> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr float font_size = 13.f;
    static constexpr Height height{26};
    static constexpr float thumb_size = 20.f;   // the thumbnail, inside the chip's rounded end
    static constexpr float close_size = 16.f;   // the x's hover shade
    static constexpr float pad = 10.f, gap = 6.f;
    static constexpr float widest = 220.f;      // a long name is cut, not a chip across the row
    static constexpr Role access_role = Role::Button;
    static float intrinsic_width(const Field<Chip>& f, const WidgetNode& n);
    static GivesWay gives_way(const Field<Chip>&) { return GivesWay::Cut; }
    static void describe(const Field<Chip>& f, AccessInfo& a) { a.name = f.get().text; }
    // Where its x is, in its own coordinates: from its right edge.
    static bool on_close(const Chip& c, Width w, X x) {
        return c.closable && x.raw() >= w.raw() - pad / 2.f - close_size && x.raw() < w.raw();
    }
    static void record(DrawList& dl, const Field<Chip>& field, WidgetNode& node);
    static void handle_input(Field<Chip>& field, const InputEvent& ev, WidgetNode& node);
};

// The header of a section the user folds and unfolds (vb.section): an arrow and the title;
// a click, Enter or Space flips `open`. The section's content exists only while it is open.
struct Expander {
    std::string title;
    bool open = false;
    bool operator==(const Expander&) const = default;
};

template <>
struct Widget<Expander> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr float font_size = 14.f;
    static constexpr Height header_h{28};
    static constexpr Role access_role = Role::Button;
    static void describe(const Field<Expander>& f, AccessInfo& a);

    static void record(DrawList& dl, const Field<Expander>& field, WidgetNode& node);
    static void handle_input(Field<Expander>& field, const InputEvent& ev, WidgetNode& node);
};

enum class Orientation { Horizontal, Vertical };

// Sentinel: numeric slider with min/max/step bounds
template <Numeric T = double, Orientation O = Orientation::Horizontal>
struct Slider {
    T value{};
    T min = T{0};
    T max = T{1};
    T step = T{0};  // 0 = continuous
    // Set: drawn above the track, with the value and `unit` at its right end, printed to the
    // step's precision. simplify: a vertical slider draws no caption; add one when a layout needs it.
    std::string label{};
    std::string unit{};
    bool operator==(const Slider&) const = default;
};

namespace delegate_detail {
// As many decimals as the step has: 0.1 -> 1, 0.05 -> 2, 50 -> 0. A continuous float slider: 2.
template <Numeric T>
std::string slider_value_text(T value, T step, std::string_view unit) {
    std::string out;
    if constexpr (std::integral<T>) {
        char buf[48];
        const std::to_chars_result r = std::to_chars(buf, buf + sizeof buf, value);
        out.assign(buf, r.ptr);
    } else {
        // fmt, not std::to_chars: libstdc++'s floating-point to_chars drags in ~113 KiB of
        // power-of-ten tables plus the locale facets (~145 KiB), which the embedded builds cannot
        // afford, and fmt's float formatting is already in every build that shows a number.
        const int decimals = step == T{0} ? 2
                     : std::clamp(static_cast<int>(std::ceil(-std::log10(static_cast<double>(step)) - 1e-9)), 0, 6);
        out = fmt::format("{:.{}f}", static_cast<double>(value), decimals);
    }
    if (!unit.empty()) out.append(" ").append(unit);
    return out;
}

// A slider's measurements: the delegate's constants, and what record() draws from them (delegate.cpp).
inline constexpr float slider_widget_extent = 30.f;
inline constexpr float slider_track_thick = 6.f;
inline constexpr float slider_thumb_len = 12.f;
inline constexpr float slider_caption_h = 20.f;      // the label line above a horizontal track
inline constexpr float slider_caption_size = 13.f;

// Everything a slider's record() draws: the geometry it works out (which needs the widget's own
// type) and the text it prints (which needs the value's type), so drawing it is not template work.
struct SliderLook {
    bool vertical = false;
    float ratio = 0.f;         // where the thumb is, 0..1
    float track_len = 0.f;
    std::string label{};       // the caption above a horizontal track; empty when there is none
    std::string value_text{};  // the value, printed at its right end
};
void draw_slider(DrawList& dl, const SliderLook& look, const WidgetNode& node);
}

template <Numeric T, Orientation O>
struct Widget<Slider<T, O>> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr Role access_role = Role::Slider;
    static void describe(const Field<Slider<T, O>>& f, AccessInfo& a) {
        const auto& s = f.get();
        a.numeric_value = static_cast<double>(s.value);
        a.min_value = static_cast<double>(s.min);
        a.max_value = static_cast<double>(s.max);
        if (s.step != T{0}) a.step = static_cast<double>(s.step);
        a.name = s.label;
    }
    static constexpr bool vertical = (O == Orientation::Vertical);
    static constexpr bool expand = true;
    static constexpr ExpandAxis expand_axis = vertical ? ExpandAxis::Vertical : ExpandAxis::Horizontal;
    static constexpr float min_track_len = 200.f;
    static constexpr float track_thick = delegate_detail::slider_track_thick;
    static constexpr float thumb_len = delegate_detail::slider_thumb_len;
    static constexpr float widget_extent = delegate_detail::slider_widget_extent;
    static constexpr float caption_h = delegate_detail::slider_caption_h;
    static constexpr float caption_size = delegate_detail::slider_caption_size;

    static bool captioned(const Slider<T, O>& s) { return !vertical && !s.label.empty(); }

    static float track_len(const WidgetNode& node) {
        auto sz = node_allocated(node);
        float allocated = vertical ? sz.h.raw() : sz.w.raw();
        return allocated > 0 ? allocated : min_track_len;
    }

    static float ratio(const Slider<T, O>& s) {
        if (s.max == s.min) return 0.f;
        return static_cast<float>(s.value - s.min) / static_cast<float>(s.max - s.min);
    }

    static void record(DrawList& dl, const Field<Slider<T, O>>& field, WidgetNode& node) {
        const auto& s = field.get();
        delegate_detail::draw_slider(dl, {vertical, ratio(s), track_len(node), captioned(s) ? s.label : std::string{},
                                          delegate_detail::slider_value_text(s.value, s.step, s.unit)}, node);
    }

    static void apply_position(Field<Slider<T, O>>& field, float pos, const WidgetNode& node) {
        float tl = track_len(node);
        float t = vertical ? std::clamp(1.f - pos / tl, 0.f, 1.f)
                           : std::clamp(pos / tl, 0.f, 1.f);
        auto& s = field.get();
        T raw = static_cast<T>(s.min + t * (s.max - s.min));
        Slider<T, O> updated = s;
        if (s.step != T{0}) {
            T steps = static_cast<T>((raw - s.min + s.step / T{2}) / s.step);
            updated.value = std::clamp(static_cast<T>(s.min + steps * s.step), s.min, s.max);
        } else {
            updated.value = raw;
        }
        field.set(updated);
    }

    // One key press: the step, or a hundredth of the range when there is none (at least 1 for
    // an integer slider).
    static T key_step(const Slider<T, O>& s) {
        if (s.step != T{0}) return s.step;
        T hundredth = static_cast<T>((s.max - s.min) / T{100});
        if constexpr (std::is_integral_v<T>) return std::max(hundredth, T{1});
        return hundredth;
    }

    // Arrows move a step (up and right raise the value), Page Up/Down ten steps, Home/End the ends.
    static void handle_key(Field<Slider<T, O>>& field, int32_t key) {
        auto s = field.get();
        const T step = key_step(s);
        // Compared before adding, so an unsigned or a near-limit value cannot wrap around.
        auto up = [&](T n) { return s.max - s.value < n ? s.max : static_cast<T>(s.value + n); };
        auto down = [&](T n) { return s.value - s.min < n ? s.min : static_cast<T>(s.value - n); };
        switch (key) {
        case keys::right: case keys::up: s.value = up(step); break;
        case keys::left: case keys::down: s.value = down(step); break;
        case keys::page_up: s.value = up(static_cast<T>(T{10} * step)); break;
        case keys::page_down: s.value = down(static_cast<T>(T{10} * step)); break;
        case keys::home: s.value = s.min; break;
        case keys::end: s.value = s.max; break;
        default: return;
        }
        field.set(s);
    }

    static void handle_input(Field<Slider<T, O>>& field, const InputEvent& ev, WidgetNode& node) {
        if (auto* kp = std::get_if<KeyPress>(&ev)) return handle_key(field, kp->key);
        auto extract = [](auto& e) { return vertical ? e.position.y.raw() : e.position.x.raw(); };
        if (auto* mb = std::get_if<MouseButton>(&ev); mb && mb->pressed)
            apply_position(field, extract(*mb), node);
        if (auto* mm = std::get_if<MouseMove>(&ev); mm && node_vs(node).pressed)
            apply_position(field, extract(*mm), node);
    }
};

// Sentinel: clickable button with text label
struct Button {
    std::string text;
    uint64_t click_count = 0;
    // Drawn 16 pt square left of the text (render/image_decoder.hpp loads one from a file). An
    // icon-only button has empty text: give it a tooltip so it still has a name.
    std::shared_ptr<const Image> icon{};
    bool primary = true;   // false: a quieter button beside the main one (a dialog's Cancel)
    Shortcut shortcut{};   // presses it from anywhere in the window, shown after the text
    std::optional<bool> checked{};   // set: a toggle, each click flips it; drawn pressed while true
    // Without a box until the pointer is on it, and no wider than it needs: one of a row of small tools. Not primary.
    bool flat = false;
    bool operator==(const Button&) const = default;
};

template <>
struct Widget<Button> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr float icon_size = 16.f;
    static constexpr float icon_gap = 6.f;   // between the icon and the text
    static float intrinsic_width(const Field<Button>& f, const WidgetNode& n);
    static GivesWay gives_way(const Field<Button>&) { return GivesWay::Cut; }
    static constexpr float shortcut_gap = 12.f;   // between the text and the shortcut
    static constexpr Role access_role = Role::Button;
    static void describe(const Field<Button>& f, AccessInfo& a);

    static void record(DrawList& dl, const Field<Button>& field, WidgetNode& node);

    static ShortcutMatch try_shortcut(Field<Button>& field, Shortcut pressed, WidgetNode&);

    // A click: counted, and a toggle flips.
    static void press(Field<Button>& field);

    static void handle_input(Field<Button>& field, const InputEvent& ev, WidgetNode& node);
};

template <StringLike T>
struct Widget<TextField<T>> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr bool expand = true;   // fills its row
    static constexpr ExpandAxis expand_axis = ExpandAxis::Horizontal;
    static constexpr Role access_role = Role::TextInput;
    static void describe(const Field<TextField<T>>& f, AccessInfo& a) {
        a.value = std::string(f.get().value.data(), f.get().value.size());
    }
    static constexpr Width padding_x{8.f};
    static constexpr Height padding_y{4.f};
    static constexpr float font_size = 14.f;
    static constexpr Width cursor_w{2.f};

    // Defined in widget_tree.hpp (after WidgetNode is complete).
    static const TextEditState& get_edit_state(const WidgetNode& node);
    static TextEditState& ensure_edit_state(WidgetNode& node);
    static void record(DrawList& dl, const Field<TextField<T>>& field, WidgetNode& node);
    static void handle_input(Field<TextField<T>>& field, const InputEvent& ev, WidgetNode& node);
    // With a key hook on the field (Python's on_key), it keeps the hooked keys: the page keys
    // would otherwise scroll its container before reaching it. Defined in text_delegates.hpp.
    static bool keeps_key(const Field<TextField<T>>& field, const KeyPress& kp);
};

// A text field with suggestions: typing filters `options` (case-insensitive), Down/Up move
// through them, Enter or a click takes one, Escape closes the list. The value is free text: it
// need not be one of the options (an editable combo box, as QComboBox::setEditable).
struct ComboBox {
    std::string value{};
    std::string placeholder{};
    size_t max_length = 0;
    std::vector<std::string> options{};
    bool operator==(const ComboBox&) const = default;
};

template <>
struct Widget<ComboBox> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr bool expand = true;
    static constexpr ExpandAxis expand_axis = ExpandAxis::Horizontal;
    static constexpr Role access_role = Role::ComboBox;
    static void describe(const Field<ComboBox>& f, AccessInfo& a) { a.value = f.get().value; }
    static void record(DrawList& dl, const Field<ComboBox>& field, WidgetNode& node);
    static void handle_input(Field<ComboBox>& field, const InputEvent& ev, WidgetNode& node);
};

template <StringLike T>
struct Widget<Password<T>> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr bool expand = true;
    static constexpr ExpandAxis expand_axis = ExpandAxis::Horizontal;
    static constexpr Role access_role = Role::PasswordInput;   // value deliberately never set
    static constexpr Width padding_x{8.f};
    static constexpr Height padding_y{4.f};
    static constexpr float font_size = 14.f;
    static constexpr Width cursor_w{2.f};

    static const TextEditState& get_edit_state(const WidgetNode& node);
    static TextEditState& ensure_edit_state(WidgetNode& node);
    static void record(DrawList& dl, const Field<Password<T>>& field, WidgetNode& node);
    static void handle_input(Field<Password<T>>& field, const InputEvent& ev, WidgetNode& node);
};

template <StringLike T>
struct Widget<TextArea<T>> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr bool expand = true;
    static constexpr ExpandAxis expand_axis = ExpandAxis::Horizontal;
    static constexpr Role access_role = Role::MultilineTextInput;
    static void describe(const Field<TextArea<T>>& f, AccessInfo& a) {
        a.value = std::string(f.get().value.data(), f.get().value.size());
    }
    static constexpr Width padding_x{8.f};
    static constexpr Height padding_y{4.f};
    static constexpr float font_size = 14.f;
    static constexpr Height line_height{font_size * 1.4f};
    static constexpr Width cursor_w{2.f};

    static const TextAreaEditState& get_edit_state(const WidgetNode& node);
    static TextAreaEditState& ensure_edit_state(WidgetNode& node);
    static void record(DrawList& dl, const Field<TextArea<T>>& field, WidgetNode& node);
    static bool keeps_key(const Field<TextArea<T>>& field, const KeyPress& kp);
    static void handle_input(Field<TextArea<T>>& field, const InputEvent& ev, WidgetNode& node);
};

// A Field<Color>: a swatch and its hex code; a click opens a saturation/value square and a hue
// bar. Defined in delegates/color_delegates.hpp.
template <>
struct Widget<Color> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr Role access_role = Role::Button;
    static float intrinsic_width(const Field<Color>&, const WidgetNode&) { return 110.f; }
    static void describe(const Field<Color>& f, AccessInfo& a);
    static void record(DrawList& dl, const Field<Color>& field, WidgetNode& node);
    static void handle_input(Field<Color>& field, const InputEvent& ev, WidgetNode& node);
};

// Ephemeral state for an open date picker: the month the calendar shows.
struct PRISM_SHARED_TYPE DateEditState {
    PRISM_SHARED_TYPE_TAG
    bool open = false;
    std::chrono::year_month shown{std::chrono::year{1970}, std::chrono::January};
    Rect popup_rect{Point{X{0}, Y{0}}, Size{Width{0}, Height{0}}};
};

// A Field<std::chrono::year_month_day>: the date as ISO text; a click opens a month calendar.
// Defined in delegates/date_delegates.hpp.
template <>
struct Widget<std::chrono::year_month_day> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr Role access_role = Role::Button;
    static float intrinsic_width(const Field<std::chrono::year_month_day>&, const WidgetNode&) { return 130.f; }
    static void describe(const Field<std::chrono::year_month_day>& f, AccessInfo& a);
    static void record(DrawList& dl, const Field<std::chrono::year_month_day>& field, WidgetNode& node);
    static void handle_input(Field<std::chrono::year_month_day>& field, const InputEvent& ev, WidgetNode& node);
};

// A time of day, to the minute (hour 0-23, minute 0-59).
struct TimeOfDay {
    int hour = 0;
    int minute = 0;
    bool operator==(const TimeOfDay&) const = default;
};

// Ephemeral state of a time field: the part the keys act on, and a first digit typed into it
// that a second one may complete.
struct PRISM_SHARED_TYPE TimeEditState {
    PRISM_SHARED_TYPE_TAG
    enum class Part { hour, minute };
    Part part = Part::hour;
    std::optional<int> pending{};
};

// A Field<TimeOfDay>: "HH:MM". A click picks the hour or the minutes; Up/Down or the wheel step
// that part, Left/Right switch, digits type it. Defined in delegates/time_delegates.hpp.
template <>
struct Widget<TimeOfDay> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr Role access_role = Role::SpinButton;
    static float intrinsic_width(const Field<TimeOfDay>&, const WidgetNode&) { return 80.f; }
    static void describe(const Field<TimeOfDay>& f, AccessInfo& a);
    static void record(DrawList& dl, const Field<TimeOfDay>& field, WidgetNode& node);
    static void handle_input(Field<TimeOfDay>& field, const InputEvent& ev, WidgetNode& node);
};

// ScopedEnum delegate -- declared here, defined in widget_tree.hpp
template <ScopedEnum T>
    requires (!TextEditable<T>)
struct Widget<T> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr Role access_role = Role::ComboBox;

    static float intrinsic_width(const Field<T>& f, const WidgetNode& n);   // its longest option's, within limits
    static GivesWay gives_way(const Field<T>&) { return GivesWay::Cut; }
    static void record(DrawList& dl, const Field<T>& field, WidgetNode& node);
    static void handle_input(Field<T>& field, const InputEvent& ev, WidgetNode& node);
};

template <ScopedEnum T>
struct Widget<Dropdown<T>> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr Role access_role = Role::ComboBox;

    static float intrinsic_width(const Field<Dropdown<T>>& f, const WidgetNode& n);   // its longest option's, within limits
    static GivesWay gives_way(const Field<Dropdown<T>>&) { return GivesWay::Cut; }
    static void record(DrawList& dl, const Field<Dropdown<T>>& field, WidgetNode& node);
    static void handle_input(Field<Dropdown<T>>& field, const InputEvent& ev, WidgetNode& node);
};

template <>
struct Widget<Choice> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr Role access_role = Role::ComboBox;
    static void describe(const Field<Choice>& f, AccessInfo& a);
    static float intrinsic_width(const Field<Choice>& f, const WidgetNode& n);   // its longest option's, within limits
    static GivesWay gives_way(const Field<Choice>&) { return GivesWay::Cut; }
    static void record(DrawList& dl, const Field<Choice>& field, WidgetNode& node);
    static void handle_input(Field<Choice>& field, const InputEvent& ev, WidgetNode& node);
};

template <>
struct Widget<Menu> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr Role access_role = Role::Button;   // AccessKit's Menu roles come with the bridge
    static constexpr bool opens_menu = true;   // neighbouring menus form a menu bar
    static void describe(const Field<Menu>& f, AccessInfo& a) { a.name = menu_detail::parse_mnemonic(f.get().title).text; }
    static std::int32_t mnemonic_key(const Field<Menu>& f) { return menu_detail::mnemonic_key(f.get().title); }
    static float intrinsic_width(const Field<Menu>& f, const WidgetNode& n);
    static void record(DrawList& dl, const Field<Menu>& field, WidgetNode& node);
    static void handle_input(Field<Menu>& field, const InputEvent& ev, WidgetNode& node);
    static ShortcutMatch try_shortcut(Field<Menu>& f, Shortcut pressed, WidgetNode& n);
};

template <>
struct Widget<ContextMenu> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;
    static constexpr Role access_role = Role::Button;
    static constexpr bool context_menu = true;
    static constexpr bool popup_anchor = true;
    static void record(DrawList& dl, const Field<ContextMenu>& field, WidgetNode& node);
    static void handle_input(Field<ContextMenu>& field, const InputEvent& ev, WidgetNode& node);
    static ShortcutMatch try_shortcut(Field<ContextMenu>& f, Shortcut pressed, WidgetNode& n);
};

template <>
struct Widget<Popup> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;
    static constexpr Role access_role = Role::Dialog;
    static constexpr bool popup_anchor = true;
    static void record(DrawList& dl, const Field<Popup>& field, WidgetNode& node);
    static void handle_input(Field<Popup>& field, const InputEvent& ev, WidgetNode& node);
};

template <>
struct Widget<Dialog> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;
    static constexpr Role access_role = Role::Dialog;
    static constexpr bool popup_anchor = true;
    static void describe(const Field<Dialog>& f, AccessInfo& a) { a.name = f.get().title; }
    static void record(DrawList& dl, const Field<Dialog>& field, WidgetNode& node);
    static void handle_input(Field<Dialog>& field, const InputEvent& ev, WidgetNode& node);
};

template <>
struct Widget<TabBar<>> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::tab_and_click;
    static constexpr Role access_role = Role::TabList;

    static float intrinsic_width(const Field<TabBar<>>& field, const WidgetNode& node);   // room for every tab
    static void record(DrawList& dl, const Field<TabBar<>>& field, WidgetNode& node);
    static void handle_input(Field<TabBar<>>& field, const InputEvent& ev, WidgetNode& node);
};

} // namespace prism::ui
