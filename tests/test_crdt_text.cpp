// crdt::Doc::bind_text: one text::Document follows one shared Yjs text, both ways. Two peers, each
// with a bound Document, are the whole rig (doc/design/sync.md step 5).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/crdt/doc.hpp>
#include <prism/text/document.hpp>

#include <ycpp/doc.hpp>
#include <ycpp/map.hpp>
#include <ycpp/text.hpp>

#include <cstddef>
#include <span>
#include <string>
#include <vector>

using namespace prism;
using namespace prism::crdt;
using namespace prism::text;

namespace {

// Two Docs, each with a Document bound to the same shared text, synced both ways. Keep it alive:
// dropping the Connections unsyncs the peers again.
struct Peers {
    Document text_a;
    Document text_b;
    Doc a;
    Doc b;
    core::Connection to_b;
    core::Connection to_a;

    Peers() {
        a.bind_text("text", text_a);
        b.bind_text("text", text_b);
        to_b = a.on_update().connect([this](std::span<const std::byte> update) { b.apply_update(update); });
        to_a = b.on_update().connect([this](std::span<const std::byte> update) { a.apply_update(update); });
    }

    void unwire() {
        to_b.disconnect();
        to_a.disconnect();
    }
};

} // namespace

TEST_CASE("binding takes the text a peer already typed") {
    Doc a;
    Document typed;
    a.bind_text("text", typed);
    typed.insert({0, 0}, "hello\nworld");

    Doc b;
    Document joining;
    b.apply_update(a.encode_since(b.state_vector()));
    b.bind_text("text", joining);

    CHECK(typed.text() == "hello\nworld");
    CHECK(joining.text() == "hello\nworld");
    CHECK(a.text("text") == "hello\nworld");
}

TEST_CASE("binding takes an empty shared text over what the document held") {
    Doc doc;
    Document text{"stale"};   // nothing shared yet: the document takes that, which is empty
    doc.bind_text("text", text);
    CHECK(text.text().empty());
    CHECK(doc.text("text").empty());
}

TEST_CASE("typing at the end and in the middle reaches the other peer") {
    Peers p;
    p.text_a.insert({0, 0}, "alpha");
    CHECK(p.text_b.text() == "alpha");

    p.text_b.insert({0, 5}, " beta");   // in the middle, typed on the other side
    CHECK(p.text_a.text() == "alpha beta");

    p.text_a.insert({0, 10}, "!");      // at the end, on the first side again
    CHECK(p.text_b.text() == "alpha beta!");
    CHECK(p.text_a.text() == p.text_b.text());
    CHECK(p.a.text("text") == p.b.text("text"));
    CHECK(p.a.text("text") == "alpha beta!");
}

TEST_CASE("a newline that splits a line and a delete that joins two") {
    Peers p;
    p.text_a.insert({0, 0}, "alpha beta");

    p.text_b.insert({0, 5}, "\n");      // a split, from the other side
    CHECK(p.text_a.text() == "alpha\n beta");
    CHECK(p.text_a.size() == 2);
    CHECK(p.text_b.text() == p.text_a.text());

    p.text_a.erase({{0, 5}, {1, 0}});   // the join
    CHECK(p.text_b.text() == "alpha beta");
    CHECK(p.text_b.size() == 1);
}

TEST_CASE("a delete across three lines joins them") {
    Peers p;
    p.text_a.insert({0, 0}, "abc\ndef\nghi");

    p.text_b.erase({{0, 1}, {2, 2}});   // "bc\ndef\ngh" goes

    CHECK(p.text_a.text() == "ai");
    CHECK(p.text_a.size() == 1);
    CHECK(p.text_b.text() == "ai");
}

TEST_CASE("é, an emoji and CJK before and after the edit point, both ways") {
    Peers p;
    p.text_a.insert({0, 0}, "é😀日");   // 9 bytes, 4 UTF-16 code units (the emoji takes two)
    CHECK(p.text_b.text() == "é😀日");

    p.text_b.insert({0, 9}, "x");       // after the whole text
    CHECK(p.text_a.text() == "é😀日x");

    p.text_a.insert({0, 2}, "ü");       // between é and the emoji, ahead of the change
    CHECK(p.text_b.text() == "éü😀日x");

    p.text_b.erase({{0, 4}, {0, 8}});   // the emoji alone
    CHECK(p.text_a.text() == "éü日x");

    p.text_a.insert({0, 0}, "中文");     // CJK, at the very start
    CHECK(p.text_b.text() == "中文éü日x");
    CHECK(p.text_a.text() == p.text_b.text());
    CHECK(p.a.text("text") == "中文éü日x");
}

