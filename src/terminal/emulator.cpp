#include <prism/terminal/emulator.hpp>

#include <ghostty/vt.h>

#include <prism/core/utf8.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace prism::term {
namespace {

using render::Color;

GhosttyColorRgb to_ghostty(Color c) { return {c.r, c.g, c.b}; }
Color to_prism(GhosttyColorRgb c) { return Color::rgba(c.r, c.g, c.b); }

std::string_view view_of(GhosttyString s) { return {reinterpret_cast<const char*>(s.ptr), s.len}; }

// A C handle that its own function frees.
template <typename Handle, void (*Free)(Handle)>
struct Owned {
    Handle handle{};
    Owned() = default;
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;
    ~Owned() { Free(handle); }
};

void check(GhosttyResult result) {
    if (result != GHOSTTY_SUCCESS) throw std::runtime_error("terminal: the emulator could not start");
}

GhosttyKey letter_or_digit(std::int32_t key) {
    if (key >= 'a' && key <= 'z') return static_cast<GhosttyKey>(GHOSTTY_KEY_A + (key - 'a'));
    if (key >= '0' && key <= '9') return static_cast<GhosttyKey>(GHOSTTY_KEY_DIGIT_0 + (key - '0'));
    return GHOSTTY_KEY_UNIDENTIFIED;
}

GhosttyKey punctuation(std::int32_t key) {
    switch (key) {
        case '`': return GHOSTTY_KEY_BACKQUOTE;
        case '\\': return GHOSTTY_KEY_BACKSLASH;
        case '[': return GHOSTTY_KEY_BRACKET_LEFT;
        case ']': return GHOSTTY_KEY_BRACKET_RIGHT;
        case ',': return GHOSTTY_KEY_COMMA;
        case '=': return GHOSTTY_KEY_EQUAL;
        case '-': return GHOSTTY_KEY_MINUS;
        case '.': return GHOSTTY_KEY_PERIOD;
        case '\'': return GHOSTTY_KEY_QUOTE;
        case ';': return GHOSTTY_KEY_SEMICOLON;
        case '/': return GHOSTTY_KEY_SLASH;
        case input::keys::space: return GHOSTTY_KEY_SPACE;
        default: return GHOSTTY_KEY_UNIDENTIFIED;
    }
}

GhosttyKey named_key(std::int32_t key) {
    namespace k = input::keys;
    constexpr std::int32_t insert = 0x4000'0049;   // SDLK_INSERT
    if (key >= k::f1 && key <= k::f12) return static_cast<GhosttyKey>(GHOSTTY_KEY_F1 + (key - k::f1));
    switch (key) {
        case k::tab: return GHOSTTY_KEY_TAB;
        case k::enter: return GHOSTTY_KEY_ENTER;
        case k::backspace: return GHOSTTY_KEY_BACKSPACE;
        case k::delete_: return GHOSTTY_KEY_DELETE;
        case k::escape: return GHOSTTY_KEY_ESCAPE;
        case k::left: return GHOSTTY_KEY_ARROW_LEFT;
        case k::right: return GHOSTTY_KEY_ARROW_RIGHT;
        case k::up: return GHOSTTY_KEY_ARROW_UP;
        case k::down: return GHOSTTY_KEY_ARROW_DOWN;
        case k::home: return GHOSTTY_KEY_HOME;
        case k::end: return GHOSTTY_KEY_END;
        case k::page_up: return GHOSTTY_KEY_PAGE_UP;
        case k::page_down: return GHOSTTY_KEY_PAGE_DOWN;
        case insert: return GHOSTTY_KEY_INSERT;
        default: return GHOSTTY_KEY_UNIDENTIFIED;
    }
}

GhosttyMods to_ghostty_mods(std::uint16_t m) {
    namespace mods = input::mods;
    return static_cast<GhosttyMods>((m & mods::shift ? GHOSTTY_MODS_SHIFT : 0) | (m & mods::ctrl ? GHOSTTY_MODS_CTRL : 0)
                                    | (m & mods::alt ? GHOSTTY_MODS_ALT : 0) | (m & mods::gui ? GHOSTTY_MODS_SUPER : 0));
}

CursorShape shape_of(GhosttyCursorStyle style) {
    switch (style) {
        case GHOSTTY_CURSOR_STYLE_BAR: return CursorShape::bar;
        case GHOSTTY_CURSOR_STYLE_UNDERLINE: return CursorShape::underline;
        case GHOSTTY_CURSOR_STYLE_BLOCK_HOLLOW: return CursorShape::hollow;
        default: return CursorShape::block;
    }
}

ProgramStatus::State state_of(GhosttyProgramStatusState state) {
    using enum ProgramStatus::State;
    switch (state) {
        case GHOSTTY_PROGRAM_STATUS_STATE_IDLE: return idle;
        case GHOSTTY_PROGRAM_STATUS_STATE_WORKING: return working;
        case GHOSTTY_PROGRAM_STATUS_STATE_DONE: return done;
        case GHOSTTY_PROGRAM_STATUS_STATE_BLOCKED: return blocked;
        case GHOSTTY_PROGRAM_STATUS_STATE_ERROR: return error;
        default: return none;
    }
}

Color halfway(Color a, Color b) {
    const auto mix = [](std::uint8_t x, std::uint8_t y) { return static_cast<std::uint8_t>((x + y) / 2); };
    return Color::rgba(mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b));
}

} // namespace

