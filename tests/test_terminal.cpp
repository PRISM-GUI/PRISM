// term::Terminal in a window: what it draws, sends, scrolls and copies. The fake measurer makes
// every cell 10 x 20 px; the window shows 20 columns and 5 rows.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/model_app.hpp>
#include <prism/app/headless_window.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/terminal/terminal.hpp>

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using term::GridSize;
using term::Terminal;

namespace {
struct Fixed : ui::TextMeasurer {
    // Bold letters are a little wider than a cell, as those of real fonts often are.
    float width(std::string_view s, float, render::FontStyle f) const override { return (f.bold ? 11.f : 10.f) * static_cast<float>(s.size()); }
    float line_height(float, render::FontStyle) const override { return 20.f; }
};
struct Copied : ui::Clipboard {
    mutable std::string text;
    void set_text(std::string utf8) const override { text = std::move(utf8); }
};
struct Opened : ui::UrlOpener {
    mutable std::string url;
    void open(std::string u) const override { url = std::move(u); }
};

struct Closable {
    std::optional<Terminal> term{std::in_place, term::TerminalOptions{.padding = 0.f}};
    void view(app::ViewBuilder& vb) { vb.block(*term); }
};

struct Rig {
    struct Model {
        Terminal term{{.scrollback_lines = 100, .padding = 0.f}};
        void view(app::ViewBuilder& vb) { vb.block(term); }
    } model;
    Fixed fixed;
    Copied clip;
    Opened opened;
    std::string sent;
    std::vector<GridSize> sizes;
    app::WidgetTree tree{model};
    std::uint64_t version = 0;
    std::shared_ptr<const app::SceneSnapshot> snap;

    Terminal& term() { return model.term; }
    Rig() {
        term().on_input([this](std::string_view b) { sent += b; });
        term().on_resize([this](GridSize s) { sizes.push_back(s); });
        tree.set_text_measurer(&fixed);
        tree.set_clipboard(&clip);
        tree.set_url_opener(&opened);
        frame();
        tree.set_focused(id());
        frame();
    }
    WidgetId id() { return tree.leaf_ids().front(); }
    int wide = 200;
    void frame() { frame(wide, 100); }
    void frame(int w, int h) {
        snap = tree.build_snapshot(w, h, ++version);
        tree.clear_dirty();
    }
    void print(std::string_view s) { term().feed(s); term().read(); frame(); }
    void event(const InputEvent& ev) { app::widget_detail::route_event(tree, snap.get(), ev); frame(); }
    void key(std::int32_t k, std::uint16_t m = 0) { event(KeyPress{k, m}); }
    void type(const std::string& text) { key(text.back()); event(TextInput{text}); }   // a key comes before its letter
    void mouse(float x, float y, bool pressed, std::uint16_t m = 0) { event(MouseButton{Point{X{x}, Y{y}}, buttons::left, pressed, m}); }
    std::string take() { return std::exchange(sent, {}); }

    const std::vector<render::DrawCmd>& commands() {
        const ui::WidgetNode* n = &tree.root();
        while (!n->children.empty()) n = &n->children.front();
        return n->draws.commands;
    }
    // The text drawn at each row, left to right.
    std::string shown(int row) {
        std::string out;
        for (const auto& c : commands())
            if (const auto* t = std::get_if<render::TextCmd>(&c); t && t->origin.y.raw() == 20.f * static_cast<float>(row)) out += t->text;
        return out.substr(0, out.find_last_not_of(' ') + 1);
    }
    template <typename Cmd>
    int drawn() {
        return static_cast<int>(std::ranges::count_if(commands(), [](const auto& c) { return std::holds_alternative<Cmd>(c); }));
    }
};
} // namespace

