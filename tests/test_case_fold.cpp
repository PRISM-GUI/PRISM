#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/core/case_fold.hpp>

#include <string>
#include <utility>

using namespace prism;

TEST_CASE("letters of many scripts lose their case, each in as many bytes") {
    const std::pair<std::string, std::string> cases[] = {
        {"ÉCLAIR Œuvre ÅÄÖ Ÿ", "éclair œuvre åäö ÿ"}, {"ŁÓDŹ ŠKODA ĞŞ", "łódź škoda ğş"},
        {"ΆΛΦΑ ΣΟΦΟΣ", "άλφα σοφοσ"},                  {"ЁЖИК Київ ЇЖАК", "ёжик київ їжак"},
        {"TIẾNG VIỆT ƠƯ", "tiếng việt ơư"},            {"ＡＢＣ", "ａｂｃ"},
    };
    for (const auto& [text, folded] : cases) {
        CHECK(core::fold_case(text) == folded);
        CHECK(text.size() == folded.size());
    }
    CHECK(core::fold_case("σοφός") == core::fold_case("ΣΟΦΌΣ"));   // a sigma at a word's end
    CHECK(core::fold_case_beyond_ascii("AÉ") == "Aé");
}

TEST_CASE("what is no capital, or has no small letter as long, stays") {
    for (const std::string text : {"×÷ßıİẞ", "日本語 🎉 €", "\xC3", "\xE1\xBA", "a\x80\xFF" "b", "\xC3Z", ""})
        CHECK(core::fold_case_beyond_ascii(text) == text);
}