struct Emulator::Engine {
    using Pointer = Emulator::Pointer;
    Owned<GhosttyTerminal, ghostty_terminal_free> terminal;
    Owned<GhosttyRenderState, ghostty_render_state_free> screen;
    Owned<GhosttyRenderStateRowIterator, ghostty_render_state_row_iterator_free> row;
    Owned<GhosttyRenderStateRowCells, ghostty_render_state_row_cells_free> cells;
    Owned<GhosttyKeyEncoder, ghostty_key_encoder_free> keys;
    Owned<GhosttyKeyEvent, ghostty_key_event_free> key;
    Owned<GhosttyMouseEncoder, ghostty_mouse_encoder_free> mouse;
    Owned<GhosttyMouseEvent, ghostty_mouse_event_free> mouse_event;
    Owned<GhosttySearch, ghostty_search_free> search;
    bool searching = false;
    GhosttySelectionGesture gesture{};   // freed with the terminal it selects in
    EmulatorEvents events;
    Colors colors;
    std::uint32_t cell_width = 1, cell_height = 1;

    Engine(GridSize size, std::size_t scrollback_lines, EmulatorEvents on) : events{std::move(on)} {
        check(ghostty_terminal_new(nullptr, &terminal.handle, size.columns, size.rows));
        check(ghostty_render_state_new(nullptr, &screen.handle));
        check(ghostty_render_state_row_iterator_new(nullptr, &row.handle));
        check(ghostty_render_state_row_cells_new(nullptr, &cells.handle));
        check(ghostty_key_encoder_new(nullptr, &keys.handle));
        check(ghostty_key_event_new(nullptr, &key.handle));
        check(ghostty_mouse_encoder_new(nullptr, &mouse.handle));
        check(ghostty_mouse_event_new(nullptr, &mouse_event.handle));
        check(ghostty_selection_gesture_new(nullptr, &gesture));
        check(ghostty_search_new(nullptr, &search.handle, terminal.handle));
        set(GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_LINES, &scrollback_lines);
        // simplify: images are not drawn, so a program is told there are none. Draw the render
        // state's placements as ImageCmds, and drop this, when they are wanted.
        const std::uint64_t no_images = 0;
        (void)ghostty_terminal_set(terminal.handle, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_STORAGE_LIMIT, &no_images);
        listen();
    }
    ~Engine() { ghostty_selection_gesture_free(gesture, terminal.handle); }
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    [[nodiscard]] bool mode(GhosttyMode which) const {
        GhosttyTerminalModeConfig config{};
        config.mode = which;
        return ghostty_terminal_get(terminal.handle, GHOSTTY_TERMINAL_DATA_MODE, &config) == GHOSTTY_SUCCESS && config.value;
    }

    // The cell under the pointer, held inside the grid.
    [[nodiscard]] std::optional<GhosttyGridRef> cell_at(Pointer at, GridSize size) const {
        const auto index = [](float px, std::uint32_t cell, std::uint16_t count) {
            return std::clamp(static_cast<int>(px / static_cast<float>(cell)), 0, count - 1);
        };
        GhosttyPoint point{};
        point.tag = GHOSTTY_POINT_TAG_VIEWPORT;
        point.value.coordinate = {static_cast<std::uint16_t>(index(at.x, cell_width, size.columns)),
                                  static_cast<std::uint32_t>(index(at.y, cell_height, size.rows))};
        GhosttyGridRef ref{};
        if (ghostty_terminal_grid_ref(terminal.handle, point, &ref) != GHOSTTY_SUCCESS) return std::nullopt;
        return ref;
    }

