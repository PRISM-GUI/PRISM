// Undo per peer: Ctrl+Z takes back this replica's own edit, and a peer's edits neither go away nor
// clear the history. A bound text keeps its steps in the shared text, reached through its Document;
// the fields and lists of a Doc through the Doc itself (doc/design/sync.md step 6).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/core/field.hpp>
#include <prism/crdt/doc.hpp>
#include <prism/crdt/list.hpp>
#include <prism/text/document.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

using namespace prism;
using namespace prism::crdt;
using namespace prism::text;

namespace {

// The capture timeout read from a number a test moves: the wall clock between two edits then never
// decides whether they are one step, and a test that wants them apart says so. It starts away from
// zero, since a manager treats a clock that reads zero as "nothing captured yet".
struct Clock {
    std::uint64_t now = 1000;
    static std::uint64_t read(void* self) { return static_cast<Clock*>(self)->now; }
};

// Two replicas of one shared document: a text, a field and a list, synced both ways over the
// in-memory transport. Keep it alive: dropping the Connections unsyncs the peers again.
struct Peers {
    Clock clock_a;
    Clock clock_b;
    Document text_a;
    Document text_b;
    Doc a;
    Doc b;
    core::Field<double> gain_a{1.0};
    core::Field<double> gain_b{1.0};
    List<int> rows_a;
    List<int> rows_b;
    core::Connection to_b;
    core::Connection to_a;

    Peers() {
        a.set_undo_clock(&Clock::read, &clock_a);
        b.set_undo_clock(&Clock::read, &clock_b);
        a.bind_text("text", text_a);
        b.bind_text("text", text_b);
        a.bind("gain", gain_a);
        b.bind("gain", gain_b);
        a.bind_list("rows", rows_a);
        b.bind_list("rows", rows_b);
        to_b = a.on_update().connect([this](std::span<const std::byte> update) { b.apply_update(update); });
        to_a = b.on_update().connect([this](std::span<const std::byte> update) { a.apply_update(update); });
    }

    void unwire() {
        to_b.disconnect();
        to_a.disconnect();
    }
};

} // namespace

TEST_CASE("text: undo takes back this peer's edit and leaves the peer's alone") {
    Peers p;
    p.text_a.insert(p.text_a.end(), "a");
    p.text_b.insert(p.text_b.end(), "b");
    REQUIRE(p.text_a.text() == "ab");
    REQUIRE(p.text_b.text() == "ab");

    CHECK(p.text_a.undo());
    CHECK(p.text_a.text() == "b");
    CHECK(p.text_b.text() == "b");
    CHECK_FALSE(p.text_a.can_undo());
    CHECK(p.text_b.can_undo());   // its own "b" is still there to take back

    CHECK(p.text_a.redo());
    CHECK(p.text_a.text() == "ab");
    CHECK(p.text_b.text() == "ab");
}

TEST_CASE("text: a peer's edit between this peer's edit and its undo keeps the history") {
    Peers p;
    p.text_a.insert(p.text_a.end(), "a");
    p.clock_a.now += 5000;   // well past the capture timeout: not what keeps the history
    p.text_b.insert({0, 0}, "b");
    REQUIRE(p.text_a.text() == "ba");

    CHECK(p.text_a.can_undo());
    CHECK(p.text_a.undo());
    CHECK(p.text_a.text() == "b");
    CHECK(p.text_b.text() == "b");
}

TEST_CASE("text: applying a peer's undo adds no step of its own") {
    Peers p;
    p.text_a.insert(p.text_a.end(), "a");
    REQUIRE(p.text_b.text() == "a");
    CHECK_FALSE(p.text_b.can_undo());

    CHECK(p.text_a.undo());
    CHECK(p.text_b.text() == "");
    CHECK_FALSE(p.text_b.can_undo());
}

