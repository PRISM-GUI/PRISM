#include <prism/terminal/terminal.hpp>

#include "box_drawing.hpp"
#include "find_box.hpp"

#include <prism/app/model_app.hpp>
#include <prism/app/view_builder.hpp>
#include <prism/core/utf8.hpp>
#include <prism/delegates/text_delegates.hpp>
#include <prism/io/pty.hpp>
#include <prism/ui/clipboard.hpp>
#include <prism/ui/shortcut.hpp>
#include <prism/ui/url_opener.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace prism::term {
namespace {

using namespace core;
using namespace input;
using render::Color;
using render::FontRole;
using render::FontStyle;
using MouseAction = Emulator::MouseAction;
using Button = Emulator::MouseButton;

constexpr std::size_t most_waiting = 1 << 20;

// The bytes fed and not read yet, and that the program behind them ended.
class Inbox {
public:
    struct Taken {
        std::string bytes;
        std::optional<int> exit;
    };
    void add(std::string_view bytes) {
        std::lock_guard lock{mutex_};
        waiting_ += bytes;
    }
    void wait_for_room() {
        std::unique_lock lock{mutex_};
        // simplify: a second at most, so that a terminal nobody shows, or an app that ended, blocks no
        // thread for good; the output then piles up, a read per second.
        room_.wait_for(lock, std::chrono::seconds(1), [&] { return waiting_.size() < most_waiting; });
    }
    void add_exit(int code) {
        std::lock_guard lock{mutex_};
        exit_ = code;
    }
    void forget_exit() {
        std::lock_guard lock{mutex_};
        exit_.reset();
    }
    [[nodiscard]] Taken take() {
        Taken taken;
        {
            std::lock_guard lock{mutex_};
            taken.bytes.swap(waiting_);
            taken.exit = std::exchange(exit_, std::nullopt);
        }
        room_.notify_all();
        return taken;
    }

private:
    std::mutex mutex_;
    std::condition_variable room_;
    std::string waiting_;
    std::optional<int> exit_;
};

// A cell's size, and where cells are, on whole pixels so that backgrounds and lines join.
struct Grid {
    float cell_width = 8.f, cell_height = 16.f, padding = 0.f;
    bool operator==(const Grid&) const = default;

