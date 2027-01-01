// text::syntax::Repository: KDE definition folders, found by name and by file name.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/syntax.hpp>
#include <prism/text/view.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <variant>
#include <string>
#include <vector>

using namespace prism::text;
using namespace prism::text::syntax;
namespace fs = std::filesystem;

namespace {

const std::string items = R"xml(<itemDatas>
    <itemData name="Normal" defStyleNum="dsNormal"/>
    <itemData name="Keyword" defStyleNum="dsKeyword"/>
  </itemDatas>)xml";

// A definition with one keyword rule over list `kw`, and the header fields a test varies.
std::string toy_xml(const std::string& name, const std::string& extensions, int version, int priority,
                    const std::string& words, const std::string& extra_rules = "") {
    return "<language name=\"" + name + "\" section=\"Sources\" extensions=\"" + extensions + "\" version=\"" +
           std::to_string(version) + "\" priority=\"" + std::to_string(priority) + "\">"
           "<highlighting>" + items + "<list name=\"kw\">" + words + "</list>"
           "<contexts><context name=\"Normal\" attribute=\"Normal\">"
           "<keyword attribute=\"Keyword\" String=\"kw\"/>" + extra_rules +
           "</context></contexts></highlighting></language>";
}

// A folder under the system temp directory, removed when the test ends.
struct TempFolder {
    fs::path dir;
    TempFolder() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        dir = fs::temp_directory_path() / ("prism_syntax_repo_" + std::to_string(stamp));
        fs::create_directories(dir);
    }
    ~TempFolder() { fs::remove_all(dir); }
    void write(const std::string& file, const std::string& text) const {
        std::ofstream(dir / file) << text;
    }
};

std::vector<Span> highlight(const KdeHighlighter& h, std::string_view line) {
    std::vector<Span> out;
    h.highlight(line, 0, out);
    return out;
}

bool keyword_at(const std::vector<Span>& spans, std::size_t begin, std::size_t end) {
    for (const auto& s : spans)
        if (s.begin == begin && s.end == end && s.style == Style::keyword) return true;
    return false;
}

} // namespace

TEST_CASE("a folder's definitions are found by name and by file name") {
    TempFolder folder;
    folder.write("toy.xml", toy_xml("Toy", "*.toy", 1, 0, "<item>kw</item>"));
    folder.write("make.xml", toy_xml("Make", "Makefile", 1, 0, "<item>all</item>"));
    Repository repo;
    repo.add_folder(folder.dir);

    const KdeHighlighter* toy = repo.by_name("toy");
    REQUIRE(toy != nullptr);
    CHECK(keyword_at(highlight(*toy, "kw"), 0, 2));
    CHECK(repo.by_name("TOY") == toy);
    CHECK(repo.by_name("nope") == nullptr);
    CHECK(repo.name_for_file("a.toy") == "Toy");
    CHECK(repo.name_for_file("a.txt") == std::nullopt);
    CHECK(repo.name_for_file("Makefile") == "Make");
    CHECK(repo.names() == std::vector<std::string>{"Make", "Toy"});
}

TEST_CASE("priority picks between two definitions for one extension") {
    TempFolder folder;
    folder.write("low.xml", toy_xml("Low", "*.x", 1, 1, "<item>a</item>"));
    folder.write("high.xml", toy_xml("High", "*.x", 1, 5, "<item>b</item>"));
    Repository repo;
    repo.add_folder(folder.dir);
    CHECK(repo.name_for_file("f.x") == "High");
}

TEST_CASE("a higher version in a later folder wins") {
    TempFolder first, second, third;
    first.write("toy.xml", toy_xml("Toy", "*.toy", 1, 0, "<item>alpha</item>"));
    second.write("toy.xml", toy_xml("Toy", "*.toy", 2, 0, "<item>beta</item>"));
    third.write("toy.xml", toy_xml("Toy", "*.toy", 1, 0, "<item>gamma</item>"));
    Repository repo;
    repo.add_folder(first.dir);
    repo.add_folder(second.dir);
    repo.add_folder(third.dir);

    const auto spans = highlight(*repo.by_name("toy"), "beta alpha");
    CHECK(keyword_at(spans, 0, 4));
    CHECK_FALSE(keyword_at(spans, 5, 10));
}

