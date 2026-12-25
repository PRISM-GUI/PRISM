#pragma once

#include <prism/render/draw_list.hpp>
#include <prism/ui/tone.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prism::ui {
using namespace prism::render;


struct TextMeasurer;
struct Clipboard;
struct UrlOpener;

// How many wire colours a theme names, by wire slot. Matches nodes::wire_slots (a test keeps the
// two equal) without ui including nodes.
inline constexpr std::size_t node_wire_slots = 6;

// `t` is the weight of `b` in [0, 1]: mix(a, b, 0) is a, mix(a, b, 1) is b. Every channel mix,
// alpha included, rounded to nearest.
inline Color mix(Color a, Color b, float t) {
    auto channel = [t](std::uint8_t from, std::uint8_t to) {
        return static_cast<std::uint8_t>(float(from) + (float(to) - float(from)) * t + 0.5f);
    };
    return Color::rgba(channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b), channel(a.a, b.a));
}

// A theme's fill for whatever is "on": the two ends are equal in the classic themes, so they draw
// solid. The type lives in the draw list (a backend reads it), and `ui::Gradient` is the name the
// theme and the widget code use.
using Gradient = render::Gradient;

struct Theme {
    // Surface backgrounds (widget fill)
    Color surface         = Color::rgba(45, 45, 55);
    Color surface_hover   = Color::rgba(55, 55, 68);
    Color surface_active  = Color::rgba(65, 65, 78);
    // An ordinary (not primary) button. The modern themes set it apart from the fields' surface
    // and draw it without a border, so a button never reads as a text box.
    Color button          = surface;
    Color button_hover    = surface_hover;
    Color button_active   = surface_active;

    // Primary accent (buttons)
    Color primary         = Color::rgba(40, 105, 180);
    Color primary_hover   = Color::rgba(50, 120, 200);
    Color primary_active  = Color::rgba(30, 90, 160);
    Color primary_outline = Color::rgba(60, 140, 220);

    // Accent (slider thumbs, checked checkboxes — purer blue)
    Color accent          = Color::rgba(0, 140, 200);
    Color accent_hover    = Color::rgba(0, 160, 220);
    Color accent_active   = Color::rgba(0, 120, 180);

    // Text
    Color text            = Color::rgba(220, 220, 220);
    Color text_muted      = Color::rgba(180, 180, 190);
    Color text_placeholder= Color::rgba(120, 120, 130);
    Color text_on_primary = Color::rgba(240, 240, 240);

    // A terminal's 16 colors by SGR number: 0-7 normal, 8-15 bright (black red green yellow blue
    // magenta cyan white). Each reads on `surface`.
    std::array<Color, 16> terminal = {
        Color::rgba(128, 128, 140), Color::rgba(240, 100, 100), Color::rgba(110, 210, 120), Color::rgba(230, 200, 90),
        Color::rgba(110, 150, 250), Color::rgba(210, 120, 230), Color::rgba(90, 210, 220),  Color::rgba(230, 230, 230),
        Color::rgba(150, 150, 165), Color::rgba(255, 130, 130), Color::rgba(140, 235, 150), Color::rgba(250, 225, 120),
        Color::rgba(140, 180, 255), Color::rgba(235, 150, 250), Color::rgba(120, 235, 245), Color::rgba(255, 255, 255)};

    // Borders & outlines
    Color border          = Color::rgba(90, 90, 105);
    Color border_hover    = Color::rgba(120, 120, 135);
    Color focus_ring      = Color::rgba(80, 160, 240);

    // Track (slider, scrollbar track backgrounds)
    Color track           = Color::rgba(60, 60, 70);
    Color track_hover     = Color::rgba(70, 70, 82);

    // Scrollbar thumb
    Color scrollbar_thumb = Color::rgba(120, 120, 130, 160);

    // Split-pane divider
    Color divider        = Color::rgba(90, 90, 100, 160);
    Color divider_hover   = Color::rgba(130, 130, 145, 200);