    [[nodiscard]] Rect cells(int row, int column, int count) const {
        const float left = std::round(padding + cell_width * static_cast<float>(column));
        const float right = std::round(padding + cell_width * static_cast<float>(column + count));
        return {Point{X{left}, Y{padding + cell_height * static_cast<float>(row)}}, Size{Width{right - left}, Height{cell_height}}};
    }
    [[nodiscard]] GridSize fitting(Size extent) const {
        const auto count = [&](float space, float cell) {
            return static_cast<std::uint16_t>(std::clamp((space - 2.f * padding) / cell, 1.f, 1000.f));
        };
        return {count(extent.w.raw(), cell_width), count(extent.h.raw(), cell_height)};
    }
};

// Option on a Mac, AltGr on Windows: how many keyboards type { [ and |. X11 and Wayland tell AltGr
// apart from Alt, so there Alt always makes a command of the key.
bool alt_types_it([[maybe_unused]] const KeyPress& k) {
#if defined(__APPLE__) || defined(_WIN32)
    const bool character = k.key >= 0x20 && k.key < 0x4000'0000 && k.key != 0x7f;
    return character && (k.mods & mods::alt) != 0 && ui::shortcut_detail::alt_types(k.mods);
#else
    return false;
#endif
}

Grid measured(const ui::Theme& theme, const TerminalOptions& options) {
    constexpr std::string_view sample = "MMMMMMMMMMMMMMMMMMMM";
    const FontStyle mono{FontRole::Mono};
    return {ui::text_width(theme.measurer, sample, options.font_size, mono) / static_cast<float>(sample.size()),
            std::ceil(ui::line_height(theme.measurer, options.font_size, mono)), options.padding};
}

Colors colors_of(const ui::Theme& theme) { return {theme.text, theme.surface, theme.terminal}; }

Button button_of(std::uint8_t b) {
    return b == buttons::left ? Button::left : b == buttons::middle ? Button::middle : b == buttons::right ? Button::right : Button::none;
}

Button button_held(std::uint32_t mask) {
    for (auto b : {buttons::left, buttons::middle, buttons::right})
        if (mask & (1u << (b - 1))) return button_of(b);
    return Button::none;
}

std::uint16_t kinds(std::uint16_t m) {   // without left and right, or Caps Lock
    std::uint16_t out = 0;
    for (auto k : {mods::shift, mods::ctrl, mods::alt, mods::gui})
        if (m & k) out |= k;
    return out;
}

// Copy, paste and find: Ctrl+Shift and a letter, as Ctrl and the letter is the program's; Cmd on a Mac.
bool is_own_key(const KeyPress& k, std::int32_t letter) {
    const auto held = kinds(k.mods);
    return k.key == letter && (held == mods::gui || held == (mods::ctrl | mods::shift));
}

void draw_background(render::DrawList& dl, const Run& run, int row, const Grid& grid) {
    if (run.look.background) dl.filled_rect(grid.cells(row, run.column, run.columns), *run.look.background);
}

// Its code point if it is written in three bytes, as the box characters are; 0 for any other.
char32_t three_byte_character(std::string_view c) {
    const auto low = [&](std::size_t i) { return static_cast<char32_t>(static_cast<unsigned char>(c[i]) & 0x3Fu); };
    return c.size() == 3 ? (static_cast<char32_t>(static_cast<unsigned char>(c[0]) & 0x0Fu) << 12) | (low(1) << 6) | low(2) : 0;
}

struct Pen {
    render::DrawList& dl;
    const Grid& grid;
    const ui::TextMeasurer* measurer;
    float size;
};

template <typename F>
void each_character(std::string_view text, F&& f) {
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t next = core::utf8::next(text, at);
        f(text.substr(at, next - at));
        at = next;
    }
}

// Characters of one cell each. A font's bold letters may be wider than its regular ones, so text that
// would drift out of its cells is drawn a letter at a time.
void draw_letters(const Pen& pen, std::string_view text, int row, int column, const Look& look) {
    if (text.find_first_not_of(' ') == std::string_view::npos) return;
    const FontStyle font{FontRole::Mono, look.bold, look.italic};
    const auto put = [&](std::string_view s, int at) {
        const Point corner{X{pen.grid.padding + pen.grid.cell_width * static_cast<float>(at)}, pen.grid.cells(row, at, 1).origin.y};
        pen.dl.text(std::string{s}, corner, pen.size, look.text, 0.f, render::TextAnchor::TopLeft, font);
    };
    const float cells = pen.grid.cell_width * static_cast<float>(core::utf8::count(text));
    if (std::abs(ui::text_width(pen.measurer, text, pen.size, font) - cells) < 1.f) return put(text, column);
    each_character(text, [&](std::string_view c) {
        if (c != " ") put(c, column);
        ++column;
    });
}

void draw_text(const Pen& pen, const Run& run, int row) {
    const Rect cells = pen.grid.cells(row, run.column, run.columns);
    if (run.columns != static_cast<int>(core::utf8::count(run.text))) {   // a wide character, or one of several code points
        const FontStyle font{FontRole::Mono, run.look.bold, run.look.italic};
        pen.dl.text(run.text, cells.origin, pen.size, run.look.text, 0.f, render::TextAnchor::TopLeft, font);
    } else {
        std::string letters;
        int from = run.column, column = run.column;
        each_character(run.text, [&](std::string_view c) {
            const int here = column++;
            if (!draw_box_character(pen.dl, three_byte_character(c), pen.grid.cells(row, here, 1), run.look.text)) {
                letters += c;
                return;
            }
            draw_letters(pen, letters, row, from, run.look);
            letters.clear();
            from = column;
        });
        draw_letters(pen, letters, row, from, run.look);
    }
    const auto rule = [&](float share) {
        const Y y{std::round(cells.origin.y.raw() + share * pen.grid.cell_height)};
        pen.dl.filled_rect({Point{cells.origin.x, y}, Size{cells.extent.w, Height{1.f}}}, run.look.text);
    };
    if (run.look.underline) rule(0.9f);
    if (run.look.strike) rule(0.55f);
}

