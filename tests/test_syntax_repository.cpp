// text::syntax::Repository: KDE definition folders, found by name and by file name.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/syntax.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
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
