// crdt::Doc::fork and crdt::Review: an agent edits a fork of one shared text, the user keeps
// editing the original, and the review shows what the agent changed so each change can be accepted
// into the original or dropped (doc/design/sync.md, later steps, item 6).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/core/connection.hpp>
#include <prism/core/field.hpp>
#include <prism/crdt/doc.hpp>
#include <prism/crdt/list.hpp>
#include <prism/crdt/review.hpp>
#include <prism/text/document.hpp>

#include <ycpp/any.hpp>
#include <ycpp/text.hpp>

#include "../src/crdt/review_build.hpp"

#include <cstddef>
#include <cstdint>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace prism;
using namespace prism::crdt;
using namespace prism::text;

namespace {

// Whether a span of `style` in `block` covers the block bytes [begin, end).
bool marked(const Document& doc, std::size_t block, Style style, std::size_t begin, std::size_t end) {
    for (const Span& span : doc[block].spans)
        if (span.style == style && span.begin <= begin && span.end >= end) return true;
    return false;
}

// The text one change covers in the review's own document.
std::string covers(const Review& review, std::size_t index) {
    return review.document().text(review.changes()[index].range);
}

// How many times `part` appears in `text`, overlaps included: what a change written twice shows as.
std::size_t times(std::string_view text, std::string_view part) {
    if (part.empty()) return 0;
    std::size_t seen = 0;
    for (std::size_t at = text.find(part); at != std::string_view::npos; at = text.find(part, at + 1))
        ++seen;
    return seen;
}

// Two Doc replicas of one plain text, wired both ways: what an accepted change reaches.
struct Peers {
    Doc a;
    Doc b;
    Document text_a;
    Document text_b;
    core::Connection to_b;
    core::Connection to_a;

    Peers() {
        a.bind_text("text", text_a);
        b.bind_text("text", text_b);
        to_b = a.on_update().connect([this](std::span<const std::byte> update) { b.apply_update(update); });
        to_a = b.on_update().connect([this](std::span<const std::byte> update) { a.apply_update(update); });
    }
};

} // namespace

TEST_CASE("a fork holds the original's fields, lists and texts, and an edit stays on its side") {
    Doc original;
    core::Field<std::string> name{"initial"};
    List<int> numbers;
    Document text;
    original.bind("name", name);
    original.bind_list("numbers", numbers);
    original.bind_text("text", text);
    name.set("alpha");
    numbers.push_back(1);
    numbers.push_back(2);
    text.insert(text.end(), "hello");

    Doc fork = original.fork();
    CHECK(fork.client_id() != original.client_id());

    core::Field<std::string> forked_name{"elsewhere"};
    List<int> forked_numbers;
    Document forked_text;
    fork.bind("name", forked_name);
    fork.bind_list("numbers", forked_numbers);
    fork.bind_text("text", forked_text);

    CHECK(forked_name.get() == "alpha");
    REQUIRE(forked_numbers.size() == 2);
    CHECK(forked_numbers[0] == 1);
    CHECK(forked_numbers[1] == 2);
    CHECK(forked_text.text() == "hello");

    forked_text.insert(forked_text.end(), " there");
    CHECK(fork.text("text") == "hello there");
    CHECK(text.text() == "hello");
}

TEST_CASE("a review shows an inserted word, a deleted word and a bold run as three changes") {
    Doc original;
    Document text;
    original.bind_rich_text("text", text);
    text.insert(text.end(), "alpha beta gamma");
    Doc fork = original.fork();
    Document agent;
    fork.bind_rich_text("text", agent);

    agent.insert({0, 0}, "new ");
    agent.erase({{0, 10}, {0, 15}});
    agent.style({{0, 10}, {0, 15}}, Style::strong);

    Review review = original.review(fork, "text");
    REQUIRE(review.size() == 3);

    const std::vector<Review::Change>& changes = review.changes();
    CHECK((changes[0] == Review::Change{Review::Kind::inserted, Range{{0, 0}, {0, 4}}}));
    CHECK((changes[1] == Review::Change{Review::Kind::deleted, Range{{0, 10}, {0, 15}}}));
    CHECK((changes[2] == Review::Change{Review::Kind::formatted, Range{{0, 15}, {0, 20}}}));
    CHECK(covers(review, 0) == "new ");
    CHECK(covers(review, 1) == "beta ");
    CHECK(covers(review, 2) == "gamma");

    CHECK(review.document().text() == "new alpha beta gamma");
    CHECK(marked(review.document(), 0, Style::inserted, 0, 4));
    CHECK(marked(review.document(), 0, Style::deleted, 10, 15));
    CHECK(marked(review.document(), 0, Style::strong, 15, 20));
    CHECK(marked(review.document(), 0, Style::inserted, 15, 20));
}