TEST_CASE("text: typing within the capture timeout is one step") {
    Peers p;
    p.text_a.insert(p.text_a.end(), "a");
    p.clock_a.now += 100;
    p.text_a.insert(p.text_a.end(), "b");
    REQUIRE(p.text_a.text() == "ab");

    CHECK(p.text_a.undo());
    CHECK(p.text_a.text() == "");
    CHECK(p.text_b.text() == "");

    CHECK(p.text_a.redo());
    CHECK(p.text_a.text() == "ab");
    CHECK(p.text_b.text() == "ab");
}

TEST_CASE("text: a break starts a new step") {
    Peers p;
    p.text_a.insert(p.text_a.end(), "a");
    p.text_a.break_undo_group();
    p.clock_a.now += 10;
    p.text_a.insert(p.text_a.end(), "b");
    REQUIRE(p.text_a.text() == "ab");

    CHECK(p.text_a.undo());
    CHECK(p.text_a.text() == "a");
    CHECK(p.text_b.text() == "a");
}

TEST_CASE("fields: undo puts back the value the peer saw before") {
    Peers p;
    p.gain_a.set(2.0);
    REQUIRE(p.gain_b.get() == 2.0);

    CHECK(p.a.undo());
    CHECK(p.gain_a.get() == 1.0);
    CHECK(p.gain_b.get() == 1.0);
    CHECK_FALSE(p.b.can_undo());   // what arrived is not this peer's edit

    CHECK(p.a.redo());
    CHECK(p.gain_a.get() == 2.0);
    CHECK(p.gain_b.get() == 2.0);
}

TEST_CASE("fields: edits within the capture timeout are one step, and stop_capturing splits them") {
    Peers p;
    p.gain_a.set(2.0);
    p.clock_a.now += 100;
    p.gain_a.set(3.0);
    REQUIRE(p.gain_b.get() == 3.0);

    CHECK(p.a.undo());
    CHECK(p.gain_a.get() == 1.0);
    CHECK(p.gain_b.get() == 1.0);
    CHECK(p.a.redo());
    REQUIRE(p.gain_b.get() == 3.0);

    p.a.stop_capturing();
    p.clock_a.now += 10;
    p.gain_a.set(4.0);
    REQUIRE(p.gain_b.get() == 4.0);
    CHECK(p.a.undo());
    CHECK(p.gain_a.get() == 3.0);
    CHECK(p.gain_b.get() == 3.0);
}

TEST_CASE("lists: undo takes an inserted row back on both peers") {
    Peers p;
    p.rows_a.push_back(42);
    REQUIRE(p.rows_b.size() == 1);

    CHECK(p.a.undo());
    CHECK(p.rows_a.empty());
    CHECK(p.rows_b.empty());
    CHECK_FALSE(p.b.can_undo());

    CHECK(p.a.redo());
    REQUIRE(p.rows_a.size() == 1);
    REQUIRE(p.rows_b.size() == 1);
    CHECK(p.rows_b[0] == 42);
}

TEST_CASE("lists: undo puts a moved row back where it was on both peers") {
    Peers p;
    p.rows_a.push_back(1);
    p.rows_a.push_back(2);
    p.rows_a.push_back(3);
    p.a.stop_capturing();   // filling the list is one step of its own
    p.rows_a.move(0, 2);
    REQUIRE(p.rows_b.size() == 3);
    REQUIRE(p.rows_b[0] == 2);

    CHECK(p.a.undo());
    REQUIRE(p.rows_a.size() == 3);
    REQUIRE(p.rows_b.size() == 3);
    CHECK(p.rows_b[0] == 1);
    CHECK(p.rows_b[1] == 2);
    CHECK(p.rows_b[2] == 3);
}

TEST_CASE("nothing to undo, nothing happens") {
    Peers p;
    CHECK_FALSE(p.a.can_undo());
    CHECK_FALSE(p.a.can_redo());
    CHECK_FALSE(p.a.undo());
    CHECK_FALSE(p.a.redo());
}