TEST_CASE("a folder removed takes its definitions with it, and those it hid are back") {
    TempFolder first, second;
    first.write("toy.xml", toy_xml("Toy", "*.toy", 1, 0, "<item>alpha</item>"));
    second.write("toy.xml", toy_xml("Toy", "*.toy", 2, 0, "<item>beta</item>"));
    second.write("other.xml", toy_xml("Other", "*.oth", 1, 0, "<item>kw</item>"));
    Repository repo;
    repo.add_folder(first.dir);
    repo.add_folder(second.dir);
    CHECK(keyword_at(highlight(*repo.by_name("toy"), "alpha beta"), 6, 10));
    repo.remove_folder(second.dir);
    CHECK(repo.names() == std::vector<std::string>{"Toy"});
    CHECK(keyword_at(highlight(*repo.by_name("toy"), "alpha beta"), 0, 5));
    CHECK(repo.name_for_file("a.oth") == std::nullopt);
    repo.remove_folder(second.dir);   // not there: nothing
    repo.add_folder(second.dir);
    CHECK(repo.name_for_file("a.oth") == "Other");
}

TEST_CASE("a folder added again: only the files that changed are read") {
    TempFolder folder;
    folder.write("toy.xml", toy_xml("Toy", "*.toy", 1, 0, "<item>kw</item>"));
    const auto file = folder.dir / "toy.xml";
    const auto written = fs::last_write_time(file);
    Repository repo;
    repo.add_folder(folder.dir);

    folder.write("toy.xml", toy_xml("Toy", "*.new", 2, 0, "<item>kw</item>"));   // as long as the one before
    fs::last_write_time(file, written);
    repo.add_folder(folder.dir);
    CHECK(repo.name_for_file("a.new") == std::nullopt);

    fs::last_write_time(file, written + std::chrono::seconds(2));
    repo.add_folder(folder.dir);
    CHECK(repo.name_for_file("a.new") == "Toy");
}

TEST_CASE("a missing ##include is skipped") {
    TempFolder folder;
    folder.write("toy.xml", toy_xml("Toy", "*.toy", 1, 0, "<item>kw</item>",
                                    "<IncludeRules context=\"##Nowhere\"/>"));
    Repository repo;
    repo.add_folder(folder.dir);

    const KdeHighlighter* toy = repo.by_name("toy");
    REQUIRE(toy != nullptr);
    CHECK(keyword_at(highlight(*toy, "kw"), 0, 2));
}

TEST_CASE("a keyword list included from another definition is found") {
    TempFolder folder;
    folder.write("toy.xml", toy_xml("Toy", "*.toy", 1, 0, "<include>words##Shared</include><item>own</item>"));
    folder.write("shared.xml",
                 "<language name=\"Shared\" section=\"Sources\" extensions=\"*.shared\" version=\"1\">"
                 "<highlighting>" + items + "<list name=\"words\"><item>shared</item></list>"
                 "<contexts><context name=\"Normal\" attribute=\"Normal\"/></contexts></highlighting></language>");
    Repository repo;
    repo.add_folder(folder.dir);

    const auto spans = highlight(*repo.by_name("toy"), "shared own");
    CHECK(keyword_at(spans, 0, 6));
    CHECK(keyword_at(spans, 7, 10));
}

TEST_CASE("an unreadable or malformed file is skipped") {
    TempFolder folder;
    folder.write("toy.xml", toy_xml("Toy", "*.toy", 1, 0, "<item>kw</item>"));
    folder.write("broken.xml", "<language name=\"Broken\"");
    fs::create_directories(folder.dir / "folder.xml");
    Repository repo;
    repo.add_folder(folder.dir);
    repo.add_folder(folder.dir / "does-not-exist");

    CHECK(repo.names() == std::vector<std::string>{"Toy"});
    CHECK(repo.by_name("broken") == nullptr);
}

TEST_CASE("a replaced definition keeps its highlighter alive for open views") {
    TempFolder first, second;
    first.write("toy.xml", toy_xml("Toy", "*.toy", 1, 0, "<item>alpha</item>"));
    second.write("toy.xml", toy_xml("Toy", "*.toy", 2, 0, "<item>beta</item>"));
    Repository repo;
    repo.add_folder(first.dir);
    const KdeHighlighter* open_view = repo.by_name("toy");
    REQUIRE(open_view != nullptr);

    repo.add_folder(second.dir);

    CHECK(keyword_at(highlight(*open_view, "alpha"), 0, 5));
    const KdeHighlighter* current = repo.by_name("toy");
    REQUIRE(current != nullptr);
    CHECK(current != open_view);
    CHECK(keyword_at(highlight(*current, "beta"), 0, 4));
}