// simplify: a block lets its character show through rather than inverting it.
void draw_cursor(render::DrawList& dl, const Cursor& cursor, const Grid& grid, Color color, bool focused) {
    const Rect cell = grid.cells(cursor.row, cursor.column, 1);
    const float thin = std::max(1.f, std::round(grid.cell_width / 5.f));
    if (!focused || cursor.shape == CursorShape::hollow) return dl.rect_outline(cell, color, 1.f);
    switch (cursor.shape) {
        case CursorShape::bar: return dl.filled_rect({cell.origin, Size{Width{thin}, cell.extent.h}}, color);
        case CursorShape::underline:
            return dl.filled_rect({Point{cell.origin.x, Y{cell.origin.y.raw() + cell.extent.h.raw() - thin}}, Size{cell.extent.w, Height{thin}}}, color);
        default: color.a = 130; return dl.filled_rect(cell, color);
    }
}

constexpr auto blink_half = std::chrono::milliseconds(600);
constexpr int blink_halves = 40;   // then it stays: a window nobody types in is left asleep

// Counted from when the cursor last moved, so that it shows while typing.
struct Blink {
    std::optional<Cursor> cursor;   // none: no blinking one, or the keys go elsewhere
    std::chrono::steady_clock::time_point since{};

    // Whether it is in a half that shows it, and when that half ends.
    std::pair<bool, std::optional<std::chrono::steady_clock::time_point>> now(const std::optional<Cursor>& shown) {
        const auto time = std::chrono::steady_clock::now();
        if (shown != cursor) since = time;
        cursor = shown;
        const auto half = (time - since) / blink_half;
        if (!cursor || half >= blink_halves) return {true, std::nullopt};
        return {half % 2 == 0, since + (half + 1) * blink_half};
    }
};

} // namespace

struct Terminal::Shown {
    TerminalOptions options;
    Inbox inbox;
    std::mutex wake_mutex;   // guards the two below: feed() reads them from any thread
    std::function<void(std::function<void()>)> post;
    std::thread::id logic_thread;

    // The logic thread's.
    std::function<void(std::string_view)> on_input;
    std::function<void(GridSize)> on_resize;
    std::function<void()> on_bell;
    std::function<void(const std::string&)> on_copy;
    std::function<void(const std::string&)> on_risky_paste;
    std::function<bool(const std::string&)> on_link;
    std::function<void(int)> on_exit;
    bool gone = false;   // the Terminal is, but a window may still hold this until its next frame
    Running* running = nullptr;   // the program run here, which gets the input and the size
    SenderHub<> changed, focus_asked;
    const ui::Clipboard* clipboard = nullptr;   // the window's, known once drawn
    Grid grid;
    Colors colors;
    std::uint64_t scrolled_to = 0;   // the row the scroll state was last set to
    bool selecting = false;
    Blink blink;
    std::optional<FindBox> find;     // while the find bar is open
    ui::TextEdit last_query;         // what it had when it was closed
    bool bar_pressed = false;        // the button went down on it, so its release is no click below
    bool drop_paste = false;         // the window pastes on every Ctrl+V; a terminal's is a key
    Emulator emulator;

    Shown(TerminalOptions o, Terminal& owner)
        : options{std::move(o)}, emulator{{}, options.scrollback_lines, events_for(owner)} {}

    // `gone` first: a callback may destroy the owner with output left to read.
    EmulatorEvents events_for(Terminal& owner) {
        EmulatorEvents events;
        events.reply = [this](std::string_view bytes) { send(bytes); };
        events.title = [this, &owner](const std::string& t) { if (!gone) owner.title.set(t); };
        events.status = [this, &owner](const ProgramStatus& s) { if (!gone) owner.status.set(s); };
        events.bell = [this] { if (!gone && on_bell) on_bell(); };
        events.copy = [this](const std::string& text) {
            if (gone) return;
            if (clipboard) clipboard->set_text(text);
            if (on_copy) on_copy(text);
        };
        return events;
    }