    // Text cursor
    Color cursor          = Color::rgba(220, 220, 240);
    Color text_selection  = Color::rgba(60, 100, 180, 140);
    Color text_match      = Color::rgba(230, 170, 50, 90);   // highlighted ranges (search hits)
    Color text_inserted   = Color::rgba(80, 200, 120, 70);   // a review's added ranges
    Color text_deleted    = Color::rgba(230, 90, 90, 70);    // a review's removed ranges

    // Documents (text/look.hpp): links, code, and the syntax colors a highlighter's spans take.
    Color link            = Color::rgba(110, 170, 255);
    Color code_bg         = Color::rgba(36, 36, 46);
    Color syntax_keyword  = Color::rgba(198, 120, 221);
    Color syntax_type     = Color::rgba(229, 192, 123);
    Color syntax_string   = Color::rgba(152, 195, 121);
    Color syntax_number   = Color::rgba(209, 154, 102);
    Color syntax_comment  = Color::rgba(140, 146, 158);
    Color syntax_preprocessor = Color::rgba(224, 108, 117);
    Color syntax_function = Color::rgba(97, 175, 239);
    Color syntax_property = Color::rgba(112, 196, 190);
    Color current_line    = Color::rgba(255, 255, 255, 14);   // a code editor's caret line
    Color gutter          = Color::rgba(255, 255, 255, 9);    // its line numbers' column, over any surface

    // Dropdown popup
    Color popup_bg        = Color::rgba(50, 50, 62);
    Color popup_border    = Color::rgba(80, 80, 95);
    Color error           = Color::rgba(235, 90, 90);   // input that was refused, a diagnostic
    Color warning         = Color::rgba(230, 180, 70);  // a diagnostic's lesser kind
    Color info            = Color::rgba(90, 160, 235);  // a diagnostic's least kind
    Color breakpoint      = Color::rgba(226, 64, 64);   // a debugger's breakpoint dot in a gutter
    Color paused_line     = Color::rgba(230, 200, 60, 60);    // the line a debugger is stopped on
    Color lit_line        = Color::rgba(140, 110, 255, 56);   // lines an app lights (Document::set_lit_lines)
    Color line_note       = Color::rgba(130, 145, 170);       // a note after a line's text: an inline value
    Color line_added      = Color::rgba(80, 190, 110);  // a gutter's bar: lines new since the last commit
    Color line_modified   = Color::rgba(90, 160, 235);  // changed since
    Color line_deleted    = Color::rgba(235, 90, 90);   // where lines were removed
    Color popup_highlight = Color::rgba(60, 100, 180);
    Color scrim           = Color::rgba(0, 0, 0, 140);   // dims the window behind a modal dialog

    // Table
    Color table_row_even  = Color::rgba(30, 30, 50);
    Color table_row_odd   = Color::rgba(26, 26, 46);
    Color table_selected  = Color::rgba(50, 50, 120);
    Color table_header    = Color::rgba(42, 42, 74);
    Color table_divider   = Color::rgba(50, 50, 70);
    Color table_header_divider = Color::rgba(74, 74, 106);
    Color table_header_text    = Color::rgba(136, 136, 204);

    // Tabs
    Color tab_bar_bg      = Color::rgba(42, 42, 58);
    Color tab_active_bg   = Color::rgba(30, 30, 46);
    Color tab_text        = Color::rgba(140, 140, 160);
    Color tab_text_active = Color::rgba(220, 220, 240);
    Color tab_accent      = Color::rgba(124, 111, 255);

    // Window chrome
    Color chrome_bg       = Color::rgba(45, 45, 48);
    Color chrome_border   = Color::rgba(60, 60, 65);
    Color chrome_text     = Color::rgba(200, 200, 200);
    Color chrome_icon     = Color::rgba(180, 180, 180);
    Color chrome_close    = Color::rgba(196, 43, 28);

    // Canvas clear color
    Color canvas_bg       = Color::rgba(30, 30, 30);

    // Shape: the corner radius of boxes (buttons, fields, checkboxes, popups). 0 draws them
    // square, the classic look; the modern themes round them and draw sliders as pills.
    float corner_radius   = 0.f;