namespace {

struct Fixed : prism::ui::TextMeasurer {
    float width(std::string_view s, float size, prism::render::FontStyle) const override {
        return static_cast<float>(s.size()) * 10.f * size / 14.f;
    }
    float line_height(float size, prism::render::FontStyle) const override { return 1.5f * size; }
};
const Fixed fixed;

prism::ui::Theme fixed_theme() {
    prism::ui::Theme t;
    t.measurer = &fixed;
    return t;
}

// The color a view draws `text` in, when it draws a run of exactly that text.
std::optional<prism::render::Color> drawn_color(View& view, std::string_view text) {
    const auto theme = fixed_theme();
    prism::render::DrawList dl;
    view.draw(dl, prism::core::Size{prism::core::Width{400}, prism::core::Height{200}}, theme);
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<prism::render::TextCmd>(&c); t && t->text == text) return t->color;
    return std::nullopt;
}

} // namespace

TEST_CASE("a code view of a document with a KDE language colors by that definition") {
    TempFolder folder;
    folder.write("viewtoy.xml", toy_xml("ViewToy", "*.vt", 1, 0, "<item>kw</item>"));
    install_repository_lookup();
    repository().add_folder(folder.dir);
    Document doc{"kw other"};
    doc.set_language("ViewToy");
    View view{doc, {.family = prism::render::FontRole::Mono, .padding = 0}};
    CHECK(drawn_color(view, "kw") == fixed_theme().syntax_keyword);
}

TEST_CASE("a view picks up a definition added after it was built") {
    TempFolder folder;
    folder.write("latetoy.xml", toy_xml("LateToy", "*.lt", 1, 0, "<item>kw</item>"));
    install_repository_lookup();
    Document doc{"kw other"};
    doc.set_language("LateToy");
    View view{doc, {.family = prism::render::FontRole::Mono, .padding = 0}};
    CHECK(drawn_color(view, "kw other") != std::nullopt);
    CHECK(drawn_color(view, "kw") == std::nullopt);
    repository().add_folder(folder.dir);
    CHECK(drawn_color(view, "kw") == fixed_theme().syntax_keyword);
}

TEST_CASE("a glob with many stars does not take exponential time") {
    TempFolder folder;
    folder.write("star.xml", toy_xml("Star", "******************************x", 1, 0, "<item>kw</item>"));
    Repository repo;
    repo.add_folder(folder.dir);
    const auto start = std::chrono::steady_clock::now();
    CHECK(repo.name_for_file("abcdefghijklmnopqrstuvwxy.txt") == std::nullopt);
    CHECK(repo.name_for_file("abcdefghijklmnopqrstuvwxy-ends-in-x") == "Star");
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
}

TEST_CASE("a chain of includes far longer than the cap does not crash") {
    std::string contexts;
    for (int i = 0; i < 20000; ++i)
        contexts += "<context name=\"c" + std::to_string(i) + "\" attribute=\"Normal\"><IncludeRules context=\"c" +
                    std::to_string(i + 1) + "\"/></context>";
    contexts += "<context name=\"c20000\" attribute=\"Normal\"/>";
    const std::string xml = "<language name=\"Chain\" section=\"S\" extensions=\"*.ch\" version=\"1\">"
        "<highlighting>" + items + "<contexts>" + contexts + "</contexts></highlighting></language>";
    TempFolder folder;
    folder.write("chain.xml", xml);
    Repository repo;
    repo.add_folder(folder.dir);
    const KdeHighlighter* chain = repo.by_name("Chain");
    REQUIRE(chain != nullptr);
    CHECK(highlight(*chain, "anything").empty());
}

TEST_CASE("a chain of keyword-list includes far longer than the cap does not crash") {
    std::string lists;
    for (int i = 0; i < 20000; ++i)
        lists += "<list name=\"l" + std::to_string(i) + "\"><include>l" + std::to_string(i + 1) + "</include></list>";
    lists += "<list name=\"l20000\"><item>deep</item></list>";
    const std::string xml = "<language name=\"ListChain\" section=\"S\" extensions=\"*.lc\" version=\"1\">"
        "<highlighting>" + items + lists + "<contexts><context name=\"Normal\" attribute=\"Normal\">"
        "<keyword attribute=\"Keyword\" String=\"l0\"/></context></contexts></highlighting></language>";
    TempFolder folder;
    folder.write("lc.xml", xml);
    Repository repo;
    repo.add_folder(folder.dir);
    const KdeHighlighter* h = repo.by_name("ListChain");
    REQUIRE(h != nullptr);
    CHECK_FALSE(keyword_at(highlight(*h, "deep"), 0, 4));
}

