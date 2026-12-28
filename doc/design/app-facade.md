# App Facade

> **Status: Implemented — secondary API.** The primary entry point is now `app::model_app()` which drives the MVB architecture. `app<State>()` remains available as a lower-level alternative.

## Overview

`app<State>()` is a zero-boilerplate entry point. The user provides a state type and a view function. The framework handles everything else: threading, event loop, snapshot building, hit testing, event dispatch.

## Target API

```cpp
#include <prism/prism.hpp>

struct Counter {
    int count = 0;
};

int main() {
    app::app<Counter>("Counter", Counter{}, [](app::Ui<Counter>& ui) {
        ui.column([&] {
            ui.frame().text(std::format("count: {}", ui->count), {X{12}, Y{10}}, 14.f,
                            Color::rgba(220, 220, 220));
            ui.spacer();
        });
    });
}
```

The view lambda receives `Ui<State>&`: read-only state through `ui->` and `ui.state()`, `row`,
`column` and `spacer` for structure, and `frame()` for what a block draws itself. A reaction is a
plain function over the state, not an `.on_X()` handler: the optional last argument is an
`UpdateFn<State>`, `void(State&, const InputEvent&)`. `app()` blocks until the window is closed.

## app<State>()

```cpp
template <typename State>
using UpdateFn = std::function<void(State&, const InputEvent&)>;

template <typename State>
void app(std::string_view title, State initial,
         std::function<void(Ui<State>&)> view, UpdateFn<State> update = {});
```

Internally:
1. Creates a `Backend` (defaults to software) and its window.
2. Runs the view lambda in a `Ui<State>` context to build the first snapshot.
3. Runs the backend on the calling thread (`SDL_Init` and the event pump must stay on it), and the
   logic thread's `stdexec::run_loop` on a worker.
4. Each `WindowEvent` is scheduled onto that loop: the update function, when given, sees it; the
   view lambda then runs again and a new snapshot is submitted.
5. On window close, finishes the loop and joins the logic thread.

## Low-Level API (app::App)

For advanced use cases, `app::App` provides direct control:

```cpp
app::App app({.title = "Hello", .width = 800, .height = 600});

app.run([](app::Frame& frame) {
    frame.filled_rect({10, 10, 200, 100}, core::Color::rgba(0, 120, 215));
});
```

This bypasses the MVU architecture — no state management, no event dispatch, no built-in components. The user works directly with `Frame` (DrawList wrapper). Useful for raw rendering, benchmarks, and tests.

## Ui<State>

```cpp
template <typename State>
class Ui {
public:
    const State* operator->() const;  // read-only state access
    const State& state() const;

    // Layout
    template <typename F> void row(F&& children);
    template <typename F> void column(F&& children);
    void spacer();

    // Escape hatch: what a leaf block draws
    Frame& frame();
};
```

There are no built-in components and no handler table: a block draws through `Frame`
(`filled_rect`, `rect_outline`, `text`, `clip_push`/`clip_pop`), and what the user does reaches the
model through the update function.

## Event-Driven Architecture

Both threads sleep at OS level when idle:

- **Render thread** blocks on `SDL_WaitEventTimeout` — woken by OS events or `SDL_EVENT_USER` from
  the logic thread.
- **Logic thread** runs a `stdexec::run_loop`, which the backend wakes by scheduling onto it.

## Event Dispatch Flow

```
User clicks at (x, y)
    → Backend: SDL_EVENT_MOUSE_BUTTON_DOWN
    → Backend → App: WindowEvent, scheduled onto the run_loop
    → Framework: the update function sees it (a hit test of its own, if the app wants one)
    → Framework: re-runs the view lambda over the state
    → Framework: submits the new snapshot to the backend
    → Backend: renders the new frame
```

The view lambda is functionally pure: the same state produces the same UI. The update function is
where state changes.

## Resolved Questions

- ~~Should `run()` accept a frame-rate hint?~~ **No.** The view runs again after every window
  event, and the backend presents at most one frame per refresh interval.
- ~~Should `Frame` expose the input queue?~~ **No.** Events reach the app through the update
  function, not polled by the user.
- ~~Should `App` support multiple windows?~~ **Deferred.**
- ~~Should `on_frame` receive events?~~ **No.** Events go to the update function, not to the view.

## Open Questions

- Animation: how does the framework handle animation-driven repaints (no input, but state changing over time)?
- Should `Ui<State>` place the widgets of the `ViewBuilder` layer (a button, a text field), or stay
  a drawing surface?