    // Between the children of a vstack/hstack; a vb.gap() between two takes its place there.
    float spacing         = 0.f;
    // Between a tab page's content and the edges of the page (the window's, for the main tabs).
    float page_margin     = 0.f;
    // The height of a one-line field (text, drop-down, spin box, check box...), and of a button.
    float field_h         = 30.f;
    float button_h        = 32.f;
    // Whether a label and an idle menu title sit on a surface box (classic) or on the page.
    bool idle_boxes       = true;
    // What a control that is primary or "on" is filled with.
    // Solid by default (both ends the member above), as the classic look paints them.
    Gradient primary_fill{primary, primary};   // a primary button, a progress bar, a filled slider track
    Gradient accent_fill{accent, accent};      // a checked box, a switch that is on, a selected segment

    // The node board (a graph of cards on a grid, src/app/node_board.cpp). A family is a kind of
    // node ("source", "math"): its colour tints the card's header and names it on the right.
    struct NodeFamily {
        std::string name;
        Color color;
        bool operator==(const NodeFamily&) const = default;
    };
    Color node_board_bg   = Color::rgba(14, 16, 22);
    Color node_grid       = Color::rgba(38, 42, 54);
    bool  node_grid_dots  = true;    // dots (the dark look) or lines (the light one)
    Color node_surface    = Color::rgba(25, 28, 38);
    Color node_border     = Color::rgba(42, 47, 61);
    Color node_border_selected = Color::rgba(58, 66, 88);
    Color node_glow       = Color::rgba(0, 140, 200, 89);   // accent at 35 %
    // By wire slot: waveform, number, boolean, integer, text, then the neutral one every app type shares.
    std::array<Color, node_wire_slots> node_wires{
        Color::rgba(78, 161, 255), Color::rgba(242, 163, 58), Color::rgba(95, 211, 141),
        Color::rgba(169, 139, 255), Color::rgba(238, 241, 247), Color::rgba(154, 161, 178)};
    Color node_probe_bg   = Color::rgba(31, 36, 51);
    Color node_probe_text = Color::rgba(207, 227, 255);
    std::vector<NodeFamily> node_families{   // the built-in ones; an app registers its own (set_family_color)
        {"source", Color::rgba(63, 208, 201)},
        {"filter", Color::rgba(169, 139, 255)},
        {"math", Color::rgba(242, 163, 58)},
        {"display", Color::rgba(95, 211, 141)}};
    Color node_family_default = Color::rgba(154, 161, 178);   // a family not in the table
    bool  dark = true;   // the dark look or the light one: picks an app family's colour (set_family_color)

    // Another number each time a widget tree takes a theme, at the same address: what keeps colours goes by it.
    unsigned taken = 0;

    // How text is measured; set by the widget tree from the backend. Null = monospace estimate.
    // Points at a backend-owned object: do not copy a Theme holding it beyond the backend's
    // lifetime. Set before the logic thread starts recording; read only on the logic thread.
    const TextMeasurer* measurer = nullptr;
    // Where copy/cut puts text; same ownership rules as measurer. Null = copy does nothing.
    const Clipboard* clipboard = nullptr;
    const UrlOpener* url_opener = nullptr;   // links open through it; null: they only count clicks

    [[nodiscard]] bool is_dark() const {   // light text on a dark surface
        const auto light = [](Color c) { return int{c.r} + c.g + c.b; };
        return light(surface) < light(text);
    }
};

// The colour a text of `tone` is drawn in.
inline Color tone_color(Tone tone, const Theme& t) {
    switch (tone) {
        case Tone::muted: return t.text_muted;
        case Tone::error: return t.error;
        case Tone::warning: return t.warning;
        case Tone::info: return t.info;
        case Tone::added: return t.line_added;
        case Tone::modified: return t.line_modified;
        case Tone::deleted: return t.line_deleted;
        case Tone::normal: break;
    }
    return t.text;
}

// The look PRISM shipped before the modern one, still what a plain Theme{} holds: square boxes,
// boxes behind labels, no page margin, no spacing between a stack's children, and solid fills.
inline Theme classic_dark_theme() { return {}; }