    void send(std::string_view bytes);
    void read_inbox();
    void queue_turn(const std::shared_ptr<Shown>& self);

    // Typing shows the end of the output, where it lands.
    void type(std::string_view bytes) {
        if (bytes.empty()) return;
        emulator.clear_selection();
        emulator.scroll_to_end();
        send(bytes);
    }
    void copy_selection() {
        if (auto text = emulator.selected_text(); clipboard && !text.empty()) clipboard->set_text(std::move(text));
    }
    void open_find() {
        if (!find) find.emplace().query = last_query;
        const auto selected = emulator.selected_text();
        if (!selected.empty() && selected.size() <= 200 && !selected.contains('\n')) find->query.text = selected;
        find->query.anchor = 0;
        find->query.cursor = find->query.text.size();
        find->typing = true;
        emulator.find(find->query.text);
    }
    void close_find() {
        last_query = std::exchange(find, std::nullopt)->query;
        emulator.find({});
    }
    void edit_query(ui::TextEdit edited) {
        const bool changed_text = edited.text != find->query.text;
        find->query = std::move(edited);
        if (changed_text) emulator.find(find->query.text);
    }
    void find_key(const KeyPress& k) {
        if (k.key == keys::escape) return close_find();
        if (k.key == keys::up || (k.key == keys::enter && !(k.mods & mods::shift))) return emulator.find_older();
        if (k.key == keys::down || k.key == keys::enter) return emulator.find_newer();
        auto after = ui::text_detail::clipboard_key(find->query, k, clipboard, true);
        if (!after) after = ui::text_detail::common_edit_key(find->query, k);
        if (after) edit_query(std::move(*after));
    }
    void find_type(std::string_view text) { edit_query(ui::text_edit::insert(find->query, text.substr(0, text.find_first_of("\r\n")), 0)); }
    void find_press(FindBox::Part part, Point at) {
        using enum FindBox::Part;
        if (part == older) emulator.find_older();
        else if (part == newer) emulator.find_newer();
        else if (part == close) close_find();
        else if (part == query) {
            find->place_caret(at);
            find->typing = true;
        }
    }
    [[nodiscard]] FindBox::Part bar_part(Point at) const { return find ? find->part_at(at) : FindBox::Part::none; }

    void pasted(const std::string& text) {
        if (find && find->typing) return find_type(text);
        if (std::exchange(drop_paste, false)) return;
        if (on_risky_paste && emulator.paste_runs_lines(text)) return on_risky_paste(text);
        type(emulator.paste_bytes(text));
    }

    [[nodiscard]] bool is_app_key(const KeyPress& k) const {
        return ((k.mods & mods::gui) && !is_own_key(k, keys::f))
               || std::ranges::any_of(options.app_keys, [&](const KeyPress& a) { return a.key == k.key && kinds(a.mods) == kinds(k.mods); });
    }
    [[nodiscard]] std::string bytes_of(const KeyPress& k) const {
        return alt_types_it(k) ? std::string{} : emulator.key_bytes(k);   // typed, it comes as text
    }

    void key(const KeyPress& k) {
        drop_paste = false;
        if (is_own_key(k, keys::f) && !is_app_key(k)) return open_find();
        if (find && find->typing) return find_key(k);
        if (is_own_key(k, keys::c)) return copy_selection();
        if (is_own_key(k, keys::v) || is_app_key(k)) return;   // the window sends the Paste
        drop_paste = k.key == keys::v && mods::shortcut(k.mods);
        type(bytes_of(k));
    }

    // The emulator counts whole pixels per cell; a cell here is a fraction more.
    [[nodiscard]] Emulator::Pointer pointer(Point p) const {
        return {(p.x.raw() - grid.padding) * std::floor(grid.cell_width) / grid.cell_width, p.y.raw() - grid.padding};
    }
    [[nodiscard]] bool program_has_mouse(std::uint16_t held) const { return emulator.wants_mouse() && !(held & mods::shift); }