    // Rows of `s` from the top of the scrollback; it reads from its first corner to its last.
    struct Span { GhosttyPointCoordinate first, last; };
    [[nodiscard]] std::optional<Span> span_of(const GhosttySelection& s) const {
        Span span{};
        const auto place = [&](const GhosttyGridRef& ref, GhosttyPointCoordinate& out) {
            return ghostty_terminal_point_from_grid_ref(terminal.handle, &ref, GHOSTTY_POINT_TAG_SCREEN, &out) == GHOSTTY_SUCCESS;
        };
        if (!place(s.start, span.first) || !place(s.end, span.last)) return std::nullopt;
        return span;
    }
    [[nodiscard]] std::vector<GhosttySelection> matches_in_view() const {
        GhosttySelectionBuffer buffer{};
        (void)ghostty_search_get(search.handle, GHOSTTY_SEARCH_DATA_VIEWPORT_MATCHES, &buffer);
        std::vector<GhosttySelection> matches(buffer.len);
        buffer = {matches.data(), matches.size(), 0};
        if (matches.empty() || ghostty_search_get(search.handle, GHOSTTY_SEARCH_DATA_VIEWPORT_MATCHES, &buffer) != GHOSTTY_SUCCESS) return {};
        matches.resize(buffer.len);
        return matches;
    }

    // Sends the gesture one event, and shows the selection it makes.
    void select(GhosttySelectionGestureEventType type, Pointer at, GridSize size,
                std::optional<std::chrono::steady_clock::time_point> when = {}) {
        Owned<GhosttySelectionGestureEvent, ghostty_selection_gesture_event_free> event;
        if (ghostty_selection_gesture_event_new(nullptr, &event.handle, type) != GHOSTTY_SUCCESS) return;
        const auto give = [&](GhosttySelectionGestureEventOption option, const void* value) {
            (void)ghostty_selection_gesture_event_set(event.handle, option, value);
        };
        const auto ref = cell_at(at, size);
        if (ref) give(GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &*ref);
        const GhosttySurfacePosition position{at.x, at.y};
        const GhosttySelectionGestureGeometry geometry{size.columns, cell_width, 0, size.rows * cell_height};
        const double near = cell_width;
        const std::uint64_t soon = 500'000'000;
        if (type != GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE) give(GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &position);
        if (type == GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_DRAG) give(GHOSTTY_SELECTION_GESTURE_EVENT_OPT_GEOMETRY, &geometry);
        if (when) {
            const auto ns = static_cast<std::uint64_t>(std::chrono::nanoseconds{when->time_since_epoch()}.count());
            give(GHOSTTY_SELECTION_GESTURE_EVENT_OPT_TIME_NS, &ns);
            give(GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_DISTANCE, &near);
            give(GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_INTERVAL_NS, &soon);
        }
        GhosttySelection made{};
        const auto result = ghostty_selection_gesture_event(gesture, terminal.handle, event.handle, &made);
        if (type == GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE) return;
        set(GHOSTTY_TERMINAL_OPT_SELECTION, result == GHOSTTY_SUCCESS ? &made : nullptr);
    }

    [[nodiscard]] std::string formatted(const GhosttySelection* selection) const {
        Owned<GhosttyFormatter, ghostty_formatter_free> formatter;
        if (ghostty_formatter_terminal_new(nullptr, &formatter.handle, terminal.handle) != GHOSTTY_SUCCESS) return {};
        const bool unwrap = true;
        (void)ghostty_formatter_set(formatter.handle, GHOSTTY_FORMATTER_OPT_UNWRAP, &unwrap);
        if (selection) (void)ghostty_formatter_set(formatter.handle, GHOSTTY_FORMATTER_OPT_SELECTION, selection);
        std::uint8_t* bytes = nullptr;
        std::size_t size = 0;
        if (ghostty_formatter_format_alloc(formatter.handle, nullptr, &bytes, &size) != GHOSTTY_SUCCESS) return {};
        std::string text{reinterpret_cast<const char*>(bytes), size};
        ghostty_free(nullptr, bytes, size);
        return text;
    }

    void set(GhosttyTerminalOption option, const void* value) { check(ghostty_terminal_set(terminal.handle, option, value)); }

    template <typename T>
    [[nodiscard]] T get(GhosttyTerminalData what) const {
        T value{};
        (void)ghostty_terminal_get(terminal.handle, what, &value);
        return value;
    }

    template <typename Fn>
    void on(GhosttyTerminalOption option, Fn* fn) { set(option, reinterpret_cast<const void*>(fn)); }

    static Engine& self(void* userdata) { return *static_cast<Engine*>(userdata); }