// Dark text on light surfaces; every text color keeps at least WCAG AA contrast (4.5:1) with
// what it is drawn on (tests/test_theme.cpp checks it).
inline Theme classic_light_theme() {
    Theme t;
    auto c = [](std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) { return Color::rgba(r, g, b, a); };
    t.surface = c(236, 237, 242);         t.surface_hover = c(226, 228, 235);   t.surface_active = c(214, 217, 226);
    t.button = t.surface;                 t.button_hover = t.surface_hover;     t.button_active = t.surface_active;
    t.link = c(0, 88, 190);               t.code_bg = c(224, 226, 233);
    t.syntax_keyword = c(150, 30, 150);   t.syntax_type = c(140, 90, 0);       t.syntax_string = c(40, 110, 40);
    t.syntax_number = c(160, 70, 0);      t.syntax_comment = c(95, 100, 110);  t.syntax_preprocessor = c(190, 20, 60);
    t.syntax_function = c(0, 90, 190);    t.syntax_property = c(0, 105, 110);
    t.current_line = c(0, 0, 0, 12);       t.gutter = c(0, 0, 0, 9);
    t.primary = c(30, 100, 190);          t.primary_hover = c(40, 112, 205);    t.primary_active = c(22, 86, 168);
    t.primary_outline = c(60, 130, 220);
    t.accent = c(47, 111, 222);           t.accent_hover = c(64, 128, 235);     t.accent_active = c(36, 92, 196);
    t.text = c(30, 30, 35);               t.text_muted = c(85, 85, 95);
    t.terminal = {c(40, 40, 45),    c(190, 30, 30),  c(20, 120, 40),  c(130, 95, 0),
                  c(30, 70, 200),   c(150, 40, 160), c(0, 110, 130),  c(115, 115, 125),
                  c(85, 85, 95),    c(210, 50, 50),  c(30, 140, 50),  c(150, 110, 0),
                  c(50, 90, 220),   c(170, 50, 180), c(0, 125, 145),  c(130, 130, 140)};
    t.text_placeholder = c(140, 140, 150); t.text_on_primary = c(255, 255, 255);
    t.border = c(190, 192, 200);          t.border_hover = c(160, 163, 173);    t.focus_ring = c(40, 120, 220);
    t.track = c(215, 217, 224);           t.track_hover = c(200, 203, 212);
    t.scrollbar_thumb = c(120, 120, 130, 140);
    t.divider = c(180, 182, 190, 180);    t.divider_hover = c(140, 143, 155, 220);
    t.cursor = c(30, 30, 40);             t.text_selection = c(60, 120, 220, 90); t.text_match = c(240, 180, 40, 110);
    t.text_inserted = c(60, 180, 100, 80); t.text_deleted = c(220, 70, 70, 80);
    t.popup_bg = c(252, 252, 254);        t.popup_border = c(190, 192, 200);
    t.error = c(200, 40, 40);
    t.warning = c(180, 120, 0);            t.info = c(30, 100, 190);
    t.line_added = c(40, 160, 80);         t.line_modified = c(30, 120, 210);     t.line_deleted = c(200, 40, 40);
    t.line_note = c(95, 110, 135);
    t.popup_highlight = c(30, 100, 190);  t.scrim = c(0, 0, 0, 90);
    t.table_row_even = c(255, 255, 255);  t.table_row_odd = c(246, 247, 250);   t.table_selected = c(205, 222, 250);
    t.table_header = c(232, 234, 240);    t.table_divider = c(225, 227, 233);
    t.table_header_divider = c(205, 208, 216); t.table_header_text = c(70, 80, 140);
    t.tab_bar_bg = c(232, 234, 240);      t.tab_active_bg = c(250, 250, 252);
    t.tab_text = c(100, 100, 115);        t.tab_text_active = c(25, 25, 35);    t.tab_accent = c(90, 80, 230);
    t.chrome_bg = c(232, 233, 238);       t.chrome_border = c(205, 207, 214);
    t.chrome_text = c(40, 40, 48);        t.chrome_icon = c(70, 70, 80);        t.chrome_close = c(196, 43, 28);
    t.canvas_bg = c(250, 250, 252);
    t.node_board_bg = c(245, 244, 240);   t.node_grid = c(235, 233, 227);      t.node_grid_dots = false;
    t.node_surface = c(255, 255, 255);    t.node_border = c(20, 22, 30, 31);
    t.node_border_selected = c(70, 76, 96); t.node_glow = c(47, 111, 222, 89);
    t.node_wires = {c(47, 111, 222), c(217, 130, 43), c(31, 122, 69),
                    c(122, 90, 248), c(36, 38, 43), c(94, 99, 110)};
    t.node_probe_bg = c(255, 255, 255);   t.node_probe_text = c(36, 38, 43);
    t.node_families = {{"source", c(26, 158, 143)},
                       {"filter", c(122, 90, 248)},
                       {"math", c(217, 130, 43)},
                       {"display", c(31, 122, 69)}};
    t.node_family_default = c(120, 126, 138);
    t.primary_fill = Gradient{t.primary, t.primary};
    t.accent_fill = Gradient{t.accent, t.accent};
    t.dark = false;
    return t;
}