    void open_link(std::string link, const ui::Theme* theme) {
        if (on_link && on_link(link)) return;
        link.resize(link.find_last_not_of(".,;:)]}>'\"") + 1);   // what ends the sentence it is in
        const bool web = link.starts_with("https://") || link.starts_with("http://");
        if (web && theme && theme->url_opener) theme->url_opener->open(link);
    }
    void button(const MouseButton& b, const ui::Theme* theme) {
        if (!b.pressed && std::exchange(bar_pressed, false)) return;
        if (const auto part = bar_part(b.position); b.pressed && part != FindBox::Part::none) {
            bar_pressed = true;
            return b.button == buttons::left ? find_press(part, b.position) : void();
        }
        if (find && b.pressed) find->typing = false;
        const auto at = pointer(b.position);
        if (selecting && !b.pressed && b.button == buttons::left) {
            selecting = false;
            return emulator.select_release(at);
        }
        if (b.pressed && b.button == buttons::left && mods::shortcut(b.mods)) {
            const auto link = emulator.link_at(at);
            if (const auto target = link.empty() ? emulator.word_at(at) : link; !target.empty()) return open_link(target, theme);
        }
        if (program_has_mouse(b.mods))
            return send(emulator.mouse_bytes(b.pressed ? MouseAction::press : MouseAction::release, button_of(b.button), at, b.mods));
        if (!b.pressed || b.button != buttons::left) return;
        selecting = true;
        emulator.select_press(at, std::chrono::steady_clock::now());
    }
    // simplify: a drag past an edge scrolls as the pointer moves, not while it rests there.
    void move(const MouseMove& m) {
        const auto at = pointer(m.position);
        if (selecting) {
            const float bottom = grid.cell_height * static_cast<float>(emulator.size().rows);
            if (at.y < 0.f) emulator.scroll_by(-1);
            if (at.y > bottom) emulator.scroll_by(1);
            return emulator.select_drag(at);
        }
        if (bar_pressed || bar_part(m.position) != FindBox::Part::none) return;
        if (program_has_mouse(m.mods)) send(emulator.mouse_bytes(MouseAction::move, button_held(m.buttons), at, m.mods));
    }
    // A program's mouse gets the wheel, and a full-screen program that has none its arrow keys. The
    // scrollback is scrolled by the window, as any scroll area.
    void wheel(const MouseScroll& w) {
        const bool up = w.dy.raw() > 0.f;
        const int steps = std::max(1, static_cast<int>(std::abs(w.dy.raw())));
        if (w.dy.raw() == 0.f) return;
        if (program_has_mouse(w.mods)) {
            for (int i = 0; i < steps; ++i)
                send(emulator.mouse_bytes(MouseAction::press, up ? Button::wheel_up : Button::wheel_down, pointer(w.position), w.mods));
        } else if (emulator.full_screen()) {
            for (int i = 0; i < 3 * steps; ++i) send(emulator.key_bytes({up ? keys::up : keys::down, 0}));
        }
    }

    void handle(const InputEvent& ev, const ui::Theme* theme) {
        if (gone) return;
        if (auto* k = std::get_if<KeyPress>(&ev)) key(*k);
        else if (std::get_if<KeyRelease>(&ev)) drop_paste = false;
        else if (auto* t = std::get_if<TextInput>(&ev)) find && find->typing ? find_type(t->text) : type(t->text);
        else if (auto* p = std::get_if<Paste>(&ev)) pasted(p->text);
        else if (auto* b = std::get_if<MouseButton>(&ev)) button(*b, theme);
        else if (auto* m = std::get_if<MouseMove>(&ev)) move(*m);
        else if (auto* w = std::get_if<MouseScroll>(&ev)) wheel(*w);
    }

    void tell_size(GridSize size);

    void fit(Size extent, const ui::Theme& theme) {
        const Grid now = measured(theme, options);
        const GridSize size = now.fitting(extent);
        const bool resized = size != emulator.size();
        if (now != grid || resized) emulator.resize(size, now.cell_width, now.cell_height);
        grid = now;
        if (resized) tell_size(size);
        if (const Colors c = colors_of(theme); c != colors) emulator.set_colors(colors = c);
    }