TEST_CASE("an include cycle terminates") {
    const std::string xml = "<language name=\"Cycle\" section=\"S\" extensions=\"*.cy\" version=\"1\">"
        "<highlighting>" + items + "<contexts>"
        "<context name=\"A\" attribute=\"Normal\"><IncludeRules context=\"B\"/></context>"
        "<context name=\"B\" attribute=\"Normal\"><IncludeRules context=\"A\"/></context>"
        "</contexts></highlighting></language>";
    TempFolder folder;
    folder.write("cy.xml", xml);
    Repository repo;
    repo.add_folder(folder.dir);
    const KdeHighlighter* h = repo.by_name("Cycle");
    REQUIRE(h != nullptr);
    CHECK(highlight(*h, "x").empty());
}

TEST_CASE("file globs: ?, character classes, ranges, negated classes, and letter case that counts") {
    TempFolder folder;
    folder.write("a.xml", toy_xml("Q", "?.q", 1, 0, "<item>k</item>"));
    folder.write("b.xml", toy_xml("Cls", "*.[ch]", 1, 0, "<item>k</item>"));
    folder.write("c.xml", toy_xml("Range", "v[0-9].r", 1, 0, "<item>k</item>"));
    folder.write("d.xml", toy_xml("Neg", "*.n[!a-c]", 1, 0, "<item>k</item>"));
    folder.write("e.xml", toy_xml("Upper", "*.U", 1, 0, "<item>k</item>"));
    Repository repo;
    repo.add_folder(folder.dir);

    CHECK(repo.name_for_file("x.q") == "Q");
    CHECK_FALSE(repo.name_for_file("xy.q").has_value());
    CHECK(repo.name_for_file("main.h") == "Cls");
    CHECK_FALSE(repo.name_for_file("main.x").has_value());
    CHECK(repo.name_for_file("v7.r") == "Range");
    CHECK_FALSE(repo.name_for_file("vx.r").has_value());
    CHECK(repo.name_for_file("f.nz") == "Neg");
    CHECK_FALSE(repo.name_for_file("f.nb").has_value());
    CHECK(repo.name_for_file("f.U") == "Upper");
    CHECK_FALSE(repo.name_for_file("f.u").has_value());   // KDE compares globs case-sensitively
}

TEST_CASE("two files with one name and version: the first file name wins, whatever the directory order") {
    TempFolder folder;
    folder.write("b.xml", toy_xml("Toy", "*.toy", 1, 0, "<item>beta</item>"));
    folder.write("a.xml", toy_xml("Toy", "*.toy", 1, 0, "<item>alpha</item>"));
    Repository repo;
    repo.add_folder(folder.dir);

    CHECK(keyword_at(highlight(*repo.by_name("toy"), "alpha"), 0, 5));
}

TEST_CASE("a definition added later reaches a highlighter that was built before it") {
    TempFolder first, second;
    first.write("toy.xml", toy_xml("Toy", "*.toy", 1, 0, "<include>words##Shared</include>"));
    second.write("shared.xml",
                 "<language name=\"Shared\" section=\"Sources\" extensions=\"*.shared\" version=\"1\">"
                 "<highlighting>" + items + "<list name=\"words\"><item>shared</item></list>"
                 "<contexts><context name=\"Normal\" attribute=\"Normal\"/></contexts></highlighting></language>");
    Repository repo;
    repo.add_folder(first.dir);
    CHECK_FALSE(keyword_at(highlight(*repo.by_name("toy"), "shared"), 0, 6));

    repo.add_folder(second.dir);
    CHECK(keyword_at(highlight(*repo.by_name("toy"), "shared"), 0, 6));
}

TEST_CASE("a diff keeps PRISM's red and green whatever a folder defines") {
    TempFolder folder;
    folder.write("diff.xml", toy_xml("Diff", "*.diff;*.patch", 1, 0, "<item>kw</item>"));
    install_repository_lookup();
    repository().add_folder(folder.dir);
    for (const std::string_view name : {"diff", "Diff", "patch", "Patch"}) {
        std::vector<Span> spans;
        highlighter(name)->highlight("-gone", 0, spans);
        REQUIRE(spans.size() == 1);
        CHECK(spans[0].style == Style::removed_line);
    }
}
