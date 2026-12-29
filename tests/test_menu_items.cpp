// Menu items beyond a label: keyboard shortcuts, disabled items, separators and check items.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/text/editor.hpp>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace {
constexpr Shortcut ctrl_s{keys::s, mods::ctrl};

struct App {
    Field<bool> menus_on{true};
    Field<Menu> file{{.title = "File", .items = {
        {.text = "Open"},
        {.text = "Save", .shortcut = ctrl_s},
        {.separator = true},
        {.text = "Copy path", .shortcut = {keys::c, mods::ctrl}},
        {.text = "Revert", .shortcut = {keys::z, mods::ctrl | mods::shift}, .enabled = false},
        {.text = "Word wrap", .checked = false},
    }}};
    Field<TextField<>> editor{{}};
    Field<Button> ok{{"OK"}};
    Field<Dialog> confirm{{.title = "Sure?", .message = "", .buttons = {"Yes", "No"}}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.widget(file).enabled(menus_on);
            vb.widget(editor);
            vb.widget(ok);
            vb.dialog(confirm);
        });
    }
};

struct Fixture {
    App model;
    WidgetTree tree{model};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(500, 400, 1);
    uint64_t v = 1;
    std::vector<WidgetId> ids = tree.leaf_ids();   // file, editor, ok
    void frame() { snap = tree.build_snapshot(500, 400, ++v); }
    void key(int32_t k, uint16_t m = 0) { route_event(tree, snap.get(), KeyPress{k, m}); }
    void click(float x, float y) {
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, true});
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, false});
    }
    const Menu& menu() const { return model.file.get(); }
    bool open() const { return tree.popup_owner() == ids[0]; }
    bool overlay_has(std::string_view text) const {
        for (auto& c : snap->overlay.commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
        return false;
    }
};
}

TEST_CASE("a shortcut reads as people write it") {
    CHECK(shortcut_text(ctrl_s, false) == "Ctrl+S");
    CHECK(shortcut_text({keys::s, mods::ctrl | mods::shift}, false) == "Ctrl+Shift+S");
    CHECK(shortcut_text({keys::f5, 0}, false) == "F5");
    CHECK(shortcut_text({keys::delete_, 0}, false) == "Delete");
    CHECK(shortcut_text({'1', mods::alt}, false) == "Alt+1");
    CHECK(shortcut_text({}, false) == "");
}

TEST_CASE("Ctrl+S matches Ctrl or Cmd, and only with the same Shift and Alt") {
    CHECK(matches(ctrl_s, KeyPress{keys::s, mods::ctrl}));
    CHECK(matches(ctrl_s, KeyPress{keys::s, mods::gui}));          // Cmd on macOS
    CHECK(matches(ctrl_s, KeyPress{keys::s, 0x0040}));             // left Ctrl alone
    CHECK_FALSE(matches(ctrl_s, KeyPress{keys::s, mods::ctrl | mods::shift}));
    CHECK_FALSE(matches(ctrl_s, KeyPress{keys::s, 0}));
    CHECK_FALSE(matches(ctrl_s, KeyPress{keys::a, mods::ctrl}));
    CHECK_FALSE(matches(Shortcut{}, KeyPress{0, 0}));
}

TEST_CASE("a shortcut chooses its item from anywhere, without opening the menu") {
    Fixture f;
    f.tree.set_focused(f.ids[2]);   // the OK button
    f.key(keys::s, mods::ctrl);
    CHECK(f.menu().chosen == std::optional<std::size_t>{1});
    CHECK(f.menu().activations == 1);
    CHECK_FALSE(f.open());
    CHECK(f.model.ok.get().click_count == 0);
}

TEST_CASE("a text field keeps its editing keys; other shortcuts still reach the menu") {
    Fixture f;
    f.tree.set_focused(f.ids[1]);   // the text field
    f.key(keys::c, mods::ctrl);     // copy: the field's
    CHECK(f.menu().activations == 0);
    f.key(keys::s, mods::ctrl);     // save: the menu's
    CHECK(f.menu().chosen == std::optional<std::size_t>{1});
}

