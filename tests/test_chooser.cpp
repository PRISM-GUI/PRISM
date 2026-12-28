// widgets::Chooser: a popup to choose one thing by typing a part of its name.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/widgets/chooser.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;
using prism::widgets::Chooser;

namespace {
struct Window {
    Field<ui::Label<>> page{{"PAGE"}};
    Chooser chooser;
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.widget(page);
            vb.block(chooser);
        });
    }
};

struct Shown {
    Window model;
    WidgetTree tree{model};
    std::uint64_t version = 0;
    std::shared_ptr<SceneSnapshot> snap;
    std::vector<std::string> taken;
    Shown() { frame(); }
    void frame() {
        snap = tree.build_snapshot(800, 600, ++version);
        tree.clear_dirty();
    }
    std::vector<Chooser::Row> rows(std::vector<std::string> names) {
        std::vector<Chooser::Row> out;
        for (auto& name : names) out.push_back({name, [this, name] { taken.push_back(name); }});
        return out;
    }
    void ask(std::vector<Chooser::Row> among, std::string title = "") {
        model.chooser.open(std::move(among), std::move(title));
        frame();
        frame();
    }
    // The event keeps its picture: a callback of this test draws the next one meanwhile.
    void send(const InputEvent& ev) {
        const auto shown = snap;
        route_event(tree, shown.get(), ev);
        frame();
    }
    void type(std::string text) { send(TextInput{std::move(text)}); }
    void key(std::int32_t k) { send(KeyPress{k, 0}); }
    std::vector<std::string> words() const {
        std::vector<std::string> out;
        const auto add = [&](const DrawList& list) {
            for (const auto& c : list.commands)
                if (const auto* t = std::get_if<TextCmd>(&c)) out.push_back(t->text);
        };
        for (const auto& list : snap->draw_lists) add(*list);
        add(snap->overlay);
        return out;
    }
    bool says(std::string_view what) const { return std::ranges::contains(words(), what); }
};
} // namespace

TEST_CASE("the rows are ordered by how well they match what is typed, and Enter takes the first") {
    Shown w;
    w.ask(w.rows({"Rebuild", "Run", "Run tests", "Open"}), "What to do");
    CHECK(w.says("What to do"));
    CHECK(w.says("Open"));
    w.type("rt");
    CHECK(w.says("Run tests"));
    CHECK_FALSE(w.says("Open"));
    w.key(keys::enter);
    CHECK(w.taken == std::vector<std::string>{"Run tests"});
    CHECK_FALSE(w.model.chooser.is_open());
}

TEST_CASE("the arrows choose a row, and stop at both ends") {
    Shown w;
    w.ask(w.rows({"one", "two", "three"}));
    w.key(keys::up);
    w.key(keys::down);
    w.key(keys::enter);
    w.ask(w.rows({"one", "two", "three"}));
    for (int i = 0; i < 5; ++i) w.key(keys::down);
    w.key(keys::enter);
    CHECK(w.taken == std::vector<std::string>{"two", "three"});
}

TEST_CASE("Escape takes none, and nothing matching is said") {
    Shown w;
    w.ask(w.rows({"one"}));
    w.type("zzz");
    CHECK(w.says("Nothing matches"));
    w.key(keys::enter);
    CHECK(w.model.chooser.is_open());
    w.key(keys::escape);
    CHECK_FALSE(w.model.chooser.is_open());
    CHECK(w.taken.empty());
}

TEST_CASE("a function may give the rows of each text, and a choice may ask the next question") {
    Shown w;
    w.model.chooser.open([&](std::string_view typed) {
        return std::vector<Chooser::Row>{{"new file " + std::string{typed}, [&w] { w.model.chooser.open(w.rows({"in src", "in tests"})); }}};
    });
    w.frame();
    w.frame();
    w.type("a.cpp");
    CHECK(w.says("new file a.cpp"));
    w.key(keys::enter);
    CHECK(w.model.chooser.is_open());
    CHECK(w.says("in tests"));
    w.key(keys::down);
    w.key(keys::enter);
    CHECK(w.taken == std::vector<std::string>{"in tests"});
}

TEST_CASE("what the rows hold is let go once it closes") {
    Shown w;
    auto held = std::make_shared<int>(1);
    w.ask({{"Build", [held] {}}});
    CHECK(held.use_count() > 1);
    w.key(keys::escape);
    CHECK(held.use_count() == 1);
}

TEST_CASE("asking again while looking for the rows shows the rows of the last question") {
    Shown w;
    w.model.chooser.open([&](std::string_view typed) {
        if (typed == "x") w.ask(w.rows({"from the second"}));
        return w.rows({"from the first"});
    });
    w.frame();
    w.frame();
    w.type("x");
    w.key(keys::enter);
    CHECK(w.taken == std::vector<std::string>{"from the second"});
}

TEST_CASE("closing while looking for the rows leaves none") {
    Shown w;
    auto kept = std::make_shared<int>(1);
    w.model.chooser.open([&, held = std::weak_ptr{kept}](std::string_view typed) {
        if (typed == "x") w.model.chooser.close();
        return std::vector<Chooser::Row>{{"a", [strong = held.lock()] {}}};
    });
    w.frame();
    w.frame();
    w.type("x");
    CHECK_FALSE(w.model.chooser.is_open());
    CHECK(kept.use_count() == 1);
}

TEST_CASE("the rows are looked for once each time it opens, whatever was typed before") {
    Shown w;
    int looks = 0;
    const auto ask = [&] {
        w.model.chooser.open([&](std::string_view) { ++looks; return w.rows({"a"}); });
        w.frame();
        w.frame();
    };
    ask();
    w.type("a");
    w.model.chooser.close();
    w.frame();
    looks = 0;
    ask();
    CHECK(looks == 1);
}

TEST_CASE("a block given as a shared_ptr lives as long as the view that shows it") {
    struct Owner {
        std::weak_ptr<Chooser> shown;
        void view(WidgetTree::ViewBuilder& vb) {
            auto made = std::make_shared<Chooser>();
            shown = made;
            vb.block(made);
        }
    };
    Owner model;
    {
        WidgetTree tree{model};
        CHECK_FALSE(model.shown.expired());
    }
    CHECK(model.shown.expired());
}
