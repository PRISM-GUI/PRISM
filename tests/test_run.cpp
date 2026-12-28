// app::run's settings: the struct the app names in `.settings` is saved on every change and
// loaded at start, with the window size when the struct has one.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/code_names.hpp>
#include <prism/app/picture_look.hpp>
#include <prism/app/run.hpp>
#include <prism/app/settings.hpp>

#include <chrono>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

using namespace prism;
namespace fs = std::filesystem;

// Named, not anonymous: Glaze's reflection under clang needs types with linkage.
namespace run_test {
struct Plain {
    core::Field<int> volume{3};
};
struct WithWindow {
    core::Field<int> volume{3};
    app::WindowGeometry window;
};
struct Tiny {
    core::Field<int> count{0};
    void view(app::ViewBuilder& vb) { vb.widget(count); }
};
struct Dial {
    core::Field<int> count{0};   // it starts where the Dial does
    void view(app::ViewBuilder& vb) { vb.widget(count); }
};
struct Bench {
    core::Field<bool> shown{false};
    core::Field<std::string> title{"Bench"};
    core::Field<int> hidden{1};
    Dial dial;
    Plain plain;   // without a view of its own
    void view(app::ViewBuilder& vb) {
        vb.widget(title);
        vb.visible_if(shown, [&] { vb.widget(hidden); });
        vb.block(dial);
        vb.block(plain);
    }
};
} // namespace run_test

namespace {
std::string read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}
} // namespace

TEST_CASE("the settings folder is named after the title unless told otherwise") {
    CHECK(app::run_detail::settings_name({.title = "PRISM Synth Rack"}) == "prism-synth-rack");
    CHECK(app::run_detail::settings_name({.title = "Lab  Bench & DAQ"}) == "lab-bench-daq");
    CHECK(app::run_detail::settings_name({.title = "X", .name = "custom"}) == "custom");
}

TEST_CASE("a settings struct with a window size hands it over; one without has none") {
    run_test::Plain plain;
    run_test::WithWindow with;
    CHECK(app::SavedSettings{&plain}.window == nullptr);
    CHECK(app::SavedSettings{&with}.window == &with.window);
    CHECK_FALSE(app::SavedSettings{}.open);   // no settings: nothing saved
}

TEST_CASE("opened settings load what the file had, and save each change") {
    const fs::path file = fs::temp_directory_path() / "prism_test_run" / "settings.toml";
    fs::remove_all(file.parent_path());
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "volume = 7\n";

    run_test::Plain plain;
    {
        const auto keep = app::SavedSettings{&plain}.open(file);
        CHECK(plain.volume.get() == 7);
        plain.volume.set(9);
    }   // closing writes what is pending
    CHECK(read_file(file).find("volume = 9") != std::string::npos);
}

TEST_CASE("app::run with quit_after closes itself and returns 0, well under 10 s") {
    run_test::Tiny model;
    app::AppConfig cfg{.title = "prism test quit_after"};
    cfg.quit_after = std::chrono::milliseconds(200);

    // If run() never returns (quit_after not acted on yet), fail this binary after 20 s instead
    // of hanging the whole suite; with the quit working, run() returns after ~200 ms.
    const auto returned = std::make_shared<std::atomic<bool>>(false);
    std::thread([returned] {
        std::this_thread::sleep_for(std::chrono::seconds(20));
        if (!returned->load(std::memory_order_acquire)) std::_Exit(1);
    }).detach();

    const auto start = std::chrono::steady_clock::now();
    const int rc = app::run(model, cfg);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    returned->store(true, std::memory_order_release);

    CHECK(rc == 0);
    CHECK(elapsed < std::chrono::seconds(10));
}

namespace {
void set_variable(const char* name, const std::string& value) {   // empty: unset
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    value.empty() ? unsetenv(name) : setenv(name, value.c_str(), 1);
#endif
}

// The width and height of a PNG, from its first chunk; {0, 0} for no PNG.
std::pair<unsigned, unsigned> png_size(const std::string& bytes) {
    if (bytes.size() < 24 || bytes.compare(1, 3, "PNG") != 0) return {0, 0};
    auto number = [&](std::size_t at) {
        unsigned value = 0;
        for (std::size_t i = at; i < at + 4; ++i) value = value << 8 | static_cast<unsigned char>(bytes[i]);
        return value;
    };
    return {number(16), number(20)};
}
} // namespace

TEST_CASE("PRISM_SCREENSHOT writes the picture of the still window, and the app ends by itself") {
    const fs::path folder = fs::temp_directory_path() / "prism_test_picture";
    fs::remove_all(folder);
    fs::create_directories(folder);
    run_test::Tiny model;
    const app::AppConfig cfg{.title = "prism test picture", .width = 320, .height = 200, .quit_after = std::chrono::seconds(20)};

    const auto start = std::chrono::steady_clock::now();
    set_variable("PRISM_SCREENSHOT", (folder / "window.png").string());
    CHECK(app::run(model, cfg) == 0);
    CHECK(png_size(read_file(folder / "window.png")) == std::pair{320u, 200u});

    set_variable("PRISM_SCREENSHOT", (folder / "no such folder" / "window.png").string());
    CHECK(app::run(model, cfg) == 0);   // said on stderr; the app ends all the same
    set_variable("PRISM_SCREENSHOT", "");
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(15));
    fs::remove_all(folder);
}