TEST_CASE("Ctrl+Shift+F finds; the keys are the bar's until it closes or the terminal is clicked") {
    constexpr std::uint16_t ctrl_shift = mods::ctrl | mods::shift;
    Rig r;
    r.wide = 400;
    for (int i = 0; i < 30; ++i) r.print("row " + std::to_string(i) + "\r\n");
    const auto draws = [&](std::string_view text) {
        return std::ranges::any_of(r.commands(), [&](const auto& c) {
            const auto* t = std::get_if<render::TextCmd>(&c);
            return t && t->text == text;
        });
    };
    r.key(keys::f, ctrl_shift);
    r.type("row 1");
    CHECK(draws("11 of 11"));   // 1 and 10 to 19
    CHECK(draws("row 19"));     // scrolled to it
    r.key(keys::enter);
    CHECK(draws("10 of 11"));
    r.key(keys::enter, mods::shift);
    CHECK(draws("11 of 11"));
    r.event(Paste{"8\nmore"});   // its first line
    CHECK(draws("1 of 1"));
    r.key(keys::backspace);
    CHECK(draws("11 of 11"));
    CHECK(r.take().empty());
    r.mouse(5, 90, true);   // the terminal, beside the bar
    r.mouse(5, 90, false);
    r.type("x");
    CHECK(r.take() == "x");
    CHECK(draws("11 of 11"));   // still open
    r.key(keys::f, ctrl_shift);
    r.key(keys::escape);
    CHECK_FALSE(draws("11 of 11"));
    CHECK(r.take().empty());
    r.key(keys::escape);
    CHECK(r.take() == "\x1b");
    r.term().open_find();
    r.frame();
    CHECK(draws("11 of 11"));   // the last query again
}

TEST_CASE("the find bar's buttons, which a program having the mouse does not get") {
    Rig r;
    r.wide = 400;
    r.frame();
    r.print("a1 a2 a3\x1b[?1000h\x1b[?1006h");
    r.key(keys::f, mods::ctrl | mods::shift);
    r.type("a");
    r.take();
    const auto count = [&] {
        for (const auto& c : r.commands())
            if (const auto* t = std::get_if<render::TextCmd>(&c); t && t->text.contains(" of ")) return t->text;
        return std::string{"closed"};
    };
    const auto click = [&](float from_right) {
        r.mouse(400.f - from_right, 24, true);
        r.mouse(400.f - from_right, 24, false);
    };
    CHECK(count() == "3 of 3");
    click(80);
    CHECK(count() == "2 of 3");
    click(52);
    CHECK(count() == "3 of 3");
    click(24);
    CHECK(count() == "closed");
    CHECK(r.take().empty());
    click(24);
    CHECK_FALSE(r.take().empty());
}

TEST_CASE("a narrow terminal's find bar keeps its buttons") {
    Rig r;   // 200 wide
    r.key(keys::f, mods::ctrl | mods::shift);
    r.type("a");
    r.mouse(176, 24, true);   // the cross
    r.mouse(176, 24, false);
    r.type("b");
    CHECK(r.take() == "b");
}

TEST_CASE("the grid fits the space, and the program is told when that changes") {
    Rig r;
    REQUIRE(r.sizes.size() == 1);
    CHECK(r.sizes[0] == GridSize{20, 5});
    r.frame(100, 60);
    CHECK(r.sizes.back() == GridSize{10, 3});
    CHECK(r.term().size() == GridSize{10, 3});
    r.frame(100, 60);
    CHECK(r.sizes.size() == 2);
}

TEST_CASE("what a program prints is drawn; lines are drawn as shapes") {
    Rig r;
    r.print("hello\r\n\x1b[31mred\x1b[0m x");
    CHECK(r.shown(0) == "hello");
    CHECK(r.shown(1) == "red x");
    const int before = r.drawn<render::FilledRect>();
    r.print("\r\n\xE2\x94\x80\xE2\x94\x80z");
    CHECK(r.shown(2) == "z");
    CHECK(r.drawn<render::FilledRect>() == before + 4);   // two arms each
}