    void tell_extent(ui::ScrollState& state) const {
        const auto at = emulator.scroll();
        state.viewport_h = Height{grid.cell_height * static_cast<float>(at.shown)};
        state.content_h = Height{grid.cell_height * static_cast<float>(at.total)};
    }

    // The window scrolls in pixels and the emulator in rows: what the window moved since the last
    // drawing goes to the emulator, then where that stands goes back.
    void follow_scroll(ui::ScrollState& state) {
        const auto row = [&] { return static_cast<std::int64_t>(std::round(state.offset_y.raw() / grid.cell_height)); };
        emulator.scroll_by(row() - static_cast<std::int64_t>(scrolled_to));
        const auto at = emulator.scroll();
        scrolled_to = at.offset;
        tell_extent(state);
        if (row() != static_cast<std::int64_t>(at.offset)) state.offset_y = DY{grid.cell_height * static_cast<float>(at.offset)};
        state.event_policy = emulator.full_screen() || emulator.wants_mouse() ? ui::ScrollEventPolicy::ConsumeAlways
                                                                              : ui::ScrollEventPolicy::BubbleAtBounds;
    }

    void draw(ui::WidgetNode& node) {
        static const ui::Theme fallback{};
        if (gone) return;
        const ui::Theme& theme = node.theme ? *node.theme : fallback;
        const Size extent = node.canvas_bounds.extent;
        node.draws.clear();
        if (extent.w.raw() <= 0.f || extent.h.raw() <= 0.f) return;   // not laid out yet
        clipboard = theme.clipboard;
        fit(extent, theme);
        auto& scroll = node.get_or_create<ui::ScrollState>();
        follow_scroll(scroll);
        (void)emulator.update();
        node.draws.filled_rect({Point{X{0}, Y{0}}, extent}, theme.surface);
        const Pen pen{node.draws, grid, theme.measurer, options.font_size};
        const auto& rows = emulator.rows();
        for (int y = 0; y < static_cast<int>(rows.size()); ++y) {
            const auto row = static_cast<std::size_t>(y);
            for (const auto& run : rows[row]) draw_background(node.draws, run, y, grid);
            for (const auto& found : emulator.found_cells())
                if (found.row == y)
                    node.draws.filled_rect(grid.cells(y, found.columns.first, found.columns.last - found.columns.first + 1),
                                           found.current ? theme.accent : theme.text_match);
            if (const auto& s = emulator.selected()[row])
                node.draws.filled_rect(grid.cells(y, s->first, s->last - s->first + 1), theme.text_selection);
            for (const auto& run : rows[row]) draw_text(pen, run, y);
        }
        const bool has_keys = node.visual_state.focused && !(find && find->typing);
        const auto& cursor = emulator.cursor();
        const auto [lit, until] = blink.now(cursor && cursor->blinking && has_keys ? cursor : std::nullopt);
        node.redraw_at = until;
        if (cursor && lit) draw_cursor(node.draws, *cursor, grid, theme.cursor, has_keys);
        if (find) find->draw(node.draws, extent, emulator.found(), theme);
        if (scroll.content_h.raw() > scroll.viewport_h.raw())
            node.inner_scroll = ui::WidgetNode::InnerScroll{{Point{X{grid.padding}, Y{grid.padding}},
                                                             Size{Width{extent.w.raw() - 2.f * grid.padding}, scroll.viewport_h}},
                                                            scroll.content_h, scroll.offset_y};
        else node.inner_scroll.reset();
    }

    // vb.canvas draws it; the terminal draws from Shown, which has the state.
    void canvas(render::DrawList&, Rect, const ui::WidgetNode&) {}

