// text::syntax: KDE syntax definition XML read into the definition model.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/syntax.hpp>

#include <string>

using namespace prism::text::syntax;

namespace {

// A language with a highlighting section around `body`, for the tests that need more than a header.
std::string language(const std::string& body) {
    return "<language name=\"Toy\" section=\"Sources\" extensions=\"*.toy\" version=\"1\">"
           "<highlighting>" + body + "</highlighting></language>";
}

const ItemData* item_named(const Definition& d, const std::string& name) {
    for (const auto& item : d.item_datas)
        if (item.name == name) return &item;
    return nullptr;
}

} // namespace

TEST_CASE("a header gives name, extensions, mimetypes and priority") {
    const auto d = parse_definition(
        R"(<language name="Toy" section="Sources" extensions="*.toy;*.ty" mimetype="text/x-toy" priority="5" version="3" license="MIT">
             <highlighting><contexts/></highlighting>
           </language>)");
    REQUIRE(d.has_value());
    CHECK(d->name == "Toy");
    CHECK(d->section == "Sources");
    CHECK(d->extensions == std::vector<std::string>{"*.toy", "*.ty"});
    CHECK(d->mimetypes == std::vector<std::string>{"text/x-toy"});
    CHECK(d->priority == 5);
    CHECK(d->version == 3);
    CHECK(d->license == "MIT");
}

TEST_CASE("contexts, rules and item datas are read in order") {
    const auto d = parse_definition(language(
        R"(<list name="kw"><item>if</item></list>
           <contexts>
             <context name="Normal" attribute="Normal" lineEndContext="#stay">
               <DetectChar attribute="String" context="str" char="&quot;"/>
               <keyword attribute="Keyword" String="kw"/>
             </context>
             <context name="str" attribute="String" lineEndContext="#pop"/>
           </contexts>
           <itemDatas>
             <itemData name="Normal" defStyleNum="dsNormal"/>
             <itemData name="String" defStyleNum="dsString"/>
           </itemDatas>)"));
    REQUIRE(d.has_value());
    REQUIRE(d->contexts.size() == 2);
    CHECK(d->contexts[0].name == "Normal");
    CHECK(d->contexts[1].name == "str");
    REQUIRE(d->contexts[0].rules.size() == 2);
    CHECK(d->contexts[0].rules[0].kind == RuleKind::DetectChar);
    CHECK(d->contexts[0].rules[0].char0 == U'"');
    CHECK(d->contexts[0].rules[0].context.push == "str");
    CHECK(d->contexts[0].rules[1].kind == RuleKind::keyword);
    CHECK(d->contexts[0].rules[1].string == "kw");
    REQUIRE(item_named(*d, "String") != nullptr);
    CHECK(item_named(*d, "String")->style == DefaultStyle::string);
}

TEST_CASE("context switches parse") {
    const auto switch_of = [](const std::string& target) {
        const auto d = parse_definition(language(
            "<contexts><context name=\"A\" attribute=\"Normal\">"
            "<DetectChar char=\"x\" context=\"" + target + "\"/>"
            "</context></contexts>"));
        REQUIRE(d.has_value());
        return d->contexts[0].rules[0].context;
    };
    CHECK(switch_of("#stay") == ContextSwitch{0, ""});
    CHECK(switch_of("#pop#pop") == ContextSwitch{2, ""});
    CHECK(switch_of("#pop!Other") == ContextSwitch{1, "Other"});
    CHECK(switch_of("Cmt##Doxygen") == ContextSwitch{0, "Cmt##Doxygen"});
}

TEST_CASE("keyword lists keep their items, trimmed") {
    const auto d = parse_definition(language(
        R"(<list name="kw"><item> if </item><item>else</item></list>)"));
    REQUIRE(d.has_value());
    CHECK(d->keyword_lists.at("kw") == std::vector<std::string>{"if", "else"});
}

TEST_CASE("a list's includes are kept apart from its items") {
    const auto d = parse_definition(language(
        R"(<list name="kw"><item>kw1</item></list>
           <list name="all"><include>kw</include><item>x</item></list>)"));
    REQUIRE(d.has_value());
    CHECK(d->keyword_lists.at("all") == std::vector<std::string>{"x"});
    CHECK(d->list_includes.at("all") == std::vector<std::string>{"kw"});
}

TEST_CASE("a malformed file gives nullopt and an error") {
    std::string error;
    CHECK_FALSE(parse_definition("<language", &error).has_value());
    CHECK_FALSE(error.empty());
}

TEST_CASE("entities in a definition's DOCTYPE are expanded") {
    const auto d = parse_definition(
        R"xml(<!DOCTYPE language [ <!ENTITY int "(?:[0-9]+)"> ]>
           <language name="Toy" extensions="*.toy">
             <highlighting><contexts>
               <context name="Normal" attribute="Normal">
                 <RegExpr attribute="Dec" context="#stay" String="&int;"/>
               </context>
             </contexts></highlighting>
           </language>)xml");
    REQUIRE(d.has_value());
    REQUIRE(d->contexts.size() == 1);
    REQUIRE(d->contexts[0].rules.size() == 1);
    CHECK(d->contexts[0].rules[0].string == "(?:[0-9]+)");
}

TEST_CASE("parse_header reads the header and no contexts") {
    const auto d = parse_header(language(
        "<contexts><context name=\"Normal\" attribute=\"Normal\"/></contexts>"));
    REQUIRE(d.has_value());
    CHECK(d->name == "Toy");
    CHECK(d->extensions == std::vector<std::string>{"*.toy"});
    CHECK(d->contexts.empty());
}
