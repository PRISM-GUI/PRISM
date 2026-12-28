# Input Events

## Overview

Input events flow in the opposite direction of draw commands: from the OS/presenter into the application. The render thread never interprets or dispatches input — it only forwards raw events into a queue. All hit testing, dispatch, and callback execution happen on the application side.

In MVB terms, input events are the bridge between the OS and the **View** layer (widgets). Widgets translate raw input into field mutations; the **Behavior** layer (user-written observers) reacts to those mutations.

## Event Types

Input events are plain data — no polymorphism, no inheritance:

```cpp
struct MouseMove   { Point position; uint32_t buttons = 0; uint16_t mods = 0; };
struct MouseButton { Point position; uint8_t button; bool pressed; uint16_t mods = 0; uint8_t clicks = 1; };
struct MouseScroll { Point position; DX dx; DY dy; uint16_t mods = 0; };
struct KeyPress    { int32_t key; uint16_t mods; char32_t character = 0; };
struct KeyRelease  { int32_t key; uint16_t mods; };
struct TextInput   { std::string text; };
struct Paste       { std::string text; };                       // read by the backend on Ctrl/Cmd+V
struct PasteImage  { std::string mime; std::vector<std::uint8_t> data; };
struct Composition { std::string text; int32_t start = -1; int32_t length = -1; };   // an IME's preedit
struct WindowResize { int width, height; bool maximized = false; };
struct WindowMove   { int x, y; bool maximized = false; };
struct WindowClose {};
struct MouseLeave  {};
struct FileDrop    { Point position; std::vector<std::string> paths; };
struct TextDrop    { Point position; std::string text; };
struct SystemTheme { bool dark = true; };
struct MenuChoice  { std::uint64_t menu = 0; std::vector<std::size_t> path; };

using InputEvent = std::variant<
    MouseMove, MouseButton, MouseScroll,
    KeyPress, KeyRelease, TextInput, Paste, Composition,
    WindowResize, WindowMove, WindowClose, MouseLeave, FileDrop, TextDrop, SystemTheme, MenuChoice,
    PasteImage
>;
```

**Implementation notes:**
- `MouseButton` uses raw `uint8_t button` + `bool pressed`. Core headers define their own key/modifier constants (matching SDL values) to stay SDL-free.
- `TextInput` carries UTF-8 character input from the OS (SDL_EVENT_TEXT_INPUT). Used by TextField/Password widgets for text editing.
- `KeyPress`/`KeyRelease` use `int32_t key` + `uint16_t mods`. Key and modifier constants are defined in `prism/input/input_event.hpp` (`keys::`, `mods::`), not SDL headers. `KeyPress::character` carries the letter the user's keyboard has there when it is not ASCII, so Ctrl+C copies on a Cyrillic layout too.
- A paste is the backend's: it reads the clipboard on Ctrl/Cmd+V and sends `Paste`, or `PasteImage` for a picture with no text. A dropped file or text arrives as `FileDrop` / `TextDrop`. `Composition` is an input method's preedit, shown at the caret and not yet text.

Synthetic events can be pushed for testing.

## Data Flow

```
OS / SDL3
    │
    │  SDL_WaitEvent (render thread blocks here)
    ▼
Backend callback
    │
    ├→ map SDL event → InputEvent
    ├→ schedule on app thread via stdexec::run_loop
    │
    ▼
Application thread (run_loop scheduler)
    │
    ├→ hit_test() — overlay geometry first, then normal z-order
    ├→ update_hover() / set_pressed() / focus_next() and focus_prev()
    ├→ localize_mouse(ev, widget_rect) — convert to widget-local coords
    ├→ Widget<T>::handle_input() — View mechanics (click → toggle, key → edit)
    ├→ Field<T>::set() triggers on_change() — Behavior reactions
    ├→ rebuild SceneSnapshot (dirty widgets only)
    ├→ publish snapshot via atomic_cell
    └→ SDL_PushEvent(USER) — wake render thread
```

The render thread forwards events via `exec::start_detached(schedule(sched) | then(...))`. Both threads sleep at OS level when idle. The previous `mpsc_queue` + `atomic_wait` mechanism was replaced by stdexec `run_loop`.

## Hit Testing

Hit testing runs on the application side using the geometry of a `SceneSnapshot` — a flat list of (widget_id, rect) pairs. It uses the frame that was **on screen** when the backend read the event (`WindowEvent::shown`), not the latest published one: a publish can be a frame ahead of the screen, and a click must land on what the user saw. The SDL backend stamps every event with its last presented snapshot (the thread that presents also reads events, so it knows exactly); a backend that does not falls back to the latest published frame. List and table rows are recycled widgets bound to a position, and items have no keys: a row click hit-tested against a frame from before a removal or a re-sort moved the rows is dropped (`WidgetTree::input_frame`), rather than given to the row that took its place.

```cpp
std::optional<WidgetId> hit_test(const SceneSnapshot& snap, Point pos) {
    // Walk z_order back-to-front, return first hit
    for (auto i = snap.z_order.rbegin(); i != snap.z_order.rend(); ++i) {
        auto& [id, rect] = snap.geometry[*i];
        if (rect.contains(pos))
            return id;
    }
    return std::nullopt;
}
```

No separate GeometrySnapshot type — `SceneSnapshot::geometry` is the single source of truth. No tree traversal — just a flat scan in z-order. Fast, simple, testable.