TEST_CASE("bold text keeps to its cells") {
    Rig r;
    r.print("\x1b[1mbold\x1b[0m: x");
    for (const auto& c : r.commands())
        if (const auto* t = std::get_if<render::TextCmd>(&c); t && t->text == "d") {
            CHECK(t->origin.x.raw() == 30.f);
            return;
        }
    FAIL("the last bold letter is not drawn at its own cell");
}

TEST_CASE("keys go to the program, Tab, Escape, Ctrl+C and Ctrl+W too") {
    Rig r;
    r.event(TextInput{"a"});
    CHECK(r.take() == "a");
    r.key(keys::enter);
    CHECK(r.take() == "\r");
    r.key(keys::tab);
    CHECK(r.take() == "\t");
    CHECK(r.tree.focused_id() == r.id());
    r.key(keys::escape);
    CHECK(r.take() == "\x1b");
    r.key(keys::c, mods::ctrl);
    CHECK(r.take() == "\x03");
    r.key('w', mods::ctrl);
    CHECK(r.take() == "\x17");
    r.key(keys::up);
    CHECK(r.take() == "\x1b[A");
}

#ifdef __APPLE__
TEST_CASE("Option types the characters it types in every other app") {
    Rig r;
    r.key('5', 0x0100);   // a French keyboard's {
    r.event(TextInput{"{"});
    CHECK(r.take() == "{");
    r.key(keys::left, 0x0100);
    CHECK(r.take() == "\x1b[1;3D");
    r.key('b', 0x0100 | mods::ctrl);
    CHECK(r.take() == "\x1b\x02");
}
#else
TEST_CASE("Alt+b is sent once, though the system also types its letter") {
    Rig r;
    r.key('b', 0x0100);   // left Alt
    r.event(TextInput{"b"});
    CHECK(r.take() == "\x1b" "b");
    r.event(TextInput{"b"});
    CHECK(r.take() == "b");
}
#endif

TEST_CASE("the app's keys are left to it") {
    Rig r;
    r.key(keys::p, mods::ctrl | mods::shift);
    r.key('`', mods::ctrl);
    r.key('w', mods::gui);
    CHECK(r.take().empty());
    r.key(keys::p, mods::ctrl);
    CHECK(r.take() == "\x10");
    r.term().set_app_keys({{keys::p, mods::ctrl}});
    r.key(keys::p, mods::ctrl);
    CHECK(r.take().empty());
}

TEST_CASE("the cursor blinks when the program asks, only where the keys go") {
    Rig r;
    const auto due = [&] { return r.tree.next_wake(); };
    const auto cursors = [&] {
        return std::ranges::count_if(r.commands(), [&](const auto& c) {
            const auto* f = std::get_if<render::FilledRect>(&c);
            return f && f->rect.extent.w.raw() == 10.f && f->color.a == 130;
        });
    };
    r.print("\x1b[2 q");   // steady
    CHECK(cursors() == 1);
    CHECK_FALSE(due());
    r.print("\x1b[1 q");   // blinking
    CHECK(cursors() == 1);
    REQUIRE(due());
    const auto until = *due();
    CHECK(until > std::chrono::steady_clock::now());
    std::this_thread::sleep_until(until);
    r.tree.tick(std::chrono::steady_clock::now());
    r.frame();
    CHECK(cursors() == 0);
    CHECK(due());
    r.print("a");   // it moved: shown
    CHECK(cursors() == 1);
    r.tree.clear_focus();
    r.print("b");
    CHECK_FALSE(due());
}

TEST_CASE("Ctrl+V is a key; Ctrl+Shift+V pastes") {
    Rig r;
    r.key(keys::v, mods::ctrl);
    r.event(Paste{"text"});   // the window sends one on every Ctrl+V
    CHECK(r.take() == "\x16");
    r.event(KeyRelease{keys::v, mods::ctrl});
    r.key(keys::v, mods::ctrl | mods::shift);
    r.event(Paste{"text"});
    CHECK(r.take() == "text");
}