namespace {
void type(Fixture& f, const char* text) { route_event(f.tree, f.snap.get(), TextInput{text}); }
// "Keys" has Ctrl+K Ctrl+V, "Word" has Ctrl+K W, and "Save" Ctrl+S.
void two_key_items(Fixture& f) {
    f.model.file.set({.title = "File", .items = {{.text = "Keys", .shortcut = *parse_shortcut("Ctrl+K Ctrl+V")},
                                                 {.text = "More", .items = {{.text = "Word", .shortcut = *parse_shortcut("Ctrl+K W")}}},
                                                 {.text = "Save", .shortcut = ctrl_s}}});
    f.frame();
    f.tree.set_focused(f.ids[1]);   // the text field
}
constexpr std::int32_t left_ctrl = 0x400000E0;
} // namespace

TEST_CASE("a two-key shortcut takes both keys, even those a text field keeps") {
    Fixture f;
    two_key_items(f);
    f.key(left_ctrl, mods::ctrl);
    f.key(keys::k, mods::ctrl);
    CHECK(f.menu().activations == 0);
    f.key(left_ctrl, mods::ctrl);   // Ctrl let go and pressed again on the way
    f.key(keys::v, mods::ctrl);
    route_event(f.tree, f.snap.get(), Paste{"clipboard"});   // the window sends it with every Ctrl+V
    CHECK(f.menu().activations == 1);
    CHECK(f.menu().chosen == std::optional<std::size_t>{0});
    f.key(keys::k, mods::ctrl);
    f.key('w');
    type(f, "w");
    CHECK(f.menu().activations == 2);
    CHECK(f.model.editor.get().value.empty());
    f.key('w');   // over: the field types again
    type(f, "w");
    route_event(f.tree, f.snap.get(), Paste{"!"});
    CHECK(f.model.editor.get().value == "w!");
}

TEST_CASE("another second key does nothing at all, and a click cancels") {
    Fixture f;
    two_key_items(f);
    f.key(keys::k, mods::ctrl);
    f.key(keys::s, mods::ctrl);   // not Save
    CHECK(f.menu().activations == 0);
    f.key(keys::s, mods::ctrl);
    CHECK(f.menu().activations == 1);
    f.key(keys::k, mods::ctrl);
    f.click(490, 390);
    f.key('w');
    CHECK(f.menu().activations == 1);
}

TEST_CASE("the window says it waits for the second key") {
    Fixture f;
    two_key_items(f);
    f.tree.clear_dirty();
    f.key(keys::k, mods::ctrl);
    CHECK(f.tree.any_dirty());
    f.frame();
    CHECK(f.overlay_has("Ctrl+K, then…"));
    f.tree.clear_dirty();
    f.key(keys::escape);
    CHECK(f.tree.any_dirty());
    f.frame();
    CHECK_FALSE(f.overlay_has("Ctrl+K, then…"));
}

TEST_CASE("an item having the first key alone is chosen at once") {
    Fixture f;
    f.model.file.set({.title = "File", .items = {{.text = "Two", .shortcut = *parse_shortcut("Ctrl+K W")},
                                                 {.text = "One", .shortcut = *parse_shortcut("Ctrl+K")}}});
    f.key(keys::k, mods::ctrl);
    CHECK(f.menu().chosen == std::optional<std::size_t>{1});
}