## Reactions: `core::SenderHub`

Input dispatch uses the same mechanism as the rest of PRISM's reactivity, `core::SenderHub<Args...>`
(`core/connection.hpp`). It supports several receivers, like Qt's signal/slot, without moc or
`QObject`:

```cpp
template <typename... Args>
class SenderHub {
public:
    [[nodiscard]] Connection connect(std::function<void(Args...)> cb);
    void emit(Args... args) const;   // the receivers as they were when it began
    [[nodiscard]] bool empty() const;
};
```

`emit()` freezes its receiver list for the call: a `connect` or a disconnect during an emit takes
effect on the next one. A widget's changes reach its receivers through the field it holds, so a
button is a `Field<ui::Button>` whose value counts its clicks:

```cpp
struct Editor {
    core::Field<ui::Button> save{{"Save"}};
    core::Wiring wire;
    core::Wiring logger;

    Editor() {
        wire.on(save, [this](const ui::Button&) { write(); });
        logger.on(save, [this](const ui::Button&) { log("saved"); });
    }
};
```

Every receiver runs synchronously on the logic thread, in connection order.

## Widget-Level Ergonomics

A widget is a value in a field, so there is no builder struct to hang a callback on: the field's
change is what a reaction listens to.

```cpp
core::Field<ui::Button> ok{{.text = "OK"}};
core::Wiring wire;
// ...
wire.on(ok, [&](const ui::Button& b) { model.submit(); });   // once per click
```

A widget that lives in the tree keeps its connections for as long as its `Wiring`; a connection
made by hand (`auto c = ok.on_change().connect(fn)`) ends with `c`.

## Connection Lifecycle

Connections are RAII — they disconnect when destroyed:

```cpp
{
    auto conn = ok.on_change().connect([&](const ui::Button&) { ... });
    // connected
}
// disconnected here
```

`Connection` holds its receiver list weakly: one that outlives its hub disconnects from nothing and
calls nobody.

## Focus Management — **Implemented**

Focus is managed by the `WidgetTree` itself, not a separate `FocusManager` struct. Each `Widget<T>` declares a compile-time `FocusPolicy`:

```cpp
// click: focused by a click only, Tab passes it by (a node board, which takes Delete).
enum class FocusPolicy : uint8_t { none, tab_and_click, click };
```

The WidgetTree builds a focus chain from all widgets whose delegate has `focus_policy ==
tab_and_click`:

- **Tab / Shift+Tab** — `focus_next()` / `focus_prev()` cycle through focusable widgets (wrapping,
  and scrolling the one it lands on into sight)
- **Click** on a focusable widget sets focus through `set_focused(id)`
- **Space / Enter** on a focused widget dispatches to the delegate's `handle_input()`
- Focused widgets render a focus ring (`RectOutline`, Color::rgba(80,160,240), 2px). `show_focus()`
  says whether it shows: Tab does, a click does not, as a browser's `:focus-visible`

Keyboard events (KeyPress, TextInput) are dispatched to the focused widget's `Widget<T>`. Widgets that need text editing (TextField, Password) consume TextInput events for character insertion and KeyPress for navigation (arrows, Home/End, Backspace, Delete).

## Testing

Input is fully testable without a window:

```cpp
TEST_CASE("button click dispatches on_click") {
    auto geo = GeometrySnapshot{ ... };  // known layout
    auto input_queue = mpsc_queue<InputEvent>{};
    bool clicked = false;

    button.on_click.connect([&] { clicked = true; });

    // Inject synthetic events
    input_queue.push(MouseButton{ .position = {50, 25}, .button = Button::Left, .action = Action::Press });
    input_queue.push(MouseButton{ .position = {50, 25}, .button = Button::Left, .action = Action::Release });

    // Drain and dispatch
    process_input(input_queue, geo);

    CHECK(clicked);
}
```

No OS, no window, no presenter. Just data in, state out.

## std::execution Integration — **Implemented**

Event dispatch uses stdexec's `run_loop` scheduler. The **Behavior** layer (user-written reactions) uses `core::on(scheduler)` + `core::then()` pipe syntax:

```cpp
app::model_app("Dashboard", dashboard, [&](app::AppContext& ctx) {
    auto sched = ctx.scheduler();
    // Behavior: domain logic reacting to field changes
    connections.push_back(
        dashboard.volume.on_change()
        | core::on(sched)
        | core::then([&](const Slider<>& s) {
              if (s.value > 0.9) dashboard.status.set({"Volume is very high!"});
          })
    );
});
```

## Open Questions

- Event bubbling: should unhandled events propagate to parent widgets? If so, opt-in or opt-out?
  Scroll events answer it already (`ScrollEventPolicy::BubbleAtBounds`); the rest do not bubble.
- Gesture recognition: drag routing (`LeafHandle::drag_source` and `drop_target`) and touch panning
  exist; `pinch_scroll()` handles a trackpad pinch, which a browser reports as Ctrl+wheel. A wider
  gesture layer is not designed yet.
- Input event coalescing: consecutive mouse motions for one window are coalesced, only the last
  delivered. Whether to coalesce more is not designed.
- Touch input: fingers come as mouse events with a pinch and pan path of their own
  (`platform::run`, `WidgetTree::touch_may_pan`), not as separate event types.