// The modern look: rounded boxes, underlined tabs, labels on the page, a gap between a stack's
// children, a navy base and two gradient fills, teal-blue for primary actions and violet for the
// controls that are "on". Light and dark share the shapes.
inline Theme modern_dark_theme() {
    Theme t = classic_dark_theme();
    auto c = [](std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) { return Color::rgba(r, g, b, a); };
    t.corner_radius = 8.f;
    t.canvas_bg = c(24, 28, 47);
    t.surface = c(36, 41, 66);            t.surface_hover = c(44, 50, 80);      t.surface_active = c(52, 59, 92);
    t.primary = c(35, 128, 142);          t.primary_hover = c(40, 138, 153);    t.primary_active = c(32, 120, 134);
    t.primary_outline = c(88, 200, 210);
    t.accent = c(132, 98, 245);           t.accent_hover = c(150, 120, 252);    t.accent_active = c(112, 80, 225);
    t.text = c(232, 235, 248);            t.text_muted = c(152, 160, 196);
    t.text_placeholder = c(112, 120, 156); t.text_on_primary = c(255, 255, 255);
    t.border = c(74, 82, 122);            t.border_hover = c(112, 122, 172);    t.focus_ring = c(150, 122, 255);
    t.track = c(70, 78, 116);             t.track_hover = c(84, 92, 134);
    t.popup_bg = c(34, 39, 63);           t.popup_border = c(74, 82, 122);      t.popup_highlight = c(118, 90, 226);
    t.tab_bar_bg = c(30, 34, 56);         t.tab_active_bg = c(40, 46, 74);
    t.tab_text = c(152, 160, 196);        t.tab_text_active = c(236, 238, 250); t.tab_accent = c(150, 122, 255);
    t.table_row_even = c(32, 37, 60);     t.table_row_odd = c(29, 33, 55);      t.table_selected = c(60, 58, 120);
    t.table_header = c(40, 46, 74);       t.table_header_text = c(160, 168, 220);
    t.button = c(52, 59, 92);             t.button_hover = c(62, 70, 108);      t.button_active = c(44, 50, 80);
    t.chrome_bg = c(24, 28, 47);          t.chrome_border = c(40, 46, 74);
    t.chrome_text = c(214, 218, 236);     t.chrome_icon = c(170, 178, 210);
    t.divider = c(44, 50, 80);            t.divider_hover = c(88, 200, 210);
    t.scrollbar_thumb = c(140, 150, 200, 110);
    t.text_selection = c(132, 98, 245, 90);
    t.code_bg = c(30, 34, 56);
    t.table_divider = c(40, 46, 74);      t.table_header_divider = c(60, 68, 104);
    t.spacing = 10.f;
    t.page_margin = 12.f;
    t.idle_boxes = false;
    t.primary_fill = Gradient{c(35, 128, 142), c(52, 114, 216)};
    t.accent_fill = Gradient{c(118, 90, 226), c(88, 58, 200)};
    return t;
}