TEST_CASE("a menu's Alt shortcut works while typing, and types nothing") {
    Fixture f;
    constexpr std::uint16_t left_alt = 0x0100;   // SDL_KMOD_LALT
    f.model.file.set({.title = "File", .items = {
        {.text = "Keep", .shortcut = {keys::k, mods::ctrl | mods::alt}},
        {.text = "Format", .shortcut = {keys::o, mods::alt | mods::shift}},
        {.text = "Back", .shortcut = {keys::left, mods::ctrl | mods::alt}},
    }});
    f.frame();
    f.tree.set_focused(f.ids[1]);   // the text field
    f.key(keys::k, mods::ctrl | left_alt);
    CHECK(f.menu().chosen == std::optional<std::size_t>{0});
    route_event(f.tree, f.snap.get(), TextInput{"k"});   // some systems send the letter too
    CHECK(f.model.editor.get().value.empty());
    f.key(keys::left, mods::ctrl | left_alt);
    CHECK(f.menu().chosen == std::optional<std::size_t>{2});
    route_event(f.tree, f.snap.get(), TextInput{"x"});   // an arrow types nothing: this is a new input
    CHECK(f.model.editor.get().value == "x");
    f.key(keys::o, left_alt | mods::shift);
    CHECK(f.menu().chosen == std::optional<std::size_t>{1});
}

TEST_CASE("on a Mac the left Option chooses an item, and moves by word; the right one types") {
    constexpr std::uint16_t left = 0x0100, right = 0x0200;
    const auto kept = [](std::int32_t key, std::uint16_t mods) { return prism::ui::text_widget_keeps({key, mods}, true); };
    CHECK_FALSE(kept(keys::f, left | mods::shift));
    CHECK_FALSE(kept(keys::z, left));
    CHECK_FALSE(kept(keys::up, left));
    CHECK(kept(keys::left, left));
    CHECK(kept(keys::right, left | mods::shift));
    CHECK(kept(keys::backspace, left));
    CHECK(kept(keys::o, right));
    CHECK_FALSE(kept(keys::left, left | mods::ctrl));
    CHECK_FALSE(prism::ui::text_widget_keeps({keys::left, left}, false));
}

TEST_CASE("AltGr types its character rather than choose a Ctrl+Alt item") {
    Fixture f;
    constexpr std::uint16_t left_ctrl = 0x0040, right_alt = 0x0200;   // how Windows sends AltGr
    f.model.file.set({.title = "File", .items = {{.text = "Keep", .shortcut = {keys::k, mods::ctrl | mods::alt}}}});
    f.frame();
    f.tree.set_focused(f.ids[1]);
    f.key(keys::k, left_ctrl | right_alt);
    CHECK(f.menu().activations == 0);
    route_event(f.tree, f.snap.get(), TextInput{"\u0142"});
    CHECK(f.model.editor.get().value == "\u0142");
}

TEST_CASE("the same Ctrl+C reaches the menu when no text widget has the focus") {
    Fixture f;
    f.tree.set_focused(f.ids[2]);
    f.key(keys::c, mods::ctrl);
    CHECK(f.menu().chosen == std::optional<std::size_t>{3});
}

TEST_CASE("a disabled item ignores its shortcut, clicks and the keyboard") {
    Fixture f;
    f.key(keys::z, mods::ctrl | mods::shift);
    CHECK(f.menu().activations == 0);
    f.click(10, 10);
    REQUIRE(f.open());
    // rows: Open 30..58, Save 58..86, separator 86..95, Copy path 95..123, Revert 123..151
    f.click(10, 137);
    CHECK(f.open());
    CHECK(f.menu().activations == 0);
    f.key(keys::down);   // Save
    f.key(keys::down);   // skips the separator: Copy path
    f.key(keys::down);   // skips Revert: Word wrap
    f.key(keys::enter);
    CHECK(f.menu().chosen == std::optional<std::size_t>{5});
}

TEST_CASE("a separator is a thin line that cannot be chosen") {
    Fixture f;
    f.click(10, 10);
    REQUIRE(f.open());
    f.click(10, 90);
    CHECK(f.open());
    CHECK(f.menu().activations == 0);
    f.click(10, 109);   // Copy path, just below the separator
    CHECK(f.menu().chosen == std::optional<std::size_t>{3});
}

