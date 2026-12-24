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

TEST_CASE("#pop(N) pops N contexts, one or two digits") {
    const auto switch_of = [](const std::string& target) {
        const auto d = parse_definition(language(
            "<contexts><context name=\"A\" attribute=\"Normal\">"
            "<DetectChar char=\"x\" context=\"" + target + "\"/>"
            "</context></contexts>"));
        REQUIRE(d.has_value());
        return d->contexts[0].rules[0].context;
    };
    CHECK(switch_of("#pop(3)") == ContextSwitch{3, ""});
    CHECK(switch_of("#pop(12)!Other") == ContextSwitch{12, "Other"});
    CHECK(switch_of("#pop(2)#pop") == ContextSwitch{3, ""});
}

TEST_CASE("a rule knows whether it states insensitive") {
    const auto d = parse_definition(language(
        R"(<contexts><context name="A" attribute="Normal">
             <keyword String="a"/>
             <keyword String="a" insensitive="false"/>
             <keyword String="a" insensitive="true"/>
           </context></contexts>)"));
    REQUIRE(d.has_value());
    const auto& rules = d->contexts[0].rules;
    CHECK_FALSE(rules[0].has_insensitive);
    CHECK((rules[1].has_insensitive && !rules[1].insensitive));
    CHECK((rules[2].has_insensitive && rules[2].insensitive));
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

TEST_CASE("a context with only fallthroughContext falls through") {
    const auto d = parse_definition(language(
        R"(<contexts>
             <context name="A" attribute="Normal" fallthroughContext="#pop"/>
             <context name="B" attribute="Normal" fallthroughContext="#stay"/>
           </contexts>)"));
    REQUIRE(d.has_value());
    REQUIRE(d->contexts.size() == 2);
    CHECK(d->contexts[0].has_fallthrough);
    CHECK(d->contexts[0].fallthrough == ContextSwitch{1, ""});
    CHECK_FALSE(d->contexts[1].has_fallthrough);
}

TEST_CASE("IncludeRules reads includeAttrib") {
    const auto d = parse_definition(language(
        R"(<contexts><context name="A" attribute="Normal">
             <IncludeRules context="##C" includeAttrib="true"/>
             <IncludeRules context="##D"/>
           </context></contexts>)"));
    REQUIRE(d.has_value());
    const auto& rules = d->contexts[0].rules;
    REQUIRE(rules.size() == 2);
    CHECK(rules[0].kind == RuleKind::IncludeRules);
    CHECK(rules[0].include == "##C");
    CHECK(rules[0].include_attrib);
    CHECK_FALSE(rules[1].include_attrib);
}

TEST_CASE("rules keep their own delimiters") {
    const auto d = parse_definition(language(
        R"(<contexts><context name="A" attribute="Normal">
             <keyword attribute="Keyword" String="kw" weakDeliminator="-" additionalDeliminator="."/>
             <keyword attribute="Keyword" String="kw"/>
           </context></contexts>)"));
    REQUIRE(d.has_value());
    const auto& rules = d->contexts[0].rules;
    REQUIRE(rules.size() == 2);
    CHECK(rules[0].weak_delimiters == "-");
    CHECK(rules[0].additional_delimiters == ".");
    CHECK(rules[1].weak_delimiters.empty());
    CHECK(rules[1].additional_delimiters.empty());
}

std::string rule_with_entities(const std::string& declarations, const std::string& string_attribute) {
    return "<!DOCTYPE language [ " + declarations + " ]>"
           "<language name=\"Toy\" extensions=\"*.toy\"><highlighting><contexts>"
           "<context name=\"Normal\" attribute=\"Normal\">"
           "<RegExpr attribute=\"Dec\" context=\"#stay\" String=\"" + string_attribute + "\"/>"
           "</context></contexts></highlighting></language>";
}

TEST_CASE("an entity's value is expanded in turn, as an XML parser does") {
    const auto d = parse_definition(rule_with_entities("<!ENTITY a \"(&b;)\"> <!ENTITY b \"z\">", "&a;"));
    REQUIRE(d.has_value());
    CHECK(d->contexts[0].rules[0].string == "(z)");
}

TEST_CASE("a quote in an entity's value stays inside the attribute that uses it") {
    const auto d = parse_definition(rule_with_entities("<!ENTITY q '[^\"&apos;]'>", "a&q;b"));
    REQUIRE(d.has_value());
    CHECK(d->contexts[0].rules[0].string == "a[^\"']b");
}

TEST_CASE("entities that refer to each other fail") {
    std::string error;
    CHECK_FALSE(parse_definition(rule_with_entities("<!ENTITY a \"&b;\"> <!ENTITY b \"&a;\">", "&a;"), &error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("entities that multiply into nothing fail instead of running for ever") {
    std::string decls = "<!ENTITY e0 \"\"> ";
    for (int i = 1; i <= 15; ++i)
        decls += "<!ENTITY e" + std::to_string(i) + " \"&e" + std::to_string(i - 1) + ";&e" + std::to_string(i - 1) +
                 ";&e" + std::to_string(i - 1) + ";&e" + std::to_string(i - 1) + ";\"> ";
    std::string error;
    CHECK_FALSE(parse_definition(rule_with_entities(decls, "&e15;"), &error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("an expansion past the limit fails") {
    std::string xml = "<!DOCTYPE language [ <!ENTITY big \"" + std::string(1000, 'x') + "\"> ]>"
                      "<language name=\"Toy\"><highlighting><contexts><context name=\"N\" attribute=\"Normal\">"
                      "<keyword String=\"";
    for (int i = 0; i < 2000; ++i) xml += "&big;";
    xml += "\"/></context></contexts></highlighting></language>";
    std::string error;
    CHECK_FALSE(parse_definition(xml, &error).has_value());
    CHECK_FALSE(error.empty());
}

TEST_CASE("more than 1000 entity declarations fail") {
    std::string xml = "<!DOCTYPE language [ ";
    for (int i = 0; i <= 1000; ++i) xml += "<!ENTITY e" + std::to_string(i) + " \"x\"> ";
    xml += "]><language name=\"Toy\"/>";
    std::string error;
    CHECK_FALSE(parse_definition(xml, &error).has_value());
    CHECK_FALSE(error.empty());
}

TEST_CASE("rules nest three levels deep, the third level has no children") {
    const auto d = parse_definition(language(
        R"(<contexts><context name="A" attribute="Normal">
             <Int attribute="Dec" context="#stay">
               <AnyChar String="a"><AnyChar String="b"><AnyChar String="c"/></AnyChar></AnyChar>
             </Int>
           </context></contexts>)"));
    REQUIRE(d.has_value());
    const auto& top = d->contexts[0].rules[0];
    REQUIRE(top.children.size() == 1);
    REQUIRE(top.children[0].children.size() == 1);
    CHECK(top.children[0].children[0].children.empty());
}

TEST_CASE("a context reads stopEmptyLineContextSwitchLoop") {
    const auto d = parse_definition(language(
        R"(<contexts>
             <context name="A" attribute="Normal" lineEmptyContext="#pop" stopEmptyLineContextSwitchLoop="true"/>
             <context name="B" attribute="Normal"/>
           </contexts>)"));
    REQUIRE(d.has_value());
    CHECK(d->contexts[0].stop_empty_line_loop);
    CHECK_FALSE(d->contexts[1].stop_empty_line_loop);
}

TEST_CASE("a small definition may reuse an entity many times") {
    std::string xml = "<!DOCTYPE language [ <!ENTITY big \"" + std::string(1000, 'x') + "\"> ]>"
                      "<language name=\"Toy\"><highlighting><contexts><context name=\"N\" attribute=\"Normal\">"
                      "<keyword String=\"";
    for (int i = 0; i < 20; ++i) xml += "&big;";
    xml += "\"/></context></contexts></highlighting></language>";
    CHECK(parse_definition(xml).has_value());
}

TEST_CASE("parse_header does not read the body, and still expands entities in the header") {
    const auto d = parse_header(
        R"xml(<!DOCTYPE language [ <!ENTITY ext "*.toy;*.ty"> ]>
           <language name="Toy" extensions="&ext;" version="2"><highlighting><<< not xml at all)xml");
    REQUIRE(d.has_value());
    CHECK(d->extensions == std::vector<std::string>{"*.toy", "*.ty"});
    CHECK(d->version == 2);
}

TEST_CASE("attributes read as KDE writes them: casesensitive=\"0\", \"1\" for true, char1, non-ASCII chars, unknown elements") {
    const auto d = parse_definition(
        R"(<language name="Toy"><general><keywords casesensitive="0"/></general>
             <highlighting><contexts><context name="N" attribute="Normal">
               <Detect2Chars attribute="Normal" char="/" char1="*" context="#stay"/>
               <DetectChar attribute="Normal" char="é" dynamic="1" context="#stay"/>
               <NotARule attribute="Normal"/>
             </context></contexts></highlighting></language>)");
    REQUIRE(d.has_value());
    CHECK_FALSE(d->case_sensitive);
    const auto& rules = d->contexts.at(0).rules;
    REQUIRE(rules.size() == 2);
    CHECK((rules[0].char0 == U'/' && rules[0].char1 == U'*'));
    CHECK((rules[1].char0 == U'\u00e9' && rules[1].dynamic));
}

TEST_CASE("a definition says how its language writes a comment") {
    const auto def = prism::text::syntax::parse_definition(
        R"(<language name="L"><highlighting><contexts><context name="n" attribute="N"/></contexts><itemDatas><itemData name="N" defStyleNum="dsNormal"/></itemDatas></highlighting>)"
        R"(<general><comments><comment name="singleLine" start="//"/><comment name="multiLine" start="/*" end="*/" region="C"/></comments></general></language>)");
    REQUIRE(def);
    CHECK(def->comments == prism::text::CommentMarks{"//", "/*", "*/"});
}
