#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/backends/software_backend.hpp>

#include <SDL3/SDL.h>

#include <atomic>
#include <mutex>
#include <type_traits>
#include <vector>
#include <chrono>
#include <thread>

namespace prism::core {} namespace prism::render {} namespace prism::input {}
namespace prism::ui {} namespace prism::app {} namespace prism::plot {}
namespace prism {
using namespace core; using namespace render; using namespace input;
using namespace ui; using namespace app; using namespace plot;
}

namespace {

void push_motion(SDL_WindowID window_id, float x, float y) {
    SDL_Event ev{};
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.windowID = window_id;
    ev.motion.x = x;
    ev.motion.y = y;
    SDL_PushEvent(&ev);
}

// Re-pushes the motion while polling: under a real X server (Xvfb on CI) the pointer's
// own enter/motion events race the synthetic one and can overwrite or coalesce away a
// single push, so one push is not a reliable stimulus.
bool hover_until(prism::backends::SdlWindow& win, SDL_WindowID window_id, float x, float y,
                 prism::CursorShape expected) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    while (std::chrono::steady_clock::now() < deadline) {
        push_motion(window_id, x, y);
        if (win.cursor() == expected) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

} // namespace

TEST_CASE("SoftwareBackend sets a resize cursor when the mouse hovers a custom-chrome window edge") {
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 300, .height = 300,
                                           .decoration = prism::DecorationMode::Custom});
    auto& sdl_win = static_cast<prism::backends::SdlWindow&>(window);

    // backend.run() drives SDL's window creation and event pump, which on macOS must happen
    // on the process's real main thread (AppKit requirement) -- so it runs here, and the
    // test's own injection/assertions move to a worker thread instead.
    std::thread driver([&] {
        backend.wait_ready();
        auto window_id = SDL_GetWindowID(sdl_win.sdl_window());

        // left edge, well below the title bar
        CHECK(hover_until(sdl_win, window_id, 2.f, 150.f, prism::CursorShape::ResizeEW));

        backend.quit();
    });

    backend.run([](const prism::WindowEvent&) {});
    driver.join();
}

TEST_CASE("SoftwareBackend sets a diagonal resize cursor when the mouse hovers a corner") {
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 300, .height = 300,
                                           .decoration = prism::DecorationMode::Custom});
    auto& sdl_win = static_cast<prism::backends::SdlWindow&>(window);

    std::thread driver([&] {
        backend.wait_ready();
        auto window_id = SDL_GetWindowID(sdl_win.sdl_window());

        // top-left corner
        CHECK(hover_until(sdl_win, window_id, 2.f, 2.f, prism::CursorShape::ResizeNWSE));

        backend.quit();
    });

    backend.run([](const prism::WindowEvent&) {});
    driver.join();
}

TEST_CASE("SoftwareBackend forwards MouseMove and leaves the cursor alone when the mouse is over client content") {
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 300, .height = 300,
                                           .decoration = prism::DecorationMode::Custom});
    auto& sdl_win = static_cast<prism::backends::SdlWindow&>(window);

    std::atomic<int> mouse_move_count{0};
    std::thread driver([&] {
        backend.wait_ready();
        auto window_id = SDL_GetWindowID(sdl_win.sdl_window());

        // left edge — chrome-owned, not forwarded
        CHECK(hover_until(sdl_win, window_id, 2.f, 150.f, prism::CursorShape::ResizeEW));

        push_motion(window_id, 150.f, 150.f); // client area — forwarded, cursor untouched by chrome
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
        while (mouse_move_count.load(std::memory_order_acquire) == 0 &&
               std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));

        CHECK(mouse_move_count.load(std::memory_order_acquire) >= 1);
        CHECK(sdl_win.cursor() == prism::CursorShape::ResizeEW); // chrome layer never touched it back

        backend.quit();
    });

    backend.run([&](const prism::WindowEvent& we) {
        if (std::holds_alternative<prism::MouseMove>(we.event))
            mouse_move_count.fetch_add(1, std::memory_order_release);
    });
    driver.join();
}