TEST_CASE("choosing a check item flips its mark") {
    Fixture f;
    f.click(10, 10);
    f.click(10, 165);   // Word wrap: 151..179
    CHECK(f.menu().chosen == std::optional<std::size_t>{5});
    CHECK(f.menu().items[5].checked == std::optional<bool>{true});
    f.click(10, 10);
    f.click(10, 165);
    CHECK(f.menu().items[5].checked == std::optional<bool>{false});
}

TEST_CASE("an open menu shows each item's shortcut") {
    Fixture f;
    f.click(10, 10);
    f.frame();
    CHECK(f.overlay_has("Ctrl+S"));
    CHECK(f.overlay_has("Ctrl+Shift+Z"));
}

TEST_CASE("a disabled menu's shortcuts do nothing") {
    Fixture f;
    f.model.menus_on.set(false);
    f.key(keys::s, mods::ctrl);
    CHECK(f.menu().activations == 0);
}

TEST_CASE("shortcuts wait while a dialog is open") {
    Fixture f;
    auto d = f.model.confirm.get();
    d.open = true;
    f.model.confirm.set(d);
    f.frame();
    f.key(keys::s, mods::ctrl);
    CHECK(f.menu().activations == 0);
}

TEST_CASE("on_choice fires on choices only, not when the app changes an item") {
    Fixture f;
    std::vector<std::size_t> seen;
    auto c = on_choice(f.model.file, [&](std::size_t i) { seen.push_back(i); });
    f.tree.set_focused(f.ids[2]);
    f.key(keys::s, mods::ctrl);
    auto m = f.model.file.get();
    m.items[1].enabled = false;   // greying out Save after saving
    f.model.file.set(m);
    f.key(keys::c, mods::ctrl);
    CHECK(seen == std::vector<std::size_t>{1, 3});
}

TEST_CASE("a shortcut parses from the way people write it, and back") {
    CHECK(parse_shortcut("Ctrl+S") == ctrl_s);
    CHECK(parse_shortcut("ctrl+shift+s") == Shortcut{keys::s, mods::ctrl | mods::shift});
    CHECK(parse_shortcut("Cmd+O") == Shortcut{keys::o, mods::ctrl});   // Cmd is the Mac's Ctrl
    // Long and short spellings of the paging keys and Escape read the same.
    CHECK(parse_shortcut("PageDown") == parse_shortcut("PgDown"));
    CHECK(parse_shortcut("PgDn") == Shortcut{keys::page_down, 0});
    CHECK(parse_shortcut("PageUp") == Shortcut{keys::page_up, 0});
    CHECK(parse_shortcut("Escape") == parse_shortcut("Esc"));
    CHECK(parse_shortcut("F5") == Shortcut{keys::f5, 0});
    CHECK(parse_shortcut("Alt+1") == Shortcut{'1', mods::alt});
    CHECK(parse_shortcut("Delete") == Shortcut{keys::delete_, 0});
    CHECK(parse_shortcut("Ctrl+PgDown") == Shortcut{keys::page_down, mods::ctrl});
    CHECK(parse_shortcut("Ctrl+.") == Shortcut{'.', mods::ctrl});   // a punctuation key is itself
    CHECK(parse_shortcut("Ctrl+/") == Shortcut{'/', mods::ctrl});
    for (auto s : {"Ctrl+S", "Ctrl+Shift+Z", "F12", "Alt+Left", "Esc", "Ctrl+.", "Ctrl+/"})
        CHECK(shortcut_text(*parse_shortcut(s), false) == s);
    CHECK_FALSE(parse_shortcut(""));
    CHECK_FALSE(parse_shortcut("Ctrl+"));
    CHECK_FALSE(parse_shortcut("Ctrl+Banana"));
    CHECK_FALSE(parse_shortcut("Hyper+S"));
    CHECK(parse_shortcut("ctrl+k S") == Shortcut{keys::k, mods::ctrl, keys::s, 0});
    CHECK(shortcut_text(*parse_shortcut("Ctrl+K Ctrl+S"), false) == "Ctrl+K Ctrl+S");
    for (auto s : {"Ctrl+K ", " Ctrl+K", "Ctrl+K Ctrl+S Ctrl+T", "Ctrl+K Banana"}) CHECK_FALSE(parse_shortcut(s));
}