TEST_CASE("a paste that would run several lines asks first") {
    Rig r;
    std::string asked;
    r.term().on_risky_paste([&](const std::string& t) { asked = t; });
    r.event(Paste{"rm a\nrm b\n"});
    CHECK(r.take().empty());
    CHECK(asked == "rm a\nrm b\n");
    r.term().paste(asked);
    CHECK(r.take() == "rm a\rrm b\r");
    asked.clear();
    r.print("\x1b[?2004h");   // the shell tells pastes from typing
    r.event(Paste{"a\nb"});
    CHECK(asked.empty());
    CHECK(r.take() == "\x1b[200~a\nb\x1b[201~");
}

TEST_CASE("a pasted carriage return runs a line too: it asks first") {
    Rig r;
    std::string asked;
    r.term().on_risky_paste([&](const std::string& t) { asked = t; });
    r.event(Paste{"rm a\rrm b\r"});
    CHECK(r.take().empty());
    CHECK(asked == "rm a\rrm b\r");
}

TEST_CASE("a view built anew stands where the terminal does, scrolled back or at the end") {
    Rig r;
    for (int i = 0; i < 30; ++i) r.print("line " + std::to_string(i) + "\r\n");
    REQUIRE(r.shown(3) == "line 29");
    const auto rebuild = [&] {   // as a tab shown again does
        std::destroy_at(&r.tree);
        std::construct_at(&r.tree, r.model);
        r.tree.set_text_measurer(&r.fixed);
        for (int i = 0; i < 3; ++i) r.frame();
    };
    rebuild();
    CHECK(r.shown(3) == "line 29");
    r.event(MouseScroll{Point{X{50}, Y{50}}, DX{0}, DY{1}});
    const auto back = r.shown(3);
    CHECK(back != "line 29");
    rebuild();
    CHECK(r.shown(3) == back);
}

TEST_CASE("a terminal destroyed while its window still shows it calls nothing any more") {
    Closable model;
    Fixed fixed;
    int inputs = 0, resizes = 0;
    model.term->on_input([&](std::string_view) { ++inputs; });
    model.term->on_resize([&](GridSize) { ++resizes; });
    model.term->on_bell([&] { model.term.reset(); });
    app::WidgetTree tree{model};
    tree.set_text_measurer(&fixed);
    auto snap = tree.build_snapshot(200, 100, 1);
    tree.set_focused(tree.leaf_ids().front());
    // Resizes are answered from here on; then the bell destroys it, with a title and a question left.
    model.term->feed("\x1b[?2048h\a\x1b]0;late\a\x1b[6n");
    model.term->read();
    REQUIRE_FALSE(model.term.has_value());
    inputs = resizes = 0;
    app::widget_detail::route_event(tree, snap.get(), KeyPress{'a', mods::ctrl});
    snap = tree.build_snapshot(300, 200, 2);
    CHECK(inputs == 0);
    CHECK(resizes == 0);
}

TEST_CASE("dragging selects and Ctrl+Shift+C copies; typing drops the selection") {
    Rig r;
    r.print("one two three");
    r.mouse(41, 10, true);
    r.event(MouseMove{Point{X{69}, Y{10}}, buttons::left_mask});
    r.mouse(69, 10, false);
    CHECK(r.term().selected_text() == "two");
    r.key(keys::c, mods::ctrl | mods::shift);
    CHECK(r.clip.text == "two");
    CHECK(r.take().empty());
    r.key('x');
    r.event(TextInput{"x"});
    CHECK(r.take() == "x");
    CHECK(r.term().selected_text().empty());
}