TEST_CASE("concurrent edits on both sides converge") {
    Peers p;
    p.text_a.insert({0, 0}, "héllo\nwörld");
    REQUIRE(p.text_b.text() == "héllo\nwörld");

    p.unwire();
    p.text_a.insert({0, 6}, " A");   // at the end of line 0 (é takes two bytes)
    p.text_b.insert({1, 6}, " B");   // at the end of line 1 (ö takes two bytes)
    const std::vector<std::byte> from_a = p.a.encode_since(p.b.state_vector());
    const std::vector<std::byte> from_b = p.b.encode_since(p.a.state_vector());
    p.a.apply_update(from_b);
    p.b.apply_update(from_a);

    CHECK(p.text_a.text() == p.text_b.text());
    CHECK(p.a.text("text") == p.b.text("text"));
    CHECK(p.a.text("text") == "héllo A\nwörld B");
}

TEST_CASE("a remote edit sends nothing back") {
    Peers p;
    int echoed = 0;
    core::Connection count = p.b.on_update().connect([&echoed](std::span<const std::byte>) { ++echoed; });

    p.text_a.insert({0, 0}, "hello\nworld");

    CHECK(p.text_b.text() == "hello\nworld");
    CHECK(echoed == 0);
}

TEST_CASE("a remote edit leaves the receiver's undo history alone") {
    Peers p;
    p.text_b.insert({0, 0}, "mine");
    p.text_b.break_undo_group();
    p.text_b.insert({0, 4}, "!");
    p.text_b.break_undo_group();
    REQUIRE(p.text_b.can_undo());
    CHECK(p.text_a.text() == "mine!");

    p.text_a.insert({0, 0}, "theirs\n");

    CHECK(p.text_b.text() == "theirs\nmine!");
    CHECK(p.text_b.can_undo());   // the shared text's own history: what arrived was not this peer's

    CHECK(p.text_b.undo());       // the "!" goes, and the peer's line stays
    CHECK(p.text_b.text() == "theirs\nmine");
    CHECK(p.text_a.text() == "theirs\nmine");
}

TEST_CASE("a document destroyed before its Doc: a later remote update is safe") {
    Doc a;
    Document text_a;
    a.bind_text("text", text_a);
    Doc b;
    {
        Document gone;
        b.bind_text("text", gone);
    }   // the Document goes first: the binding must stop touching it

    text_a.insert({0, 0}, "hello");
    CHECK_NOTHROW(b.apply_update(a.encode_since(b.state_vector())));
}

TEST_CASE("replacing a letter that shares its first byte with the new one") {
    Peers p;
    p.text_a.insert({0, 0}, "café");          // é is C3 A9
    p.text_a.replace({{0, 3}, {0, 5}}, "è");  // è is C3 A8: the common prefix ends inside é
    CHECK(p.text_b.text() == "cafè");
    CHECK(p.b.text("text") == "cafè");
}

TEST_CASE("several edits made offline arrive as one update with several parts") {
    Peers p;
    p.text_a.insert({0, 0}, "one\ntwo\nthree");
    p.unwire();
    p.text_a.insert({0, 0}, ">");          // start of line 0
    p.text_a.erase({{1, 0}, {1, 3}});      // all of "two"
    p.text_a.insert({2, 5}, "!");          // end of line 2
    p.b.apply_update(p.a.encode_since(p.b.state_vector()));
    CHECK(p.text_b.text() == ">one\n\nthree!");
    CHECK(p.text_b.text() == p.text_a.text());
}

// A Yjs peer may put an embed into the text. It must take one position here too, or every later
// index from that peer lands one place off.
TEST_CASE("an embed from a Yjs peer keeps the positions after it aligned") {
    Doc a;
    Document text_a;
    a.bind_text("text", text_a);
    text_a.insert({0, 0}, "ab");

    ycpp::Doc peer(77);
    REQUIRE(peer.apply_update(std::span(reinterpret_cast<const ycpp::byte*>(a.encode_since({}).data()),
                                        a.encode_since({}).size())).has_value());
    ycpp::TextRef shared = peer.text("text");
    static_cast<void>(shared.insert_map(1));   // a shared map embedded in the text
    REQUIRE(shared.insert(3, "c").has_value());   // after the embed and "b"
    const std::vector<ycpp::byte> update = peer.encode_state_as_update(ycpp::StateVector{});
    a.apply_update(std::span(reinterpret_cast<const std::byte*>(update.data()), update.size()));

    CHECK(text_a.text() == "a\xEF\xBF\xBC" "bc");
    text_a.erase({{0, 1}, {0, 4}});   // the embed, erased locally
    CHECK(a.text("text") == "abc");
}

// A Yjs text holds valid UTF-8 only. Bytes that are not (a binary paste) travel as U+FFFD, and the
// Document takes the same replacement, so both sides still hold one text.
TEST_CASE("invalid UTF-8 typed locally travels as U+FFFD on both sides") {
    Peers p;
    p.text_a.insert({0, 0}, "ab");
    p.text_a.insert({0, 1}, "\xFF");
    CHECK(p.text_b.text() == "a\xEF\xBF\xBD" "b");
    CHECK(p.text_a.text() == p.text_b.text());
    p.text_a.insert({0, 5}, "c");   // positions after it still line up
    CHECK(p.text_b.text() == "a\xEF\xBF\xBD" "bc");
}
