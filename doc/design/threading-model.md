# Threading Model

## Overview

PRISM uses a strict separation between application threads and the render thread. They share no mutable state. Communication flows through two mechanisms:

- **Atomic cell** — publishes a complete immutable `SceneSnapshot` (latest wins, intermediates dropped). It is `std::atomic<std::shared_ptr<T>>` where the library has it, and a mutex-guarded stand-in on libc++ and Emscripten (`include/prism/core/atomic_cell.hpp`).
- **stdexec `run_loop`** — the application thread's event loop and scheduler. The render thread schedules input events onto the app thread via `exec::start_detached(schedule(sched) | then(...))`.

A framebuffer target (`platform::run`) hands its frames over another way: four snapshot slots rebuilt in place, under a mutex and a condition variable (`src/platform/frame_runtime.cpp`).

On the desktop both threads are **event-driven** — they block at OS level when idle and wake only when there is work to do. A framebuffer target's runtime polls the touch panel every 16 ms, so its render thread wakes that often.

> **Note:** The original `mpsc_queue` + `atomic_wait` mechanism for input forwarding was replaced by stdexec `run_loop` scheduling. See [stdexec-integration.md](stdexec-integration.md) for details.

## Thread Roles

```
Logic (app) thread                    Render thread
──────────────────                    ─────────────
  stdexec run_loop (blocks)             SDL_Init + create windows
  ← input scheduled onto run_loop       SDL_WaitEventTimeout (FramePacer clock)
  route event → widget → field.set()    map SDL event → InputEvent, schedule on app
  on_change() callbacks                 load latest SceneSnapshot
  build SceneSnapshot                   render it (SDL_Renderer)
  publish via atomic_cell + wake()      present, at most once per refresh interval
```

- **Application threads**: any number, any cadence. Own all model/business logic. Never touch rendering state.
- **Render thread**: single thread that owns the SDL window, pumps OS events, drives the frame loop. Reads the latest snapshot after handling events. Delivers each event to the app and does nothing else with it. Initialises SDL (`SDL_Init` must be on this thread — SDL3 requirement).
- **Thread pool** (future): render thread may dispatch tile rasterisation to a pool. Tiles are independent — no shared mutable state between jobs.

## Wake Mechanisms

| Direction | Mechanism | When |
|-----------|-----------|------|
| Render → App | schedule onto the app's stdexec `run_loop` | After mapping any SDL event to an `InputEvent` |
| App → Render | `backend.wake()` (`SDL_PushEvent(SDL_EVENT_USER)`) | After publishing a new snapshot |
| Any thread → App | `AppContext::post(fn)`: on the logic thread it runs at once, from another thread it is queued and the loop woken | Worker results, Python mutations |
| Shutdown | Both mechanisms + `running_ = false` | On `quit()` or `WindowClose` |

**Worker-thread state.** `Shared<T>::set()` and `Channel<T>::send()` call a *waker* when a value
becomes pending (once per drain cycle, not per call). `model_app` binds `AppContext::waker()` into
every `Shared`/`Channel` the widget tree drains (the ones a view shows). The waker queues an empty
task on the logic thread, whose drain runs `drain_shared()` and publishes — so an idle app wakes
for worker data and otherwise sleeps. Anything else goes through `ctx.receive(x, callback)`: it
observes `x` and binds a waker that posts a drain of `x` alone, so no model lists it in a `drain()`.
All cross-thread enqueues go through one gate that `model_app` closes before `run_loop::finish()`,
so a waker or `post()` that outlives the app is a no-op. Python's `PostHandle` path posts through
that gate too (`AppContext::PostHandle::if_open`), so a post racing the app's end either reached the
loop before it finished or was refused, never scheduled on it after.

One turn of the logic thread runs the posts that were queued when it began, publishes, and queues
the next turn behind whatever else waits (the animation clock's tick, input). It never loops on the
spot: a producer faster than the logic thread would keep the queue full forever, and nothing else
would run again (`tests/test_mutation_queue.cpp`, the starvation case).

A post from Python queues a turn of its own instead, and a turn that finds nothing left does nothing. So
a call keeps its place among the input its thread asks for next: `document.set_caret(...)` then
`prism.paste()` pastes at the new caret, even when the app was busy
(`python/tests/test_line_edits.py`).

## Startup Handshake

The render thread sets the backend's `ready_` (atomic bool + notify) after `SDL_Init` and window creation (`SoftwareBackend::run`). `model_app` waits on it through `backend.wait_ready()` before producing the first frame. This ensures `SDL_PushEvent` is safe to call from the app thread.

## Snapshot Handoff

Via `atomic_cell<SceneSnapshot>`:

- Application builds a new snapshot, calls `cell.store(snapshot)`.
- Render thread calls `cell.load()` after handling events — gets a `shared_ptr<const SceneSnapshot>`.
- If the application publishes faster than rendering, intermediate snapshots are silently dropped.
- If the application hasn't published, the render thread re-uses the previous snapshot.

The snapshot handoff is a `shared_ptr` swap in a per-window slot; where the library has no `std::atomic<std::shared_ptr>`, a mutex makes it. `SoftwareBackend`'s `windows_` map is guarded by `windows_mutex_` — pragmatic, not on the hot snapshot path.

## Input Event Flow

OS events are captured by the render thread (which owns the SDL window) and forwarded to the app thread via stdexec `run_loop` scheduling (`exec::start_detached(schedule(sched) | then(...))` from `backend.run()`):

- Render thread handles SDL events via `SDL_WaitEvent`, maps to `InputEvent`, and schedules dispatch directly onto the app `run_loop`.
- App thread's `run_loop` drains and performs hit testing / dispatch.
- The render thread never interprets input — it only forwards. The prior `mpsc_queue<InputEvent>` + `atomic_wait` path is removed (see stdexec-integration.md).

## Shutdown

`std::atomic<bool> running_` is shared between threads. Either side can set it to `false`:
- **App-initiated** (`quit()`): sets `running_ = false`, wakes both threads.
- **OS-initiated** (`SDL_EVENT_QUIT`): render thread sets `running_ = false`, pushes `WindowClose`, wakes app thread.

After the app loop exits, it pushes an `SDL_EVENT_USER` to ensure the render thread exits `SDL_WaitEvent`, then joins.

## Invariants

- The render thread **never blocks** on application threads.
- Application threads **never block** on the render thread, except at the startup handshake and in `request_window`, which waits up to two seconds for a new window.
- No mutex is held across a frame boundary.
- All data crossing the thread boundary is immutable once published.
- The render thread calls into the app only to deliver an event (`deliver`, which routes it). It never touches the model.
- On the desktop both threads sleep at OS level when idle. A framebuffer target's runtime polls the touch panel every 16 ms.

## Animations

A running animation keeps frames coming without input: while the animation clock is active,
`model_app` schedules a tick on the logic thread (`schedule_tick`), which advances the clock and
publishes. Once the clock is idle, ticks stop and the app sleeps again.

## Open Questions

- Snapshot pooling/recycling strategy (avoid allocation per frame).
- Thread pool integration — stdexec `static_thread_pool` or custom scheduler for parallel tile rasterisation.