TEST_CASE("SoftwareBackend coalesces a burst of queued motion events into far fewer dispatches") {
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 300, .height = 300,
                                           .decoration = prism::DecorationMode::Custom});
    auto& sdl_win = static_cast<prism::backends::SdlWindow&>(window);

    // The burst is pushed from the backend's own thread, inside the callback of the first move:
    // the backend drains nothing until the callback returns, so the whole burst is queued before
    // draining starts. Pushed from another thread, a loaded machine pauses that thread mid-burst
    // and the backend drains the moves one by one.
    constexpr int burst = 200;
    std::atomic<int> mouse_move_count{0};
    std::thread driver([&] {
        backend.wait_ready();
        // Client area (y=150, well below the title bar): every move reaches the "forward as
        // MouseMove" path, not the chrome/resize early-outs -- same zone as the test above.
        push_motion(SDL_GetWindowID(sdl_win.sdl_window()), 100.f, 150.f);

        // Wait for the dispatched count to stop changing (the whole burst has been drained and
        // processed) rather than guessing a fixed sleep duration.
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
        int last = -1, stable_ticks = 0;
        while (std::chrono::steady_clock::now() < deadline) {
            int now = mouse_move_count.load(std::memory_order_acquire);
            if (now == last) {
                if (++stable_ticks >= 5) break;
            } else {
                stable_ticks = 0;
                last = now;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }

        int dispatched = mouse_move_count.load(std::memory_order_acquire) - 1;   // not the first
        CHECK(dispatched >= 1);
        // Coalescing should collapse this burst to a small handful of dispatches, not merely
        // "fewer than the absolute max by chance" -- a loose `< burst` bound passed even against
        // the pre-fix code (194/200 got through with zero coalescing), so it proved nothing.
        CHECK(dispatched < burst / 4);

        backend.quit();
    });

    backend.run([&](const prism::WindowEvent& we) {
        if (!std::holds_alternative<prism::MouseMove>(we.event)) return;
        if (mouse_move_count.fetch_add(1, std::memory_order_release) == 0)
            for (int i = 1; i <= burst; ++i)
                push_motion(SDL_GetWindowID(sdl_win.sdl_window()), 100.f + static_cast<float>(i), 150.f);
    });
    driver.join();
}

namespace {
// Moves into the content first (a leave needs a prior entry), then pushes `ev`.
bool push_until(std::atomic<bool>& seen, SDL_WindowID window_id, const SDL_Event& ev) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    while (std::chrono::steady_clock::now() < deadline) {
        push_motion(window_id, 150.f, 150.f);
        SDL_Event copy = ev;
        SDL_PushEvent(&copy);
        if (seen.load()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return seen.load();
}

bool is_mouse_leave(const prism::WindowEvent& we) { return std::holds_alternative<prism::MouseLeave>(we.event); }
}

TEST_CASE("SoftwareBackend reports the pointer leaving the window") {
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 300, .height = 300});
    auto& sdl_win = static_cast<prism::backends::SdlWindow&>(window);
    std::atomic<bool> left{false};

    std::thread driver([&] {
        backend.wait_ready();
        SDL_Event ev{};
        ev.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
        ev.window.windowID = SDL_GetWindowID(sdl_win.sdl_window());
        CHECK(push_until(left, SDL_GetWindowID(sdl_win.sdl_window()), ev));
        backend.quit();
    });

    backend.run([&](const prism::WindowEvent& we) { if (is_mouse_leave(we)) left = true; });
    driver.join();
}

TEST_CASE("SoftwareBackend: moving onto a custom title bar leaves the content") {
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 300, .height = 300,
                                           .decoration = prism::DecorationMode::Custom});
    auto& sdl_win = static_cast<prism::backends::SdlWindow&>(window);
    std::atomic<bool> left{false};

    std::thread driver([&] {
        backend.wait_ready();
        SDL_Event ev{};
        ev.type = SDL_EVENT_MOUSE_MOTION;
        ev.motion.windowID = SDL_GetWindowID(sdl_win.sdl_window());
        ev.motion.x = 150.f;
        ev.motion.y = 10.f;   // inside the title bar, away from its buttons
        CHECK(push_until(left, SDL_GetWindowID(sdl_win.sdl_window()), ev));
        backend.quit();
    });

    backend.run([&](const prism::WindowEvent& we) { if (is_mouse_leave(we)) left = true; });
    driver.join();
}

TEST_CASE("SoftwareBackend: a move queued before going onto the title bar is not delivered after the leave") {
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 300, .height = 300,
                                           .decoration = prism::DecorationMode::Custom});
    auto& sdl_win = static_cast<prism::backends::SdlWindow&>(window);
    std::mutex m;
    std::vector<int> kinds;   // 0 move, 1 leave

    std::thread driver([&] {
        backend.wait_ready();
        auto id = SDL_GetWindowID(sdl_win.sdl_window());
        for (int round = 0; round < 20; ++round) {   // back to back: one pump batch, so the move is coalesced
            push_motion(id, 150.f, 150.f);
            push_motion(id, 150.f, 10.f);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        backend.quit();
    });

    backend.run([&](const prism::WindowEvent& we) {
        std::lock_guard l(m);
        if (std::holds_alternative<prism::MouseMove>(we.event)) kinds.push_back(0);
        if (is_mouse_leave(we)) kinds.push_back(1);
    });
    driver.join();
    REQUIRE_FALSE(kinds.empty());
    CHECK(kinds.back() == 1);   // the pointer ended on the title bar: the last word is a leave
}