TEST_CASE("the text the user typed after the fork is not a change") {
    Doc original;
    Document text;
    original.bind_text("text", text);
    text.insert(text.end(), "alpha");
    Doc fork = original.fork();
    Document agent;
    fork.bind_text("text", agent);

    text.insert(text.end(), " beta");
    // Not "agent ": the binding writes the smallest diff, and "agent alpha" shares a leading "a"
    // with "alpha", so the agent's insert would really be "gent a" after that "a".
    agent.insert({0, 0}, "new ");

    Review review = original.review(fork, "text");
    REQUIRE(review.size() == 1);
    CHECK(review.changes()[0].kind == Review::Kind::inserted);
    CHECK(covers(review, 0) == "new ");
    CHECK(review.document().text() == "new alpha beta");
}

TEST_CASE("accepting a change writes it to the original and to its peers, and undo takes it back") {
    Peers peers;
    Doc fork = peers.a.fork();
    Document agent;
    fork.bind_text("text", agent);
    agent.insert({0, 0}, "hello ");

    Review review = peers.a.review(fork, "text");
    REQUIRE(review.size() == 1);
    review.accept(0);

    CHECK(review.size() == 0);
    CHECK(review.document().text() == "hello ");
    CHECK(peers.text_a.text() == "hello ");
    CHECK(peers.text_b.text() == "hello ");

    CHECK(peers.text_a.undo());
    CHECK(peers.text_a.text().empty());
    CHECK(peers.text_b.text().empty());
}

TEST_CASE("rejecting a change leaves the original alone and drops it from the review") {
    Doc original;
    Document text;
    original.bind_text("text", text);
    text.insert(text.end(), "keep");
    Doc fork = original.fork();
    Document agent;
    fork.bind_text("text", agent);
    agent.insert(agent.end(), " added");

    Review review = original.review(fork, "text");
    REQUIRE(review.size() == 1);
    review.reject(0);

    CHECK(review.size() == 0);
    CHECK(review.document().text() == "keep");
    CHECK(text.text() == "keep");
}

TEST_CASE("accept all keeps every change, and reject all keeps none") {
    SUBCASE("accept all") {
        Doc original;
        Document text;
        original.bind_text("text", text);
        text.insert(text.end(), "alpha");
        Doc fork = original.fork();
        Document agent;
        fork.bind_text("text", agent);
        agent.insert({0, 0}, "one ");
        agent.insert(agent.end(), " two");

        Review review = original.review(fork, "text");
        REQUIRE(review.size() == 2);
        const std::string merged = review.document().text();
        review.accept_all();

        CHECK(review.size() == 0);
        CHECK(review.document().text() == merged);
        CHECK(text.text() == merged);
    }

    SUBCASE("reject all") {
        Doc original;
        Document text;
        original.bind_text("text", text);
        text.insert(text.end(), "alpha");
        Doc fork = original.fork();
        Document agent;
        fork.bind_text("text", agent);
        agent.insert({0, 0}, "one ");
        agent.insert(agent.end(), " two");

        Review review = original.review(fork, "text");
        REQUIRE(review.size() == 2);
        review.reject_all();

        CHECK(review.size() == 0);
        CHECK(review.document().text() == "alpha");
        CHECK(text.text() == "alpha");
    }
}

TEST_CASE("a change accepted once is not shown again and not written twice") {
    Doc original;
    Document text;
    original.bind_text("text", text);
    text.insert(text.end(), "mid");
    Doc fork = original.fork();
    Document agent;
    fork.bind_text("text", agent);
    agent.insert({0, 0}, "a");
    agent.insert(agent.end(), "b");

    Review review = original.review(fork, "text");
    REQUIRE(review.size() == 2);
    CHECK(covers(review, 0) == "a");
    CHECK(covers(review, 1) == "b");

    review.accept(0);

    REQUIRE(review.size() == 1);
    CHECK(text.text() == "amid");
    CHECK(times(review.document().text(), "a") == 1);
    CHECK(covers(review, 0) == "b");

    review.accept(0);

    CHECK(review.size() == 0);
    CHECK(text.text() == "amidb");
    CHECK(times(text.text(), "a") == 1);
}

