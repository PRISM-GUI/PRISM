#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/ui/icons.hpp>

#include <set>

namespace icons = prism::ui::icons;

TEST_CASE("every icon has a name of its own and one character of the font") {
    std::set<std::string_view> names;
    for (const auto& icon : icons::all()) {
        CHECK(names.insert(icon.name).second);
        CHECK(icon.glyph.size() == 3);   // U+EA60 to U+EC1E, in UTF-8
    }
    CHECK(names.size() > 400);
    CHECK(names.contains("play"));
    CHECK(icons::play == "\uEB2C");
}

TEST_CASE("a file has the icon of its name, else of its ending, else a page") {
    CHECK(icons::for_file("main.CPP") == icons::for_file("a.cc"));
    CHECK(icons::for_file("meson_options.txt") == icons::for_file("meson.build"));
    CHECK(icons::for_file("meson_options.txt") != icons::for_file("notes.txt"));
    CHECK(icons::for_file(".gitignore") != icons::for_file("unknown.xyz"));
    CHECK(icons::for_file("") == icons::for_file("no ending"));
    CHECK(icons::for_file("archive.") == icons::for_file("unknown.xyz"));
}