TEST_CASE("the wheel scrolls back, output keeps the place, typing returns to the end") {
    Rig r;
    std::string lines;
    for (int i = 0; i < 30; ++i) lines += "line " + std::to_string(i) + "\r\n";
    r.print(lines + "$");
    CHECK(r.shown(4) == "$");
    r.event(MouseScroll{Point{X{50}, Y{50}}, DX{0}, DY{1}});   // 60 px: three rows
    CHECK(r.shown(4) == "line 27");
    r.print("\r\nmore");
    CHECK(r.shown(4) == "line 27");
    r.event(TextInput{"x"});
    CHECK(r.shown(4) == "more");
}

TEST_CASE("a full-screen program gets the wheel as arrows, one with the mouse as its own") {
    Rig r;
    r.print("\x1b[?1049h");
    r.event(MouseScroll{Point{X{50}, Y{50}}, DX{0}, DY{-1}});
    CHECK(r.take() == "\x1b[B\x1b[B\x1b[B");
    r.print("\x1b[?1000h\x1b[?1006h");
    r.event(MouseScroll{Point{X{25}, Y{45}}, DX{0}, DY{1}});
    CHECK(r.take() == "\x1b[<64;3;3M");
    r.mouse(25, 45, true);
    r.mouse(25, 45, false);
    CHECK(r.take() == "\x1b[<0;3;3M\x1b[<0;3;3m");
    r.mouse(25, 45, true, mods::shift);   // Shift keeps the mouse for the selection
    r.mouse(25, 45, false, mods::shift);
    CHECK(r.take().empty());
}

TEST_CASE("Ctrl+click opens a link, the app's way first") {
    Rig r;
    r.print("\x1b]8;;https://example.org\x1b\\link\x1b]8;;\x1b\\");
    r.mouse(15, 10, true, mods::ctrl);
    r.mouse(15, 10, false, mods::ctrl);
    CHECK(r.opened.url == "https://example.org");
    std::string asked;
    r.opened.url.clear();
    r.term().on_link([&](const std::string& l) { asked = l; return true; });
    r.mouse(15, 10, true, mods::ctrl);
    CHECK(asked == "https://example.org");
    CHECK(r.opened.url.empty());
}

TEST_CASE("Ctrl+click on plain text gives the word, and opens a web address without what ends its sentence") {
    Rig r;
    std::vector<std::string> asked;
    r.term().on_link([&](const std::string& l) { asked.push_back(l); return l.starts_with("src/"); });
    r.print("é src/a.c:12: no\r\nhttp://a.org/b).");
    r.mouse(55, 10, true, mods::ctrl);
    r.mouse(55, 10, false, mods::ctrl);
    CHECK(asked == std::vector<std::string>{"src/a.c:12:"});
    CHECK(r.opened.url.empty());
    r.mouse(15, 30, true, mods::ctrl);
    CHECK(r.opened.url == "http://a.org/b");
    asked.clear();
    r.mouse(175, 10, true, mods::ctrl);   // a blank
    r.mouse(175, 10, false, mods::ctrl);
    CHECK(asked.empty());
}

TEST_CASE("a program sets the title and the clipboard, never reads it") {
    Rig r;
    r.print("\x1b]0;vim\x07\x1b]52;c;aGVsbG8=\x07\x1b]52;c;?\x07");
    CHECK(r.term().title.get() == "vim");
    CHECK(r.clip.text == "hello");
    CHECK(r.take().empty());
}

TEST_CASE("Alt+F goes to the terminal, not to the File menu") {
    struct Model {
        Field<ui::Menu> file{{.title = "&File", .items = {{"Open"}}}};
        Terminal term{{.padding = 0.f}};
        void view(app::ViewBuilder& vb) { vb.widget(file); vb.block(term); }
    } model;
    std::string sent;
    model.term.on_input([&](std::string_view b) { sent += b; });
    app::WidgetTree tree{model};
    auto snap = tree.build_snapshot(300, 200, 1);
    const auto alt_f = InputEvent{KeyPress{keys::f, 0x0100}};
    tree.set_focused(tree.leaf_ids().back());
    app::widget_detail::route_event(tree, snap.get(), alt_f);
#ifndef __APPLE__   // there Option+F types a character
    CHECK(sent == "\x1b" "f");
#endif
    CHECK(tree.popup_owner() == 0);
    tree.clear_focus();
    app::widget_detail::route_event(tree, snap.get(), alt_f);
    CHECK(tree.popup_owner() == tree.leaf_ids().front());
}