    void make_widget(ui::WidgetNode& wn, std::shared_ptr<Shown> self) {
        wn.focus_policy = ui::FocusPolicy::tab_and_click;
        wn.visual_state.cursor = ui::CursorShape::Text;
        wn.access = [] {
            ui::AccessInfo a;
            a.role = ui::Role::MultilineTextInput;
            return a;
        };
        wn.keeps_keys = [self](const KeyPress& k) { return !self->is_app_key(k); };
        // Ctrl and Alt keys are commands here: the letter some systems type besides is dropped.
        wn.key_is_command = [self](const KeyPress& k) { return k.key < 0x80 && !self->is_app_key(k) && !self->bytes_of(k).empty(); };
        // A view built anew shows where the terminal stands, not its top.
        auto& scroll = wn.get_or_create<ui::ScrollState>();
        scroll.offset_y = DY{grid.cell_height * static_cast<float>(scrolled_to)};
        tell_extent(scroll);   // the first layout keeps the offset within it
        wn.record = [self](ui::WidgetNode& node) { self->draw(node); };
        wn.wire = [self](ui::WidgetNode& node) {
            node.connections.push_back(node.on_input.connect([self, &node](const InputEvent& ev) {
                self->handle(ev, node.theme);
                if (self->selecting || !std::holds_alternative<MouseMove>(ev)) node.dirty = true;
            }));
        };
        wn.record(wn);
    }
};

// A program run here: one thread reads what it prints, one writes what it is sent, which waits when
// the program does not read. Neither ever holds up the window.
struct Terminal::Running {
    std::shared_ptr<Shown> shown;
    io::Pty pty;
    std::mutex mutex;
    std::condition_variable more;
    std::string to_write;
    bool stopping = false;
    std::thread reader, writer;

    Running(std::shared_ptr<Shown> s, io::Pty p) : shown{std::move(s)}, pty{std::move(p)} {
        reader = std::thread{[this] { read(); }};
        writer = std::thread{[this] { write(); }};
    }
    ~Running() {
        {
            std::lock_guard lock{mutex};
            stopping = true;
        }
        more.notify_all();
        pty.close();
        writer.join();
        reader.join();
    }