TEST_CASE("SoftwareBackend stamps each event with the frame on screen") {
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 300, .height = 300});
    auto& sdl_win = static_cast<prism::backends::SdlWindow&>(window);
    auto frame = std::make_shared<prism::SceneSnapshot>();
    frame->viewport = prism::Size{prism::Width{300}, prism::Height{300}};
    std::atomic<bool> stamped{false};
    std::atomic<bool> seen{false};

    std::thread driver([&] {
        backend.wait_ready();
        backend.submit(window.id(), frame);
        backend.wake();
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
        while (!seen && std::chrono::steady_clock::now() < deadline) {
            if (auto st = backend.present_stats(window.id()); st && st->present_count > 0)
                push_motion(SDL_GetWindowID(sdl_win.sdl_window()), 50.f, 50.f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        backend.quit();
    });

    backend.run([&](const prism::WindowEvent& we) {
        if (!std::holds_alternative<prism::MouseMove>(we.event)) return;
        seen = true;
        stamped = we.shown.get() == frame.get();
    });
    driver.join();
    REQUIRE(seen);
    CHECK(stamped);
}

TEST_CASE("SoftwareBackend: a file dialog that cannot open answers with an error, not silence") {
    SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "no-such-driver");   // never shows a real dialog
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 300, .height = 300});
    std::atomic<bool> answered{false};
    prism::app::FileDialogResult result;
    std::mutex m;

    std::thread driver([&] {
        backend.wait_ready();
        CHECK(backend.platform_services());
        if (!backend.platform_services()) return backend.quit();   // a REQUIRE here would abort
        backend.platform_services()->show_file_dialog(
            window.id(), {.kind = prism::app::FileDialogKind::Open, .title = "Open", .filters = {{"Text", "txt"}}, .start = {}},
            [&](prism::app::FileDialogResult r) {
                std::lock_guard l(m);
                result = std::move(r);
                answered = true;
            });
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
        while (!answered && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        backend.quit();
    });
    backend.run([](const prism::WindowEvent&) {});
    driver.join();
    SDL_ResetHint(SDL_HINT_FILE_DIALOG_DRIVER);
    REQUIRE(answered);
    std::lock_guard l(m);
    CHECK(result.paths.empty());
    CHECK_FALSE(result.error.empty());
}

namespace {
void push_drop(SDL_EventType type, SDL_WindowID w, const char* data, float x = 40.f, float y = 50.f) {
    SDL_Event ev{};
    ev.type = type;
    ev.drop.windowID = w;
    ev.drop.x = x;
    ev.drop.y = y;
    ev.drop.data = data;
    SDL_PushEvent(&ev);
}
}

TEST_CASE("SoftwareBackend: the files of one drop arrive together, with where they were dropped") {
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 300, .height = 300});
    auto& sdl_win = static_cast<prism::backends::SdlWindow&>(window);
    std::mutex m;
    std::vector<prism::FileDrop> drops;
    std::vector<prism::TextDrop> texts;
    std::atomic<int> seen{0};

    std::thread driver([&] {
        backend.wait_ready();
        auto w = SDL_GetWindowID(sdl_win.sdl_window());
        push_drop(SDL_EVENT_DROP_BEGIN, w, nullptr);
        push_drop(SDL_EVENT_DROP_FILE, w, "/tmp/a.txt");
        push_drop(SDL_EVENT_DROP_FILE, w, "/tmp/b.txt");
        push_drop(SDL_EVENT_DROP_COMPLETE, w, nullptr);
        push_drop(SDL_EVENT_DROP_BEGIN, w, nullptr);
        push_drop(SDL_EVENT_DROP_TEXT, w, "dropped words");
        push_drop(SDL_EVENT_DROP_COMPLETE, w, nullptr);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
        while (seen < 2 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        backend.quit();
    });
    backend.run([&](const prism::WindowEvent& we) {
        std::lock_guard l(m);
        if (auto* f = std::get_if<prism::FileDrop>(&we.event)) { drops.push_back(*f); ++seen; }
        if (auto* t = std::get_if<prism::TextDrop>(&we.event)) { texts.push_back(*t); ++seen; }
    });
    driver.join();
    REQUIRE(drops.size() == 1);
    CHECK(drops[0].paths == std::vector<std::string>{"/tmp/a.txt", "/tmp/b.txt"});
    CHECK(drops[0].position.x.raw() == doctest::Approx(40.f));
    REQUIRE(texts.size() == 1);
    CHECK(texts[0].text == "dropped words");
}