namespace {
struct Toolbar {
    Field<bool> can_run{true};
    Field<Button> run{{.text = "Run", .shortcut = {keys::f5, 0}}};
    Field<TextField<>> code{{}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.widget(run).enabled(can_run);
            vb.widget(code);
        });
    }
};

bool draws_text(const SceneSnapshot& snap, std::string_view text) {
    for (auto& dl : snap.draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
    return false;
}
}

TEST_CASE("a button's shortcut presses it from anywhere, and the button shows it") {
    Toolbar m;
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(500, 300, 1);
    CHECK(draws_text(*snap, "F5"));
    tree.set_focused(tree.leaf_ids()[1]);   // typing in the text field
    route_event(tree, snap.get(), KeyPress{keys::f5, 0});
    CHECK(m.run.get().click_count == 1);
    m.can_run.set(false);
    snap = tree.build_snapshot(500, 300, 2);
    route_event(tree, snap.get(), KeyPress{keys::f5, 0});
    CHECK(m.run.get().click_count == 1);   // greyed out: the shortcut does nothing
}

namespace {
struct FindApp {
    Field<Menu> edit{{.title = "Edit", .items = {{.text = "Find", .shortcut = {keys::f, mods::ctrl}},
                                                 {.text = "Replace", .shortcut = {keys::h, mods::ctrl}},
                                                 {.text = "Find in Files", .shortcut = {keys::f, mods::ctrl | mods::shift}}}}};
    Field<Button> ok{{"OK"}};
    text::Document doc{"ab\nab"};
    std::shared_ptr<text::Editor> editor;
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.widget(edit);
            vb.widget(ok);
            editor = vb.log_view(doc).editor;
        });
    }
};
}

TEST_CASE("a focused log keeps Ctrl+F and Ctrl+H from the menu; elsewhere the menu gets them") {
    FindApp model;
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(500, 400, 1);
    const auto ids = tree.leaf_ids();   // edit, ok, log
    const auto key = [&](int32_t k) { route_event(tree, snap.get(), KeyPress{k, mods::ctrl}); };

    tree.set_focused(ids[2]);
    key(keys::f);
    CHECK(model.editor->find_bar().has_value());
    CHECK(model.edit.get().activations == 0);
    model.editor->close_find();
    key(keys::h);
    CHECK(model.editor->find_bar().has_value());
    CHECK(model.editor->find_bar()->replacing == false);   // a log is read-only
    CHECK(model.edit.get().activations == 0);
    model.editor->close_find();

    route_event(tree, snap.get(), KeyPress{keys::f, mods::ctrl | mods::shift});   // another command: the menu's
    CHECK(model.edit.get().chosen == std::optional<std::size_t>{2});
    CHECK_FALSE(model.editor->find_bar().has_value());

    tree.set_focused(ids[1]);   // the button
    key(keys::f);
    CHECK(model.edit.get().chosen == std::optional<std::size_t>{0});
    CHECK(model.edit.get().activations == 2);
    CHECK_FALSE(model.editor->find_bar().has_value());
}

TEST_CASE("a Mac's shortcuts are shown by its own names, and read back") {
    CHECK(shortcut_text({keys::s, mods::ctrl | mods::shift}, true) == "Cmd+Shift+S");
    CHECK(shortcut_text({'1', mods::alt}, true) == "Option+1");
    CHECK(shortcut_text(*parse_shortcut("Ctrl+K Ctrl+S"), true) == "Cmd+K Cmd+S");
    CHECK(shortcut_text({keys::h, mods::ctrl}, true) == "Ctrl+H");   // Cmd+H hides the app
    CHECK(parse_shortcut("Cmd+Option+K") == parse_shortcut("Ctrl+Alt+K"));
}