TEST_CASE("fed from other threads in a running app, everything is read, in order") {
    struct Model {
        Terminal term{{.scrollback_lines = 10, .padding = 0.f}};
        void view(app::ViewBuilder& vb) { vb.block(term); }
    } model;
    model.term.feed("early ");   // before the app runs
    struct Printing final : app::BackendBase {
        app::HeadlessWindow window{1, {}};
        Terminal& term;
        explicit Printing(Terminal& t) : term{t} {}
        app::Window& create_window(app::WindowConfig cfg) override { return window = app::HeadlessWindow{1, cfg}; }
        app::Window* request_window(app::WindowConfig) override { return nullptr; }
        void close_window(app::WindowId) override {}
        void run(std::function<void(const app::WindowEvent&)> send) override {
            const std::string chunk(100'000, 'x');
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < 100; ++i) term.feed(chunk);   // 10 MB: more than may wait
            term.feed("\r\nlast");
            CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(20));
            send(app::WindowEvent{1, app::WindowClose{}});
        }
        void submit(app::WindowId, std::shared_ptr<const app::SceneSnapshot>) override {}
        void wake() override {}
        void quit() override {}
    };
    app::Backend backend{std::make_unique<Printing>(model.term)};
    auto& window = backend.create_window({.width = 200, .height = 100});
    app::model_app(backend, window, model);
    model.term.read();
    CHECK(model.term.text().ends_with("last"));
}

#ifdef _WIN32
const std::vector<std::string> answers{"cmd", "/d", "/v:on", "/c", "echo !TERM!& set /p x=& echo got !x!& exit 4"};
const std::vector<std::string> prints_forever{"cmd", "/d", "/c", "for /l %i in (1,0,2) do @echo yes"};
#else
const std::vector<std::string> answers{"sh", "-c", "echo $TERM; read x; echo got $x; exit 4"};
const std::vector<std::string> prints_forever{"yes"};
TEST_CASE("a program run in it is told its size") {
    Rig r;
    REQUIRE(r.term().run({.command = {"sh", "-c", "stty size; sleep 20"}}));
    for (int i = 0; i < 500 && r.shown(0).empty(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        r.term().read();
        r.frame();
    }
    CHECK(r.shown(0) == "5 20");
}
#endif

TEST_CASE("a program run in it gets the input and the answers, and says how it ended") {
    Rig r;
    std::optional<int> ended;
    r.term().on_exit([&](int code) { ended = code; });
    const auto until = [&](auto holds) {
        for (int i = 0; i < 1000 && !holds(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            r.term().read();
            r.frame();
        }
        return holds();
    };
    REQUIRE(r.term().run({.command = answers}));
    CHECK(until([&] { return r.shown(0) == "xterm-256color"; }));
    CHECK(r.term().running());
    r.event(TextInput{"abc"});
    r.key(keys::enter);
    CHECK(until([&] { return ended.has_value(); }));
    CHECK(ended == 4);
    CHECK_FALSE(r.term().running());
    CHECK(r.term().text().contains("got abc"));
    CHECK(r.take().empty());   // the program's, not the app's

    CHECK(r.term().run({.command = {"no-such-program"}}).error() == std::errc::no_such_file_or_directory);

    ended.reset();
    REQUIRE(r.term().run({.command = prints_forever}));   // more than anyone reads
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const auto start = std::chrono::steady_clock::now();
    r.term().stop();
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(3));
    r.term().read();
    CHECK_FALSE(ended);
}