TEST_CASE("SoftwareBackend: a wheel turned with Ctrl held carries Ctrl in its mods") {
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 300, .height = 300});
    auto& sdl_win = static_cast<prism::backends::SdlWindow&>(window);
    std::atomic<bool> seen{false};
    std::atomic<std::uint16_t> mods{0};

    std::thread driver([&] {
        backend.wait_ready();
        SDL_SetModState(SDL_KMOD_LCTRL);
        SDL_Event ev{};
        ev.type = SDL_EVENT_MOUSE_WHEEL;
        ev.wheel.windowID = SDL_GetWindowID(sdl_win.sdl_window());
        ev.wheel.y = 1.f;
        ev.wheel.mouse_x = 40.f;
        ev.wheel.mouse_y = 50.f;
        CHECK(push_until(seen, SDL_GetWindowID(sdl_win.sdl_window()), ev));
        backend.quit();
    });
    backend.run([&](const prism::WindowEvent& we) {
        if (auto* ms = std::get_if<prism::MouseScroll>(&we.event)) {
            mods = ms->mods;
            seen = true;
        }
    });
    driver.join();
    SDL_SetModState(SDL_KMOD_NONE);
    CHECK((mods.load() & prism::mods::ctrl) != 0);
}

TEST_CASE("another mono font: another measurer, and the windows are drawn again") {
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 200, .height = 100});
    const auto until = [](auto holds) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!holds() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        return holds();
    };
    std::thread driver([&] {
        backend.wait_ready();
        auto snap = std::make_shared<prism::SceneSnapshot>();
        snap->viewport = prism::Size{prism::Width{200}, prism::Height{100}};
        snap->overlay.text("iii", prism::Point{prism::X{5}, prism::Y{5}}, 14.f, prism::Color::rgba(255, 255, 255));
        backend.submit(window.id(), snap);
        backend.wake();
        const auto presents = [&] { return backend.present_stats(window.id()).value_or(prism::PresentStats{}).present_count; };
        CHECK(until([&] { return presents() > 0; }));
        const auto* before = backend.text_measurer();
        const auto width = [&](const char* text) { return backend.text_measurer()->width(text, 14.f, prism::render::FontRole::Mono); };
        CHECK(width("iii") == width("MMM"));
        const auto drawn = presents();
        CHECK_FALSE(backend.set_mono_font("/nonexistent/font.ttf"));
        CHECK(backend.text_measurer() == before);
        CHECK(backend.set_mono_font(PRISM_TEST_UI_FONT_PATH));
        CHECK(backend.text_measurer() != before);
        CHECK(width("iii") < width("MMM"));
        CHECK(until([&] { return presents() > drawn; }));
        CHECK(backend.set_mono_font(""));
        CHECK(width("iii") == width("MMM"));
        backend.quit();
    });
    backend.run([](const prism::WindowEvent&) {});
    driver.join();
}

TEST_CASE("zoomed, a window holds less, and the pointer is where the content was laid out") {
    prism::backends::SoftwareBackend backend{{}};
    auto& window = backend.create_window({.width = 400, .height = 300,
                                           .decoration = prism::DecorationMode::Custom});
    auto& sdl_win = static_cast<prism::backends::SdlWindow&>(window);
    const float bar = prism::WindowChrome::title_bar_h.raw();

    std::mutex mutex;
    std::vector<prism::InputEvent> seen;
    auto last = [&]<typename T>(auto matches, std::type_identity<T>) {
        std::lock_guard<std::mutex> lk(mutex);
        for (auto& ev : seen)
            if (auto* e = std::get_if<T>(&ev); e && matches(*e)) return true;
        return false;
    };
    auto until = [](auto holds) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!holds() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        return holds();
    };
    std::thread driver([&] {
        backend.wait_ready();
        backend.set_zoom(2.f);
        CHECK(until([&] {
            return last([&](const prism::WindowResize& r) { return r.width == 200 && r.height == 150 - static_cast<int>(bar); },
                        std::type_identity<prism::WindowResize>{});
        }));
        CHECK(window.size() == std::pair{200, 150});
        auto window_id = SDL_GetWindowID(sdl_win.sdl_window());
        CHECK(until([&] {
            push_motion(window_id, 200.f, 200.f);
            return last([&](const prism::MouseMove& m) {
                return m.position.x.raw() == 100.f && m.position.y.raw() == 100.f - bar;
            }, std::type_identity<prism::MouseMove>{});
        }));
        // The title bar is drawn twice as high, and still the window's own.
        CHECK(sdl_win.zone_at(100, static_cast<int>(1.5f * bar)) == prism::WindowChrome::HitZone::TitleBar);

        auto* panel = static_cast<prism::backends::SdlWindow*>(backend.request_window({.width = 100, .height = 80}));
        REQUIRE(panel);
        CHECK(panel->size() == std::pair{100, 80});
        int w = 0, h = 0;
        SDL_GetWindowSize(panel->sdl_window(), &w, &h);
        CHECK(std::pair{w, h} == std::pair{200, 160});
        backend.quit();
    });

    backend.run([&](const prism::WindowEvent& we) {
        std::lock_guard<std::mutex> lk(mutex);
        seen.push_back(we.event);
    });
    driver.join();
}