TEST_CASE("PRISM_SCREENSHOT_SIZE and _THEME say how the window looks in its picture, whatever the app chose") {
    const fs::path file = fs::temp_directory_path() / "prism_test_look.png";
    run_test::Tiny model;
    std::vector<bool> dark;
    auto drawn = [&](const std::string& size, const std::string& theme) {
        fs::remove(file);
        set_variable("PRISM_SCREENSHOT_SIZE", size);
        set_variable("PRISM_SCREENSHOT_THEME", theme);
        set_variable("PRISM_SCREENSHOT", file.string());
        app::run(model, {.width = 320, .height = 200, .quit_after = std::chrono::seconds(20)}, [&](app::AppContext& ctx) {
            ctx.on_theme_change([&](const ui::Theme& now) { dark.push_back(now.is_dark()); });
            ctx.set_theme(ui::light_theme());
        });
        for (const char* name : {"PRISM_SCREENSHOT", "PRISM_SCREENSHOT_SIZE", "PRISM_SCREENSHOT_THEME"}) set_variable(name, "");
        return png_size(read_file(file));
    };
    CHECK(drawn("500x400", "dark") == std::pair{500u, 400u});
    CHECK(std::exchange(dark, {}) == std::vector{true});
    CHECK(drawn("wide", "") == std::pair{320u, 200u});
    CHECK(std::exchange(dark, {}) == std::vector{false});
    fs::remove(file);
}

TEST_CASE("PRISM_SCREENSHOT_WIDGETS lists the widgets of the picture, with their places and their names in the code") {
    const fs::path folder = fs::temp_directory_path() / "prism_test_widgets";
    fs::remove_all(folder);
    fs::create_directories(folder);
    run_test::Bench model;
    set_variable("PRISM_SCREENSHOT", (folder / "window.png").string());
    set_variable("PRISM_SCREENSHOT_WIDGETS", (folder / "widgets.json").string());
    CHECK(app::code_names() != nullptr);
    app::run(model, {.width = 320, .height = 200, .quit_after = std::chrono::seconds(20)});
    set_variable("PRISM_SCREENSHOT", "");
    CHECK(app::code_names() == nullptr);   // a list goes with a picture
    set_variable("PRISM_SCREENSHOT_WIDGETS", "");

    const std::string list = read_file(folder / "widgets.json");
    CAPTURE(list);
    CHECK(list.starts_with("{\"width\": 320, \"height\": 200, \"widgets\": ["));
#if __cpp_impl_reflection
    std::size_t at = 0;
    for (const char* name : {"\"Bench\"", "\"Bench::title\"", "\"Bench::dial\"", "\"Dial::count\"", "\"Bench::plain\"", "\"Plain::volume\""}) {
        const auto found = list.find(name, at);
        CAPTURE(name);
        REQUIRE(found != std::string::npos);   // in their order on the screen, a part before what it holds
        at = found;
    }
    CHECK(list.find("hidden") == std::string::npos);
#endif
    fs::remove_all(folder);
}

TEST_CASE("the look of a picture is read from words that all parse, and only for a picture") {
    using app::picture_look;
    CHECK(picture_look("a.png", "900x600", "light") == app::PictureLook{std::pair{900, 600}, false});
    CHECK(picture_look("a.png", nullptr, "dark") == app::PictureLook{std::nullopt, true});
    CHECK(picture_look(nullptr, "900x600", "light") == app::PictureLook{});
    CHECK(picture_look("", "900x600", "light") == app::PictureLook{});
    for (const char* size : {"", "900", "900x", "x600", "900x600x3", "-900x600", "9x9", "99999x600", "900 x 600"})
        CHECK(picture_look("a.png", size, "blue") == app::PictureLook{});
}

TEST_CASE("PRISM_SCREENSHOT does not wait for an app that never is still") {
    run_test::Tiny model;
    const fs::path file = fs::temp_directory_path() / "prism_test_restless.png";
    fs::remove(file);
    set_variable("PRISM_SCREENSHOT", file.string());
    app::run(model, {.width = 200, .height = 100, .quit_after = std::chrono::seconds(20)}, [&model](app::AppContext& ctx) {
        ctx.clock().add([&model](ui::AnimationClock::time_point) { model.count.set(model.count.get() + 1); return true; });
    });
    set_variable("PRISM_SCREENSHOT", "");
    CHECK(png_size(read_file(file)) == std::pair{200u, 100u});
    fs::remove(file);
}

TEST_CASE("run_detail::quit_after_from_env parses PRISM_QUIT_AFTER_MS, ignores what does not parse") {
    using namespace std::chrono;
    CHECK_FALSE(app::run_detail::quit_after_from_env(nullptr).has_value());
    CHECK_FALSE(app::run_detail::quit_after_from_env("").has_value());
    CHECK_FALSE(app::run_detail::quit_after_from_env("abc").has_value());
    CHECK_FALSE(app::run_detail::quit_after_from_env("-5").has_value());
    CHECK_FALSE(app::run_detail::quit_after_from_env("250ms").has_value());
    const auto parsed = app::run_detail::quit_after_from_env("250");
    REQUIRE(parsed.has_value());
    CHECK(*parsed == milliseconds(250));
}
