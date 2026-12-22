#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/headless_clipboard.hpp>
#include <prism/core/field.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/ui/delegate.hpp>

#include <string>
#include <vector>

using namespace prism;
using namespace prism::app;

TEST_CASE("a paste requested on the headless clipboard reaches the window as a Paste event") {
    HeadlessClipboard cb;
    cb.set_text("abc");
    std::vector<WindowEvent> seen;
    cb.attach([&](const WindowEvent& we) { seen.push_back(we); });
    cb.request_paste(7);
    REQUIRE(seen.size() == 1);
    CHECK(seen[0].window == 7);
    CHECK(std::get<Paste>(seen[0].event).text == "abc");
}

TEST_CASE("a paste of an empty clipboard sends nothing, as Ctrl+V does") {
    HeadlessClipboard cb;
    int events = 0;
    cb.attach([&](const WindowEvent&) { ++events; });
    cb.request_paste(1);
    CHECK(events == 0);
}

TEST_CASE("a paste before the backend runs is dropped, and copied text is read back") {
    HeadlessClipboard cb;
    cb.set_text("xyz");
    CHECK(cb.text() == "xyz");
    cb.request_paste(1);   // nothing attached yet: must not crash
}

TEST_CASE("a paste requested on the headless clipboard lands in the focused text field") {
    Theme theme;
    Field<TextField<>> field{{.value = ""}};
    WidgetNode node;
    node.theme = &theme;
    node.visual_state = {.focused = true};
    using W = Widget<TextField<>>;
    HeadlessClipboard cb;
    cb.attach([&](const WindowEvent& we) {
        if (auto* p = std::get_if<Paste>(&we.event)) W::handle_input(field, *p, node);
    });
    cb.set_text("abc");
    cb.request_paste(1);
    CHECK(field.get().value == "abc");
}

TEST_CASE("a picture on the headless clipboard is pasted as one, until text replaces it") {
    HeadlessClipboard cb;
    std::vector<WindowEvent> seen;
    cb.attach([&](const WindowEvent& we) { seen.push_back(we); });
    cb.set_image({"image/png", {7}});
    cb.request_paste(1);
    cb.set_text("abc");
    cb.request_paste(1);
    REQUIRE(seen.size() == 2);
    CHECK(std::get<PasteImage>(seen[0].event).data == std::vector<std::uint8_t>{7});
    CHECK(std::get<Paste>(seen[1].event).text == "abc");
}