TEST_CASE("building a review writes nothing to the original or to the fork") {
    Peers peers;
    Doc fork = peers.a.fork();
    Document agent;
    fork.bind_text("text", agent);
    agent.insert({0, 0}, "agent ");

    std::size_t original_updates = 0;
    std::size_t fork_updates = 0;
    core::Connection counted_original = peers.a.on_update().connect(
        [&original_updates](std::span<const std::byte>) { ++original_updates; });
    core::Connection counted_fork =
        fork.on_update().connect([&fork_updates](std::span<const std::byte>) { ++fork_updates; });

    Review review = peers.a.review(fork, "text");
    REQUIRE(review.size() == 1);

    CHECK(original_updates == 0);
    CHECK(fork_updates == 0);
    CHECK(peers.text_a.text().empty());
    CHECK(peers.text_b.text().empty());
    CHECK(agent.text() == "agent ");
}

TEST_CASE("a deletion the user made by hand no longer shows") {
    Doc original;
    Document text;
    original.bind_text("text", text);
    text.insert(text.end(), "keep drop");
    Doc fork = original.fork();
    Document agent;
    fork.bind_text("text", agent);

    text.erase({{0, 4}, {0, 9}});
    agent.erase({{0, 4}, {0, 9}});

    Review review = original.review(fork, "text");
    CHECK(review.size() == 0);
    CHECK(review.document().text() == "keep");
}

TEST_CASE("a plain text reviews as a rich one does") {
    Doc original;
    Document text;
    original.bind_text("text", text);
    text.insert(text.end(), "note");
    Doc fork = original.fork();
    Document agent;
    fork.bind_text("text", agent);

    text.style({{0, 0}, {0, 4}}, Style::strong);   // the user's own decoration, shared by neither
    agent.insert(agent.end(), " two");

    Review review = original.review(fork, "text");
    REQUIRE(review.size() == 1);
    CHECK(review.changes()[0].kind == Review::Kind::inserted);
    CHECK(covers(review, 0) == " two");

    review.accept(0);
    CHECK(text.text() == "note two");
}

TEST_CASE("accepting an inserted word keeps the agent's bold on it, and only on it") {
    Doc original;
    Document text;
    original.bind_rich_text("text", text);
    text.insert(text.end(), "alpha gamma");
    Doc fork = original.fork();
    Document agent;
    fork.bind_rich_text("text", agent);
    agent.insert({0, 6}, "bold ");
    agent.style({{0, 6}, {0, 11}}, Style::strong);

    Review review = original.review(fork, "text");
    REQUIRE(review.size() == 1);
    review.accept(0);

    CHECK(text.text() == "alpha bold gamma");
    REQUIRE(text[0].spans.size() == 1);
    CHECK((text[0].spans[0] == Span{6, 11, Style::strong, {}}));
}

TEST_CASE("accepting an inserted heading line gives the original a heading block") {
    Doc original;
    Document text;
    original.bind_rich_text("text", text);
    text.insert(text.end(), "body");
    Doc fork = original.fork();
    Document agent;
    fork.bind_rich_text("text", agent);
    agent.insert({0, 0}, "Title\n");
    agent.set_kind(0, BlockKind::heading, 1);

    Review review = original.review(fork, "text");
    REQUIRE(review.size() == 1);
    review.accept(0);

    CHECK(review.size() == 0);
    REQUIRE(text.size() == 2);
    CHECK(text.text() == "Title\nbody");
    CHECK(text[0].text == "Title");
    CHECK(text[0].kind == BlockKind::heading);
    CHECK(text[0].level == 1);
    CHECK(text[1].kind == BlockKind::paragraph);
}

TEST_CASE("accepting every change keeps the formatting an insertion brought") {
    SUBCASE("a bold word") {
        Doc original;
        Document text;
        original.bind_rich_text("text", text);
        text.insert(text.end(), "alpha gamma");
        Doc fork = original.fork();
        Document agent;
        fork.bind_rich_text("text", agent);
        agent.insert({0, 6}, "bold ");
        agent.style({{0, 6}, {0, 11}}, Style::strong);

        Review review = original.review(fork, "text");
        REQUIRE(review.size() == 1);
        review.accept_all();

        CHECK(text.text() == "alpha bold gamma");
        REQUIRE(text[0].spans.size() == 1);
        CHECK((text[0].spans[0] == Span{6, 11, Style::strong, {}}));
    }

    SUBCASE("a heading line") {
        Doc original;
        Document text;
        original.bind_rich_text("text", text);
        text.insert(text.end(), "body");
        Doc fork = original.fork();
        Document agent;
        fork.bind_rich_text("text", agent);
        agent.insert({0, 0}, "Title\n");
        agent.set_kind(0, BlockKind::heading, 1);

        Review review = original.review(fork, "text");
        REQUIRE(review.size() == 1);
        review.accept_all();

        CHECK(review.size() == 0);
        REQUIRE(text.size() == 2);
        CHECK(text[0].text == "Title");
        CHECK(text[0].kind == BlockKind::heading);
        CHECK(text[1].kind == BlockKind::paragraph);
    }
}