    // What a program may do is what is set here: reading the clipboard is not, so it is refused.
    void listen() {
        set(GHOSTTY_TERMINAL_OPT_USERDATA, this);
        on(GHOSTTY_TERMINAL_OPT_WRITE_PTY, +[](GhosttyTerminal, void* u, const std::uint8_t* data, std::size_t n) {
            if (auto& f = self(u).events.reply) f({reinterpret_cast<const char*>(data), n});
        });
        on(GHOSTTY_TERMINAL_OPT_TITLE_CHANGED, +[](GhosttyTerminal, void* u) {
            if (auto& f = self(u).events.title) f(std::string{view_of(self(u).get<GhosttyString>(GHOSTTY_TERMINAL_DATA_TITLE))});
        });
        on(GHOSTTY_TERMINAL_OPT_BELL, +[](GhosttyTerminal, void* u) {
            if (auto& f = self(u).events.bell) f();
        });
        on(GHOSTTY_TERMINAL_OPT_PROGRAM_STATUS, +[](GhosttyTerminal, void* u, const GhosttyTerminalProgramStatus* s) {
            if (auto& f = self(u).events.status)
                f({state_of(s->state), std::string{view_of(s->title)}, std::string{view_of(s->message)}});
        });
        on(GHOSTTY_TERMINAL_OPT_CLIPBOARD_WRITE, +[](GhosttyTerminal, void* u, const GhosttyClipboardWrite* write) {
            self(u).answer_copy(*write);
        });
    }

    void answer_copy(const GhosttyClipboardWrite& write) {
        auto reply = GHOSTTY_INIT_SIZED(GhosttyClipboardWriteReply);
        const std::span contents{write.contents, write.contents_len};
        const auto text = std::ranges::find_if(contents, [](const auto& c) { return view_of(c.mime).starts_with("text/plain"); });
        const bool wanted = events.copy && text != contents.end() && write.location == GHOSTTY_CLIPBOARD_LOCATION_STANDARD;
        reply.result = wanted ? GHOSTTY_CLIPBOARD_WRITE_RESULT_SUCCESS : GHOSTTY_CLIPBOARD_WRITE_RESULT_UNSUPPORTED;
        if (wanted) events.copy(std::string{view_of(text->data)});
        write.reply(&write, &reply);
    }

    template <typename T>
    [[nodiscard]] std::optional<T> cell(GhosttyRenderStateRowCellsData what) const {
        T value{};
        if (ghostty_render_state_row_cells_get(cells.handle, what, &value) != GHOSTTY_SUCCESS) return std::nullopt;
        return value;
    }

    [[nodiscard]] std::string cell_text() const {
        std::string text(16, '\0');
        GhosttyBuffer buffer{};
        const auto read = [&] {
            buffer = {.ptr = reinterpret_cast<std::uint8_t*>(text.data()), .cap = text.size(), .len = 0};
            return ghostty_render_state_row_cells_get(cells.handle, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_UTF8, &buffer);
        };
        if (read() == GHOSTTY_OUT_OF_SPACE) {
            text.resize(buffer.len);
            (void)read();
        }
        text.resize(std::min(buffer.len, text.size()));
        return text;
    }

    [[nodiscard]] Look cell_look() const {
        Look look{.text = colors.text};
        if (auto c = cell<GhosttyColorRgb>(GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_FG_COLOR)) look.text = to_prism(*c);
        if (auto c = cell<GhosttyColorRgb>(GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_BG_COLOR)) look.background = to_prism(*c);
        if (!cell<bool>(GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_HAS_STYLING).value_or(false)) return look;
        const auto style = cell<GhosttyStyle>(GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_STYLE).value_or(GhosttyStyle{});
        const auto has = [&](GhosttyStyleFlags flag) { return (style.flags & flag) != 0; };
        if (has(GHOSTTY_STYLE_FLAG_INVERSE)) {
            const Color behind = look.background.value_or(colors.background);
            look.background = std::exchange(look.text, behind);
        }
        const Color behind = look.background.value_or(colors.background);
        if (has(GHOSTTY_STYLE_FLAG_FAINT)) look.text = halfway(look.text, behind);
        if (has(GHOSTTY_STYLE_FLAG_INVISIBLE)) look.text = behind;
        look.bold = has(GHOSTTY_STYLE_FLAG_BOLD);
        look.italic = has(GHOSTTY_STYLE_FLAG_ITALIC);
        look.strike = has(GHOSTTY_STYLE_FLAG_STRIKETHROUGH);
        look.underline = GHOSTTY_STYLE_UNDERLINE(style) != 0;
        return look;
    }