inline Theme modern_light_theme() {
    Theme t = classic_light_theme();
    auto c = [](std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) { return Color::rgba(r, g, b, a); };
    t.corner_radius = 8.f;
    t.canvas_bg = c(243, 245, 251);
    t.surface = c(255, 255, 255);         t.surface_hover = c(240, 243, 251);   t.surface_active = c(228, 233, 246);
    t.primary = c(18, 128, 146);          t.primary_hover = c(24, 142, 160);    t.primary_active = c(14, 112, 128);
    t.primary_outline = c(40, 160, 175);
    t.accent = c(108, 76, 230);           t.accent_hover = c(124, 94, 240);     t.accent_active = c(92, 62, 210);
    t.text = c(26, 29, 48);               t.text_muted = c(86, 92, 122);
    t.text_placeholder = c(140, 146, 170); t.text_on_primary = c(255, 255, 255);
    t.border = c(206, 211, 230);          t.border_hover = c(168, 175, 206);    t.focus_ring = c(108, 76, 230);
    t.track = c(220, 224, 240);           t.track_hover = c(204, 210, 232);
    t.popup_bg = c(255, 255, 255);        t.popup_border = c(206, 211, 230);    t.popup_highlight = c(108, 76, 230);
    t.tab_bar_bg = c(234, 237, 247);      t.tab_active_bg = c(255, 255, 255);
    t.tab_text = c(96, 102, 132);         t.tab_text_active = c(26, 29, 48);    t.tab_accent = c(108, 76, 230);
    t.button = c(226, 231, 244);          t.button_hover = c(214, 220, 238);    t.button_active = c(202, 209, 232);
    t.chrome_bg = c(243, 245, 251);       t.chrome_border = c(214, 219, 234);
    t.chrome_text = c(26, 29, 48);        t.chrome_icon = c(70, 76, 104);
    t.divider = c(214, 219, 234);         t.divider_hover = c(40, 160, 175);
    t.scrollbar_thumb = c(90, 98, 130, 110);
    t.text_selection = c(108, 76, 230, 60);
    t.code_bg = c(236, 239, 247);
    t.table_divider = c(226, 230, 242);   t.table_header_divider = c(206, 211, 230);
    t.spacing = 10.f;
    t.page_margin = 12.f;
    t.idle_boxes = false;
    t.primary_fill = Gradient{c(18, 128, 146), c(37, 99, 235)};
    t.accent_fill = Gradient{c(118, 90, 226), c(84, 54, 196)};
    return t;
}

// Where a control `h` tall puts its line of 14 px text.
constexpr float control_text_top(float h) { return h / 2.f - 9.f; }

// `t` with tighter margins and gaps and lower controls, for a tool made of many panels
// (AppContext::set_compact). A look without margins (the classic ones) gets none.
inline Theme compact_spacing(Theme t) {
    t.spacing = std::min(t.spacing, 6.f);
    t.page_margin = std::min(t.page_margin, 6.f);
    t.field_h = std::min(t.field_h, 26.f);
    t.button_h = std::min(t.button_h, 26.f);
    return t;
}

// What PRISM draws with: the modern dark look. dark_theme() and light_theme() follow the system's
// light or dark mode; classic_dark_theme() and classic_light_theme() keep the look before it.
inline Theme default_theme() { return modern_dark_theme(); }

inline Theme dark_theme() { return modern_dark_theme(); }

inline Theme light_theme() { return modern_light_theme(); }

// An app's own family, in the colour it has on the dark look and on the light one. Registered by
// name, once, whatever the theme: a theme switch keeps it. A family named here wins over the
// theme's table. Safe to call from any thread.
void set_family_color(std::string name, Color dark, Color light);

// A family's colour: the registered ones first, then the theme's table, then the colour given to
// families neither names.
Color node_family_color(const Theme& t, std::string_view family);

} // namespace prism::ui