TEST_CASE("build reads a merged walk and the original's runs as marked text and changes") {
    const auto run = [](std::string text, ycpp::AnyMap attributes, std::uint64_t client,
                        std::uint32_t clock) {
        ycpp::TextRun made;   // built in steps: an aggregate would have to spell its five other fields
        made.text = std::move(text);
        made.attributes = std::move(attributes);
        made.id = ycpp::ID{client, clock};
        return made;
    };
    const auto ychange = [](std::string_view type) {
        return ycpp::AnyMap{.entries = {
                                {"ychange", ycpp::Any(ycpp::AnyMap{.entries = {
                                                                       {"type", ycpp::Any(type)},
                                                                   }})},
                            }};
    };
    const ycpp::AnyMap bold{.entries = {{"bold", ycpp::Any(true)}}};
    // The agent's text after "new " went in, "beta " came out and "gamma" was bolded.
    const std::vector<ycpp::TextRun> merged{
        run("new ", ychange("added"), 7, 0),
        run("alpha ", {}, 2, 0),
        run("beta ", ychange("removed"), 2, 6),
        run("gamma", bold, 2, 11),
    };
    // The original's own walk: everything its snapshot showed, the text the agent removed included,
    // minus the agent's addition.
    const std::vector<ycpp::TextRun> original{
        run("alpha ", {}, 2, 0),
        run("beta ", {}, 2, 6),
        run("gamma", {}, 2, 11),
    };

    const review_detail::Built built = review_detail::build(merged, original, {});
    REQUIRE(built.changes.size() == 3);
    CHECK((built.changes[0] == Review::Change{Review::Kind::inserted, Range{{0, 0}, {0, 4}}}));
    CHECK((built.changes[1] == Review::Change{Review::Kind::deleted, Range{{0, 10}, {0, 15}}}));
    CHECK((built.changes[2] == Review::Change{Review::Kind::formatted, Range{{0, 15}, {0, 20}}}));
    CHECK(built.document.text() == "new alpha beta gamma");
    CHECK(marked(built.document, 0, Style::inserted, 0, 4));
    CHECK(marked(built.document, 0, Style::deleted, 10, 15));
    CHECK(marked(built.document, 0, Style::strong, 15, 20));
    CHECK(marked(built.document, 0, Style::inserted, 15, 20));

    const review_detail::Built partly = review_detail::build(merged, original, {{7, 0}, {2, 11}});
    REQUIRE(partly.changes.size() == 1);
    CHECK(partly.changes[0].kind == Review::Kind::deleted);
    CHECK(partly.document.text() == "alpha beta gamma");

    const review_detail::Built all = review_detail::build(merged, original, {{7, 0}, {2, 6}, {2, 11}});
    CHECK(all.changes.empty());
    CHECK(all.document.text() == "alpha beta gamma");
    CHECK_FALSE(marked(all.document, 0, Style::deleted, 6, 11));
    CHECK_FALSE(marked(all.document, 0, Style::inserted, 0, 1));
    CHECK_FALSE(marked(all.document, 0, Style::strong, 11, 16));

    // One insertion comes back as several runs when their attributes differ: "Title", then the
    // newline carrying the block kind it was given. It is one change, and settling it hides them all.
    ycpp::AnyMap heading = ychange("added");
    heading.entries.emplace_back(std::pmr::string("header"), ycpp::Any(std::int64_t{1}));
    const std::vector<ycpp::TextRun> line{run("Title", ychange("added"), 9, 0), run("\n", heading, 9, 5),
                                          run("body", {}, 2, 0)};
    const std::vector<ycpp::TextRun> headless{run("body", {}, 2, 0)};

    const review_detail::Built whole = review_detail::build(line, headless, {});
    REQUIRE(whole.changes.size() == 1);
    CHECK((whole.changes[0] == Review::Change{Review::Kind::inserted, Range{{0, 0}, {1, 0}}}));
    CHECK(whole.document.text() == "Title\nbody");
    CHECK(whole.document[0].kind == BlockKind::heading);
    REQUIRE(whole.ids.size() == 1);
    REQUIRE(whole.ids[0].size() == 2);

    const std::set<review_detail::ItemId> theirs(whole.ids[0].begin(), whole.ids[0].end());
    const review_detail::Built settled_line = review_detail::build(line, headless, theirs);
    CHECK(settled_line.changes.empty());
    CHECK(settled_line.document.text() == "body");
}