    [[nodiscard]] GhosttyCellWide width_of_cell() const {
        const auto raw = cell<GhosttyCell>(GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_RAW);
        GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
        if (raw) (void)ghostty_cell_get(*raw, GHOSTTY_CELL_DATA_WIDE, &wide);
        return wide;
    }
};

Emulator::Emulator(GridSize size, std::size_t scrollback_lines, EmulatorEvents events)
    : engine_{std::make_unique<Engine>(size, scrollback_lines, std::move(events))}, size_{size}, rows_(size.rows) {}

Emulator::~Emulator() = default;

void Emulator::write(std::string_view bytes) {
    ghostty_terminal_vt_write(engine_->terminal.handle, reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
    keep_size();
}

// A program may ask for 132 columns (DECCOLM). Everything here counts on the window's size.
void Emulator::keep_size() {
    std::uint16_t columns = 0, rows = 0;
    check(ghostty_terminal_get(engine_->terminal.handle, GHOSTTY_TERMINAL_DATA_COLS, &columns));
    check(ghostty_terminal_get(engine_->terminal.handle, GHOSTTY_TERMINAL_DATA_ROWS, &rows));
    if (GridSize{columns, rows} != size_)
        check(ghostty_terminal_resize(engine_->terminal.handle, size_.columns, size_.rows, engine_->cell_width, engine_->cell_height));
}

void Emulator::resize(GridSize size, float cell_width, float cell_height) {
    size = {std::max<std::uint16_t>(size.columns, 1), std::max<std::uint16_t>(size.rows, 1)};
    check(ghostty_terminal_resize(engine_->terminal.handle, size.columns, size.rows, static_cast<std::uint32_t>(cell_width),
                                  static_cast<std::uint32_t>(cell_height)));
    engine_->cell_width = std::max(1u, static_cast<std::uint32_t>(cell_width));
    engine_->cell_height = std::max(1u, static_cast<std::uint32_t>(cell_height));
    size_ = size;
}

void Emulator::set_colors(const Colors& colors) {
    std::array<GhosttyColorRgb, 256> palette;
    ghostty_color_palette_default(palette.data());
    std::ranges::transform(colors.palette, palette.begin(), to_ghostty);
    const auto text = to_ghostty(colors.text), background = to_ghostty(colors.background);
    engine_->set(GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, palette.data());
    engine_->set(GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND, &text);
    engine_->set(GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND, &background);
    engine_->colors = colors;
}

std::span<const std::uint16_t> Emulator::update() {
    auto& e = *engine_;
    changed_.clear();
    if (ghostty_render_state_update(e.screen.handle, e.terminal.handle) != GHOSTTY_SUCCESS) return changed_;
    rows_.resize(size_.rows);
    (void)ghostty_render_state_get(e.screen.handle, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, &e.row.handle);
    std::uint16_t y = 0;
    while (ghostty_render_state_row_iterator_next_dirty(e.row.handle, &y)) {
        if (y >= rows_.size()) continue;
        read_row(y);
        changed_.push_back(y);
    }
    (void)ghostty_render_state_clean(e.screen.handle);
    read_cursor();
    read_selection();
    read_found();
    return changed_;
}

void Emulator::read_row(std::uint16_t y) {
    auto& e = *engine_;
    auto& runs = rows_[y];
    runs.clear();
    if (ghostty_render_state_row_get(e.row.handle, GHOSTTY_RENDER_STATE_ROW_DATA_CELLS, &e.cells.handle) != GHOSTTY_SUCCESS) return;
    bool joins = false;   // the next cell may continue the last run
    for (std::uint16_t x = 0; ghostty_render_state_row_cells_next(e.cells.handle); ++x) {
        const auto width = e.width_of_cell();
        if (width == GHOSTTY_CELL_WIDE_SPACER_TAIL || width == GHOSTTY_CELL_WIDE_SPACER_HEAD) continue;
        std::string text = e.cell_text();
        if (text.empty()) text = " ";
        Look look = e.cell_look();
        const bool plain = width == GHOSTTY_CELL_WIDE_NARROW && text.size() == 1;   // ASCII: every mono font aligns it
        if (joins && plain && runs.back().look == look) {
            runs.back().text += text;
            ++runs.back().columns;
        } else {
            const std::uint16_t columns = width == GHOSTTY_CELL_WIDE_WIDE ? 2 : 1;
            runs.push_back({x, columns, std::move(text), look});
        }
        joins = plain;
    }
    // Blank cells at the end draw nothing.
    while (!runs.empty() && runs.back().look == Look{.text = e.colors.text}) {
        auto& last = runs.back();
        const auto end = last.text.find_last_not_of(' ');
        if (end != std::string::npos) {
            if (last.text.size() == last.columns) {
                last.text.resize(end + 1);
                last.columns = static_cast<std::uint16_t>(end + 1);
            }
            break;
        }
        runs.pop_back();
    }
}

void Emulator::read_cursor() {
    auto c = GHOSTTY_INIT_SIZED(GhosttyRenderStateCursor);
    cursor_.reset();
    if (ghostty_render_state_get(engine_->screen.handle, GHOSTTY_RENDER_STATE_DATA_CURSOR, &c) != GHOSTTY_SUCCESS) return;
    if (c.visible && c.viewport_has_value) cursor_ = Cursor{c.viewport_x, c.viewport_y, shape_of(c.visual_style), c.blinking};
}

std::string Emulator::text() const {
    std::string text = engine_->formatted(nullptr);
    text.resize(text.find_last_not_of("\n ") + 1);
    return text;
}

Emulator::Scroll Emulator::scroll() const {
    const auto bar = engine_->get<GhosttyTerminalScrollbar>(GHOSTTY_TERMINAL_DATA_SCROLLBAR);
    return {bar.total, bar.offset, bar.len};
}

void Emulator::scroll_by(std::int64_t rows) {
    GhosttyTerminalScrollViewport to{};
    to.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA;
    to.value.delta = static_cast<std::intptr_t>(rows);
    ghostty_terminal_scroll_viewport(engine_->terminal.handle, to);
}

void Emulator::scroll_to_end() {
    GhosttyTerminalScrollViewport to{};
    to.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM;
    ghostty_terminal_scroll_viewport(engine_->terminal.handle, to);
}

std::string Emulator::key_bytes(const input::KeyPress& key) const {
    namespace mods = input::mods;
    auto& e = *engine_;
    GhosttyKey code = named_key(key.key);
    const bool names_a_character = code == GHOSTTY_KEY_UNIDENTIFIED;
    if (names_a_character) {
        // Typed as text, unless Ctrl or Alt makes it a command.
        if ((key.mods & (mods::ctrl | mods::alt)) == 0) return {};
        code = letter_or_digit(key.key);
        if (code == GHOSTTY_KEY_UNIDENTIFIED) code = punctuation(key.key);
        if (code == GHOSTTY_KEY_UNIDENTIFIED) return {};
    }
    const char character = static_cast<char>(key.key);
    const GhosttyString typed{reinterpret_cast<const std::uint8_t*>(&character), names_a_character ? std::size_t{1} : 0};
    ghostty_key_encoder_set_from_terminal(e.keys.handle, e.terminal.handle);
    // A Mac's Option too: when it types a character instead, the key does not come here.
    const GhosttyOptionAsAlt option = GHOSTTY_OPTION_AS_ALT_TRUE;
    ghostty_key_encoder_set(e.keys.handle, GHOSTTY_KEY_ENCODER_OPT_MACOS_OPTION_AS_ALT, &option);
    ghostty_key_event_set_action(e.key.handle, GHOSTTY_KEY_ACTION_PRESS);
    ghostty_key_event_set_key(e.key.handle, code);
    ghostty_key_event_set_mods(e.key.handle, to_ghostty_mods(key.mods));
    ghostty_key_event_set_utf8(e.key.handle, typed);
    ghostty_key_event_set_unshifted_codepoint(e.key.handle, names_a_character ? static_cast<std::uint32_t>(key.key) : 0);
    std::array<std::uint8_t, 128> buffer;   // no key comes near: the longest are about 20 bytes
    std::size_t written = 0;
    const auto result = ghostty_key_encoder_encode(e.keys.handle, e.key.handle, buffer.data(), buffer.size(), &written);
    ghostty_key_event_set_utf8(e.key.handle, {});   // it pointed at `character`
    if (result != GHOSTTY_SUCCESS) return {};
    return {reinterpret_cast<const char*>(buffer.data()), written};
}

std::string Emulator::paste_bytes(std::string_view text) const {
    std::string source{text};   // encoded in place first: control characters are taken out
    std::string out(text.size() + 32, '\0');
    std::size_t written = 0;
    const auto result = ghostty_paste_encode(source.data(), source.size(), engine_->mode(GHOSTTY_MODE_BRACKETED_PASTE),
                                             reinterpret_cast<std::uint8_t*>(out.data()), out.size(), &written);
    out.resize(result == GHOSTTY_SUCCESS ? written : 0);
    return out;
}

bool Emulator::paste_runs_lines(std::string_view text) const {
    return !engine_->mode(GHOSTTY_MODE_BRACKETED_PASTE) && text.find_first_of("\r\n") != std::string_view::npos;
}

void Emulator::read_selection() {
    auto& e = *engine_;
    selected_.assign(size_.rows, std::nullopt);
    (void)ghostty_render_state_get(e.screen.handle, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, &e.row.handle);
    for (auto& row : selected_) {
        if (!ghostty_render_state_row_iterator_next(e.row.handle)) return;
        auto range = GHOSTTY_INIT_SIZED(GhosttyRenderStateRowSelection);
        if (ghostty_render_state_row_get(e.row.handle, GHOSTTY_RENDER_STATE_ROW_DATA_SELECTION, &range) == GHOSTTY_SUCCESS)
            row = Columns{range.start_x, range.end_x};
    }
}

void Emulator::find(std::string_view query) {
    auto& e = *engine_;
    const GhosttyString needle{reinterpret_cast<const std::uint8_t*>(query.data()), query.size()};
    e.searching = !query.empty()
               && ghostty_search_set(e.search.handle, GHOSTTY_SEARCH_OPT_NEEDLE, &needle) == GHOSTTY_SUCCESS;
    if (!e.searching) {
        (void)ghostty_search_set(e.search.handle, GHOSTTY_SEARCH_OPT_NEEDLE, nullptr);
        return;
    }
    (void)ghostty_search_run(e.search.handle);
    if (!found().current) find_older();   // the first step is to the newest
}

void Emulator::find_older() { (void)ghostty_search_select_next(engine_->search.handle); }
void Emulator::find_newer() { (void)ghostty_search_select_prev(engine_->search.handle); }

Emulator::Found Emulator::found() const {
    Found found;
    if (!engine_->searching) return found;
    (void)ghostty_search_get(engine_->search.handle, GHOSTTY_SEARCH_DATA_TOTAL_MATCHES, &found.count);
    std::size_t index = 0;
    if (ghostty_search_get(engine_->search.handle, GHOSTTY_SEARCH_DATA_SELECTED_INDEX, &index) == GHOSTTY_SUCCESS) found.current = index;
    return found;
}

void Emulator::read_found() {
    auto& e = *engine_;
    found_cells_.clear();
    if (!e.searching) return;
    (void)ghostty_search_run(e.search.handle);   // only what was printed since is read again
    GhosttySelection selected{};
    std::optional<Engine::Span> current;
    if (ghostty_search_get(e.search.handle, GHOSTTY_SEARCH_DATA_SELECTED_MATCH, &selected) == GHOSTTY_SUCCESS) current = e.span_of(selected);
    const auto top = scroll().offset;
    for (const auto& match : e.matches_in_view()) {
        const auto span = e.span_of(match);
        if (!span) continue;
        const bool is_current = current && current->first.x == span->first.x && current->first.y == span->first.y;
        for (std::uint64_t y = std::max<std::uint64_t>(span->first.y, top); y <= span->last.y && y < top + size_.rows; ++y) {
            const auto first = y == span->first.y ? span->first.x : std::uint16_t{0};
            const auto last = y == span->last.y ? span->last.x : static_cast<std::uint16_t>(size_.columns - 1);
            found_cells_.push_back({static_cast<std::uint16_t>(y - top), {first, last}, is_current});
        }
    }
}

void Emulator::select_press(Pointer at, std::chrono::steady_clock::time_point when) {
    engine_->select(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS, at, size_, when);
}

void Emulator::select_drag(Pointer at) { engine_->select(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_DRAG, at, size_); }

void Emulator::select_release(Pointer at) { engine_->select(GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE, at, size_); }

void Emulator::clear_selection() { engine_->set(GHOSTTY_TERMINAL_OPT_SELECTION, nullptr); }

std::string Emulator::selected_text() const {
    GhosttySelection selection{};
    if (ghostty_terminal_get(engine_->terminal.handle, GHOSTTY_TERMINAL_DATA_SELECTION, &selection) != GHOSTTY_SUCCESS) return {};
    return engine_->formatted(&selection);
}

bool Emulator::wants_mouse() const { return engine_->get<bool>(GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING); }

std::string Emulator::mouse_bytes(MouseAction action, MouseButton button, Pointer at, std::uint16_t mods) {
    static constexpr std::array buttons = {GHOSTTY_MOUSE_BUTTON_UNKNOWN, GHOSTTY_MOUSE_BUTTON_LEFT, GHOSTTY_MOUSE_BUTTON_MIDDLE,
                                           GHOSTTY_MOUSE_BUTTON_RIGHT,   GHOSTTY_MOUSE_BUTTON_FOUR, GHOSTTY_MOUSE_BUTTON_FIVE};
    auto& e = *engine_;
    auto grid = GHOSTTY_INIT_SIZED(GhosttyMouseEncoderSize);
    grid.cell_width = e.cell_width;
    grid.cell_height = e.cell_height;
    grid.screen_width = e.cell_width * size_.columns;
    grid.screen_height = e.cell_height * size_.rows;
    const bool held = button != MouseButton::none, once_a_cell = true;
    ghostty_mouse_encoder_set_from_terminal(e.mouse.handle, e.terminal.handle);
    ghostty_mouse_encoder_set(e.mouse.handle, GHOSTTY_MOUSE_ENCODER_OPT_SIZE, &grid);
    ghostty_mouse_encoder_set(e.mouse.handle, GHOSTTY_MOUSE_ENCODER_OPT_ANY_BUTTON_PRESSED, &held);
    ghostty_mouse_encoder_set(e.mouse.handle, GHOSTTY_MOUSE_ENCODER_OPT_TRACK_LAST_CELL, &once_a_cell);
    ghostty_mouse_event_set_action(e.mouse_event.handle, action == MouseAction::press     ? GHOSTTY_MOUSE_ACTION_PRESS
                                                         : action == MouseAction::release ? GHOSTTY_MOUSE_ACTION_RELEASE
                                                                                          : GHOSTTY_MOUSE_ACTION_MOTION);
    if (held) ghostty_mouse_event_set_button(e.mouse_event.handle, buttons[static_cast<std::size_t>(button)]);
    else ghostty_mouse_event_clear_button(e.mouse_event.handle);
    ghostty_mouse_event_set_mods(e.mouse_event.handle, to_ghostty_mods(mods));
    ghostty_mouse_event_set_position(e.mouse_event.handle, {at.x, at.y});
    std::array<std::uint8_t, 64> buffer;
    std::size_t written = 0;
    if (ghostty_mouse_encoder_encode(e.mouse.handle, e.mouse_event.handle, buffer.data(), buffer.size(), &written) != GHOSTTY_SUCCESS) return {};
    return {reinterpret_cast<const char*>(buffer.data()), written};
}

bool Emulator::full_screen() const {
    return engine_->get<GhosttyTerminalScreen>(GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN) == GHOSTTY_TERMINAL_SCREEN_ALTERNATE;
}

std::string Emulator::link_at(Pointer at) const {
    const auto ref = engine_->cell_at(at, size_);
    if (!ref) return {};
    std::size_t size = 0;
    (void)ghostty_grid_ref_hyperlink_uri(&*ref, nullptr, 0, &size);
    std::string link(size, '\0');
    if (ghostty_grid_ref_hyperlink_uri(&*ref, reinterpret_cast<std::uint8_t*>(link.data()), link.size(), &size) != GHOSTTY_SUCCESS) return {};
    return link;
}

// simplify: a word the terminal wrapped is cut at the row's end.
std::string Emulator::word_at(Pointer at) const {
    const auto y = static_cast<std::size_t>(std::max(0.f, at.y) / static_cast<float>(engine_->cell_height));
    const auto x = static_cast<std::size_t>(std::max(0.f, at.x) / static_cast<float>(engine_->cell_width));
    if (y >= rows_.size()) return {};
    std::size_t width = 0;   // the row's own: it may be from before a resize
    for (const Run& run : rows_[y]) width = std::max<std::size_t>(width, run.column + run.columns);
    std::vector<std::string> cells(width);   // each cell's text; a wide character's in its first
    for (const Run& run : rows_[y]) {
        const bool one_a_cell = run.columns == core::utf8::count(run.text);
        if (!one_a_cell) std::fill_n(cells.begin() + run.column, run.columns, std::string{}), cells[run.column] = run.text;
        for (std::size_t byte = 0, cell = run.column; one_a_cell && byte < run.text.size(); ++cell) {
            const auto next = core::utf8::next(run.text, byte);
            if (run.text[byte] != ' ') cells[cell] = run.text.substr(byte, next - byte);
            byte = next;
        }
    }
    const auto blank = [&](std::size_t i) { return i >= cells.size() || cells[i].empty(); };
    if (blank(x)) return {};
    std::size_t from = x, to = x;
    while (from > 0 && !blank(from - 1)) --from;
    while (!blank(to)) ++to;
    std::string word;
    for (; from < to; ++from) word += cells[from];
    return word;
}

} // namespace prism::term
