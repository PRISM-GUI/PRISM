// KdeHighlighter against KDE's own reference highlighting (autotests/reference of KSyntaxHighlighting,
// fetched by scripts/fetch_kde_syntax_tests.py into tests/data/kde), one file per language.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/syntax.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace prism::text::syntax;
namespace fs = std::filesystem;

namespace {

// Where scripts/fetch_kde_syntax_tests.py put KDE's files; the meson test runs the script first.
const fs::path data = std::getenv("PRISM_KDE_DATA") ? std::getenv("PRISM_KDE_DATA") : "";
constexpr std::size_t expected_inputs = 8;

// Inputs the engine does not match yet, with why. A test that no longer fails here must leave this map.
const std::map<std::string, std::string> known_failing = {};

std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream out;
    out << in.rdbuf();
    return out.str();
}

// KDE's test reads its inputs with a QTextStream, which drops a leading UTF-8 byte order mark.
std::string without_bom(std::string text) {
    constexpr std::string_view bom = "\xEF\xBB\xBF";
    return text.starts_with(bom) ? text.substr(bom.size()) : text;
}

std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

// The reference's form of one line: each run as <ItemName>text</ItemName>, then <br/>.
// KDE names the runs of a context without an item data "dsNormal".
std::string render(std::string_view line, const std::vector<Run>& runs) {
    std::string out;
    for (const auto& run : runs) {
        const std::string name = run.item ? run.item->name : "dsNormal";
        out += "<" + name + ">" + std::string(line.substr(run.begin, run.end - run.begin)) + "</" + name + ">";
    }
    return out + "<br/>";
}

std::vector<std::string> highlight_file(const KdeHighlighter& h, const std::vector<std::string>& lines) {
    std::vector<std::string> out;
    KdeHighlighter::State state = 0;
    for (const auto& line : lines) {
        std::vector<Run> runs;
        state = h.runs(line, state, runs);
        out.push_back(render(line, runs));
    }
    return out;
}

// The hint file next to an input names its definition; without one, the file name does.
std::string definition_name(const Repository& repo, const std::string& input) {
    const auto hint = data / "input" / (input + ".syntax");
    const auto hint_lines = fs::exists(hint) ? lines_of(read_file(hint)) : std::vector<std::string>{};
    if (!hint_lines.empty()) return hint_lines.front();
    return repo.name_for_file(input).value_or("");
}

std::string first_difference(const std::vector<std::string>& got, const std::vector<std::string>& want) {
    for (std::size_t i = 0; i < std::max(got.size(), want.size()); ++i) {
        const std::string g = i < got.size() ? got[i] : "(missing)";
        const std::string w = i < want.size() ? want[i] : "(missing)";
        if (g != w) return "line " + std::to_string(i + 1) + "\n  got:  " + g + "\n  want: " + w;
    }
    return "";
}

} // namespace

TEST_CASE("KDE reference highlighting") {
    Repository repo;
    REQUIRE_MESSAGE(!data.empty(), "PRISM_KDE_DATA is not set: run through scripts/fetch_kde_syntax_tests.py");
    repo.add_folder(data / "syntax");
    std::size_t inputs = 0;
    for (const auto& entry : fs::directory_iterator(data / "input")) {
        const std::string input = entry.path().filename().string();
        if (input.ends_with(".syntax")) continue;
        ++inputs;
        SUBCASE(input.c_str()) {
            const auto name = definition_name(repo, input);
            const auto* highlighter = repo.by_name(name);
            REQUIRE_MESSAGE(highlighter, "no definition '" << name << "'");
            const auto got = highlight_file(*highlighter, lines_of(without_bom(read_file(entry.path()))));
            const auto want = lines_of(read_file(data / "reference" / (input + ".ref")));
            const auto diff = first_difference(got, want);
            if (known_failing.contains(input)) {
                CHECK_MESSAGE(!diff.empty(), input << " now matches: remove it from known_failing");
            } else {
                CHECK_MESSAGE(diff.empty(), input << " first differs at " << diff);
            }
        }
    }
    CHECK_MESSAGE(inputs == expected_inputs, "found " << inputs << " inputs, not " << expected_inputs);
}

TEST_CASE("every fetched KDE definition parses") {
    REQUIRE(!data.empty());
    for (const auto& entry : fs::directory_iterator(data / "syntax")) {
        std::string error;
        const auto def = parse_definition(read_file(entry.path()), &error);
        CHECK_MESSAGE(def, entry.path().filename().string() << ": " << error);
    }
}