    void read() {
        std::vector<std::byte> chunk(64 * 1024);
        for (;;) {
            const auto got = pty.read_some(chunk);
            if (!got || *got == 0) break;
            shown->inbox.add({reinterpret_cast<const char*>(chunk.data()), *got});
            shown->queue_turn(shown);
            shown->inbox.wait_for_room();
        }
        while (!pty.exit_code()) {   // it closed its terminal first: rare, and soon over
            if (std::lock_guard lock{mutex}; stopping) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        shown->inbox.add_exit(*pty.exit_code());
        shown->queue_turn(shown);
    }
    void write() {
        std::unique_lock lock{mutex};
        for (;;) {
            more.wait(lock, [this] { return stopping || !to_write.empty(); });
            if (stopping) return;
            const std::string bytes = std::exchange(to_write, {});
            lock.unlock();
            if (!pty.write(io::as_bytes(bytes))) return;
            lock.lock();
        }
    }
    void send(std::string_view bytes) {
        {
            std::lock_guard lock{mutex};
            to_write += bytes;
        }
        more.notify_one();
    }
};

void Terminal::Shown::send(std::string_view bytes) {
    if (gone || bytes.empty()) return;
    if (running) running->send(bytes);
    else if (on_input) on_input(bytes);
}

void Terminal::Shown::tell_size(GridSize size) {
    if (running) running->pty.resize(size.columns, size.rows);
    else if (on_resize) on_resize(size);
}

void Terminal::Shown::read_inbox() {
    if (gone) return;
    const auto taken = inbox.take();
    if (!taken.bytes.empty()) emulator.write(taken.bytes);
    if (!taken.bytes.empty() || taken.exit) changed.emit();
    if (taken.exit && !gone && on_exit) on_exit(*taken.exit);
}

// Any thread: read_inbox() on the logic thread, once an app runs.
void Terminal::Shown::queue_turn(const std::shared_ptr<Shown>& self) {
    std::lock_guard lock{wake_mutex};
    if (post) post([weak = std::weak_ptr{self}] { if (auto s = weak.lock()) s->read_inbox(); });
}

namespace {
template <typename Hub>
auto subscribe(Hub& hub) {
    return [&hub](std::function<void()> fn) { return hub.connect(std::move(fn)); };
}
} // namespace

Terminal::Terminal(TerminalOptions options) : shown_{std::make_shared<Shown>(std::move(options), *this)} {}

Terminal::~Terminal() {
    stop();
    shown_->gone = true;
}

void Terminal::feed(std::string_view bytes) {
    if (bytes.empty()) return;
    shown_->inbox.add(bytes);   // before the turn that reads it is queued
    shown_->queue_turn(shown_);
    bool other_thread = false;
    {
        std::lock_guard lock{shown_->wake_mutex};
        other_thread = shown_->post && shown_->logic_thread != std::this_thread::get_id();
    }
    if (other_thread) shown_->inbox.wait_for_room();
}

std::expected<void, std::error_code> Terminal::run(const Program& program) {
    stop();
    const GridSize grid = size();
    auto environment = program.environment;
    environment.insert({{"TERM", "xterm-256color"}, {"COLORTERM", "truecolor"}});   // the program's own win
    auto pty = io::Pty::start({program.command, program.folder, std::move(environment), grid.columns, grid.rows});
    if (!pty) return std::unexpected(pty.error());
    running_ = std::make_unique<Running>(shown_, std::move(*pty));
    shown_->running = running_.get();
    return {};
}

void Terminal::stop() {
    shown_->running = nullptr;
    if (!running_) return;
    running_.reset();
    shown_->inbox.forget_exit();
}

void Terminal::on_exit(std::function<void(int)> ended) { shown_->on_exit = std::move(ended); }
bool Terminal::running() const { return running_ && !running_->pty.exit_code(); }
bool Terminal::busy() const { return running_ && running_->pty.busy(); }

void Terminal::read() {
    const auto kept = shown_;   // a callback may destroy this terminal
    kept->read_inbox();
}

void Terminal::attach(app::AppContext& ctx) {
    {
        std::lock_guard lock{shown_->wake_mutex};
        shown_->post = ctx.poster();
        shown_->logic_thread = std::this_thread::get_id();
    }
    read();   // fed before the app ran
}

void Terminal::on_input(std::function<void(std::string_view)> send) { shown_->on_input = std::move(send); }
void Terminal::on_resize(std::function<void(GridSize)> resized) { shown_->on_resize = std::move(resized); }
void Terminal::on_bell(std::function<void()> rang) { shown_->on_bell = std::move(rang); }
void Terminal::on_copy(std::function<void(const std::string&)> copied) { shown_->on_copy = std::move(copied); }
void Terminal::on_risky_paste(std::function<void(const std::string&)> ask) { shown_->on_risky_paste = std::move(ask); }
void Terminal::on_link(std::function<bool(const std::string&)> open) { shown_->on_link = std::move(open); }

GridSize Terminal::size() const { return shown_->emulator.size(); }
std::string Terminal::text() const { return shown_->emulator.text(); }
std::string Terminal::selected_text() const { return shown_->emulator.selected_text(); }

void Terminal::clear() {
    shown_->emulator.write("\x1b[H\x1b[2J\x1b[3J");
    shown_->changed.emit();
}

void Terminal::send(std::string_view bytes) { shown_->send(bytes); }
void Terminal::paste(std::string_view text) {
    shown_->type(shown_->emulator.paste_bytes(text));
    shown_->changed.emit();
}
void Terminal::set_app_keys(std::vector<input::KeyPress> keys) { shown_->options.app_keys = std::move(keys); }
void Terminal::focus() { shown_->focus_asked.emit(); }
void Terminal::open_find() {
    shown_->open_find();
    shown_->changed.emit();
    focus();
}

void Terminal::view(app::ViewBuilder& vb) {
    auto& node = vb.canvas(*shown_).node_ref;
    node.on_change = subscribe(shown_->changed);
    node.on_focus_request = [shown = shown_](ui::FocusCallback focus) {
        return shown->focus_asked.connect([focus = std::move(focus)] { focus(ui::next_focus_ask()); });
    };
    node.build_widget = [self = shown_](ui::WidgetNode& wn) { self->make_widget(wn, self); };
}

} // namespace prism::term
