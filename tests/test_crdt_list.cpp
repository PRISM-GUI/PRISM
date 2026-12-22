// crdt::List: a core::List whose items travel between replicas (doc/design/sync.md, step 4). Each
// test stands up two Docs and asks what a peer sees: a Link for the operations that only need to
// arrive, unwired peers and an exchange of updates for the ones that must merge.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/crdt/bind.hpp>
#include <prism/crdt/doc.hpp>
#include <prism/crdt/list.hpp>
#include <prism/crdt/sync.hpp>

#include <ycpp/doc.hpp>
#include <ycpp/map.hpp>

// The sort key of a shared list item lives in src/, with the rest of the ycpp-facing code: a test
// of its own contract includes it by path, as nothing public depends on it.
#include "../src/crdt/fractional_index.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <initializer_list>
#include <random>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace prism;
using namespace prism::crdt;

namespace {

// Two Docs synced both ways. Keep it alive: dropping the Connections unsyncs them again.
struct Wired {
    core::Connection to_b;
    core::Connection to_a;
    void unwire() {
        to_b.disconnect();
        to_a.disconnect();
    }
};

Wired wire(Doc& a, Doc& b) {
    return {
        a.on_update().connect([&b](std::span<const std::byte> update) { b.apply_update(update); }),
        b.on_update().connect([&a](std::span<const std::byte> update) { a.apply_update(update); }),
    };
}

// Both sides' edits, as two peers that met again would exchange them.
void exchange_updates(Doc& a, Doc& b) {
    const std::vector<std::byte> from_a = a.encode_since(b.state_vector());
    const std::vector<std::byte> from_b = b.encode_since(a.state_vector());
    b.apply_update(from_a);
    a.apply_update(from_b);
}

// Two peers of the same shared list of numbers.
struct NumberLists {
    Doc a;
    Doc b;
    List<int> left;
    List<int> right;
    Wired wired;

    explicit NumberLists(std::string_view key = "numbers") {
        a.bind_list(key, left);
        b.bind_list(key, right);
        wired = wire(a, b);
    }

    void exchange() { exchange_updates(a, b); }
};

// The values of `wanted`, in the order the list holds them: what a merge must keep of one peer's
// own edits whatever the other inserted in between.
std::vector<int> in_order(const List<int>& list, std::vector<int> wanted) {
    std::vector<int> kept;
    for (const int value : list)
        if (std::ranges::contains(wanted, value)) kept.push_back(value);
    return kept;
}

} // namespace

TEST_CASE("between returns a key strictly between its bounds") {
    const std::string first = between("", "");
    REQUIRE(!first.empty());

    const std::string second = between(first, "");
    REQUIRE(first < second);

    const std::string middle = between(first, second);
    CHECK(middle > first);
    CHECK(middle < second);
    CHECK(between("", first) < first);
    CHECK(between(second, "") > second);
}

TEST_CASE("a random build stays sorted and every adjacent pair has room") {
    std::mt19937 random(1234);
    std::vector<std::string> keys;
    for (int round = 0; round < 200; ++round) {
        const std::size_t at = std::uniform_int_distribution<std::size_t>(0, keys.size())(random);
        const std::string before = at == 0 ? std::string{} : keys[at - 1];
        const std::string after = at == keys.size() ? std::string{} : keys[at];
        const std::string key = between(before, after);

        CHECK(key > before);
        if (!after.empty()) CHECK(key < after);

        keys.insert(keys.begin() + static_cast<std::ptrdiff_t>(at), key);
        CHECK(std::ranges::is_sorted(keys));
    }
    const std::set<std::string> unique(keys.begin(), keys.end());
    CHECK(unique.size() == keys.size());
}

TEST_CASE("1000 inserts inside one gap stay ordered and short") {
    const std::string low = between("", "");
    const std::string high = between(low, "");
    REQUIRE(low < high);

    // Each insert splits the sub-gap it lands in, so the gap is subdivided like a random binary
    // search tree: 1000 keys, each strictly between its two neighbours.
    std::mt19937 random(4321);
    std::vector<std::string> keys;
    for (int insert = 0; insert < 1000; ++insert) {
        const std::size_t at = std::uniform_int_distribution<std::size_t>(0, keys.size())(random);
        const std::string& before = at == 0 ? low : keys[at - 1];
        const std::string& after = at == keys.size() ? high : keys[at];
        const std::string key = between(before, after);
        REQUIRE(key > before);
        REQUIRE(key < after);
        keys.insert(keys.begin() + static_cast<std::ptrdiff_t>(at), key);
    }
    // A subdivision costs a few characters, never one per row: a gap this full needs no rebalancing.
    std::size_t longest = 0;
    for (const std::string& key : keys) longest = std::max(longest, key.size());
    CHECK(longest <= 160);
}

TEST_CASE("1000 appends stay ordered and short") {
    std::string last = between("", "");
    REQUIRE(!last.empty());
    for (int append = 0; append < 1000; ++append) {
        const std::string next = between(last, "");
        REQUIRE(next > last);
        last = next;
    }
    // An append costs a digit or two, never one character per row.
    CHECK(last.size() <= 32);
}

TEST_CASE("every scalar operation reaches the peer over a Link") {
    Doc a;
    Doc b;
    List<int> left;
    List<int> right;
    a.bind_list("numbers", left);
    b.bind_list("numbers", right);
    Link link(a, b);

    const auto expect = [&right](std::initializer_list<int> wanted) {
        CHECK(std::ranges::equal(right, wanted));
    };

    left.push_back(2);
    expect({2});
    left.insert(0, 1);
    expect({1, 2});
    left.push_back(3);
    expect({1, 2, 3});
    left.set(1, 20);
    expect({1, 20, 3});
    left.move(0, 2);
    expect({20, 3, 1});
    left.erase(1);
    expect({20, 1});
    left.replace_all(std::vector<int>{7, 8, 9});
    expect({7, 8, 9});
    left.clear();
    expect({});
}

TEST_CASE("binding takes the shared list over what the list held") {
    Doc a;
    Doc b;
    List<int> left;
    a.bind_list("numbers", left);
    left.push_back(1);
    left.push_back(2);

    b.apply_update(a.encode_since(b.state_vector()));

    List<int> right;
    right.push_back(9);
    b.bind_list("numbers", right);

    CHECK(right.size() == 2);
    CHECK(right[0] == 1);
    CHECK(right[1] == 2);
}

TEST_CASE("binding takes an empty shared list over what the list held") {
    Doc doc;
    List<int> list;
    list.push_back(5);
    doc.bind_list("numbers", list);
    CHECK(list.empty());
}

TEST_CASE("the shared shape is a root map of item maps, as another language sees it") {
    Doc doc;
    List<int> numbers;
    doc.bind_list("numbers", numbers);
    numbers.push_back(4);

    const std::vector<std::byte> update = doc.encode_since({});
    ycpp::Doc peer(99);
    REQUIRE(peer
                .apply_update(std::span(reinterpret_cast<const ycpp::byte*>(update.data()),
                                        update.size()))
                .has_value());

    ycpp::MapRef shared = peer.map("list:numbers");
    CHECK(shared.size() == 1);
    const std::string json = shared.to_json();
    CHECK(json.contains("\"o\""));
    CHECK(json.contains("\"v\""));
}

TEST_CASE("two inserts at the same gap keep both, in the same order") {
    NumberLists lists;
    lists.left.push_back(1);
    lists.left.push_back(3);
    lists.wired.unwire();

    lists.left.insert(1, 2);
    lists.right.insert(1, 4);

    lists.exchange();

    REQUIRE(lists.right.size() == 4);
    REQUIRE(lists.left.size() == 4);
    CHECK(std::ranges::equal(lists.left, lists.right));
    CHECK(std::ranges::count(lists.left, 2) == 1);
    CHECK(std::ranges::count(lists.left, 4) == 1);
}

TEST_CASE("two peers moving one row leave it once, in the same place") {
    NumberLists lists;
    for (const int value : {1, 2, 3}) lists.left.push_back(value);
    lists.wired.unwire();

    lists.left.move(0, 2);
    lists.right.move(0, 1);

    lists.exchange();

    REQUIRE(lists.left.size() == 3);
    REQUIRE(lists.right.size() == 3);
    CHECK(std::ranges::equal(lists.left, lists.right));
    CHECK(std::ranges::count(lists.left, 1) == 1);
}

TEST_CASE("three appends and three prepends all survive, in one order") {
    NumberLists lists;
    lists.wired.unwire();

    for (const int value : {1, 2, 3}) lists.left.push_back(value);
    for (const int value : {4, 5, 6}) lists.right.insert(0, value);

    lists.exchange();

    REQUIRE(lists.left.size() == 6);
    REQUIRE(lists.right.size() == 6);
    CHECK(std::ranges::equal(lists.left, lists.right));
    CHECK(in_order(lists.left, {1, 2, 3}) == std::vector<int>{1, 2, 3});
    CHECK(in_order(lists.left, {4, 5, 6}) == std::vector<int>{6, 5, 4});
}

TEST_CASE("a row erased on one peer while the other sets it is gone on both") {
    NumberLists lists;
    for (const int value : {1, 2, 3}) lists.left.push_back(value);
    lists.wired.unwire();

    lists.left.erase(1);
    lists.right.set(1, 20);

    lists.exchange();

    REQUIRE(lists.left.size() == 2);
    REQUIRE(lists.right.size() == 2);
    CHECK(std::ranges::equal(lists.left, lists.right));
    CHECK(lists.right[0] == 1);
    CHECK(lists.right[1] == 3);
}

TEST_CASE("a peer transaction that inserts, erases and moves lands as the shared order") {
    NumberLists lists;
    for (const int value : {1, 2, 3, 4}) lists.left.push_back(value);
    lists.wired.unwire();

    lists.left.insert(0, 0);
    lists.left.erase(2);
    lists.left.move(3, 1);

    lists.b.apply_update(lists.a.encode_since(lists.b.state_vector()));

    REQUIRE(lists.right.size() == 4);
    CHECK(std::ranges::equal(lists.left, lists.right));
}

TEST_CASE("hostile entries from a raw ycpp peer are skipped") {
    Doc doc;
    List<int> numbers;
    doc.bind_list("numbers", numbers);

    ycpp::Doc peer(77);
    ycpp::MapRef shared = peer.map("list:numbers");
    REQUIRE(shared.set("not-a-map", ycpp::Any(3.0)).has_value());
    REQUIRE(shared.map("missing-order").set("v", ycpp::Any(1.0)).has_value());
    REQUIRE(shared.map("numeric-order").set("o", ycpp::Any(2.0)).has_value());
    REQUIRE(shared.map("numeric-order").set("v", ycpp::Any(3.0)).has_value());
    REQUIRE(shared.map("wrong-value").set("o", ycpp::Any("a")).has_value());
    REQUIRE(shared.map("wrong-value").set("v", ycpp::Any("loud")).has_value());
    REQUIRE(shared.map("first").set("o", ycpp::Any("a")).has_value());
    REQUIRE(shared.map("first").set("v", ycpp::Any(2.0)).has_value());
    REQUIRE(shared.map("second").set("o", ycpp::Any("b")).has_value());
    REQUIRE(shared.map("second").set("v", ycpp::Any(3.0)).has_value());

    const std::vector<ycpp::byte> update = peer.encode_state_as_update(ycpp::StateVector{});

    CHECK_NOTHROW(doc.apply_update(std::span(reinterpret_cast<const std::byte*>(update.data()),
                                              update.size())));

    REQUIRE(numbers.size() == 2);
    CHECK(numbers[0] == 2);
    CHECK(numbers[1] == 3);
}

namespace {

void apply_raw(Doc& doc, const ycpp::Doc& peer) {
    const std::vector<ycpp::byte> update = peer.encode_state_as_update(ycpp::StateVector{});
    doc.apply_update(std::span(reinterpret_cast<const std::byte*>(update.data()), update.size()));
}

} // namespace

// A sort key a peer wrote by hand can be any length; placing a row next to one walks it a digit at a
// time, so an absurd one is skipped, and inserting beside the rows kept still works.
TEST_CASE("a row whose sort key is absurdly long is skipped") {
    Doc doc;
    List<int> numbers;
    doc.bind_list("numbers", numbers);

    ycpp::Doc peer(78);
    ycpp::MapRef shared = peer.map("list:numbers");
    const std::string huge(1'000'000, 'z');
    REQUIRE(shared.map("huge").set("o", ycpp::Any(std::string_view(huge))).has_value());
    REQUIRE(shared.map("huge").set("v", ycpp::Any(1.0)).has_value());
    REQUIRE(shared.map("kept").set("o", ycpp::Any("V")).has_value());
    REQUIRE(shared.map("kept").set("v", ycpp::Any(2.0)).has_value());
    apply_raw(doc, peer);

    REQUIRE(numbers.size() == 1);
    CHECK(numbers[0] == 2);
    numbers.push_back(3);
    numbers.insert(0, 1);
    CHECK(std::ranges::equal(numbers, std::initializer_list<int>{1, 2, 3}));
}

// A peer can write a row under an id this replica would pick next: the next local insert must take
// another id, not overwrite that row (and hold one id twice in its own mirror).
TEST_CASE("a row a peer wrote under this replica's next id is kept by the next insert") {
    Doc doc;
    List<int> numbers;
    doc.bind_list("numbers", numbers);

    ycpp::Doc peer(79);
    ycpp::MapRef shared = peer.map("list:numbers");
    const std::string forged = std::to_string(doc.client_id()) + ":0";
    REQUIRE(shared.map(forged).set("o", ycpp::Any("a")).has_value());
    REQUIRE(shared.map(forged).set("v", ycpp::Any(1.0)).has_value());
    apply_raw(doc, peer);
    REQUIRE(numbers.size() == 1);

    numbers.push_back(2);

    Doc fresh;
    List<int> copy;
    fresh.bind_list("numbers", copy);
    fresh.apply_update(doc.encode_since(fresh.state_vector()));
    CHECK(std::ranges::equal(numbers, std::initializer_list<int>{1, 2}));
    CHECK(std::ranges::equal(copy, std::initializer_list<int>{1, 2}));
}

// The list goes first: the binding must stop touching it, as a field's or a text's does.
TEST_CASE("a list destroyed before its Doc: a later remote update is safe") {
    Doc a;
    List<int> kept;
    a.bind_list("numbers", kept);
    Doc b;
    {
        List<int> gone;
        b.bind_list("numbers", gone);
    }
    kept.push_back(1);
    kept.push_back(2);
    CHECK_NOTHROW(b.apply_update(a.encode_since(b.state_vector())));
}

namespace {

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

double append_seconds(int rows) {
    Doc doc;
    List<int> list;
    doc.bind_list("numbers", list);
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < rows; ++i) list.push_back(i);
    return seconds_since(start);
}

double join_seconds(int rows) {
    Doc source_doc;
    List<int> source;
    source_doc.bind_list("numbers", source);
    for (int i = 0; i < rows; ++i) source.push_back(i);
    Doc doc;
    List<int> joined;
    doc.bind_list("numbers", joined);
    const auto start = std::chrono::steady_clock::now();
    doc.apply_update(source_doc.encode_since(doc.state_vector()));
    const double seconds = seconds_since(start);
    REQUIRE(joined.size() == static_cast<std::size_t>(rows));
    return seconds;
}

// The shortest of a few runs: a busy machine only ever makes one longer.
template <typename Timed>
double fastest_of_three(Timed timed) {
    return std::min({timed(), timed(), timed()});
}

} // namespace

// Four times the rows: linear work takes about 4x as long, a pass over the list per row about 16x.
// A ratio, so the check means the same in a debug build and a release one; the floor keeps timer
// noise on tiny runs out of it.
TEST_CASE("appending to a long shared list is linear") {
    const double small = fastest_of_three([] { return append_seconds(2'500); });
    const double large = fastest_of_three([] { return append_seconds(10'000); });
    CHECK(large < 8 * small + 0.05);
}

// A move reports its shifted slots as updates before the move itself (core::List::move): those
// updates must not travel as edits of the rows they now show.
TEST_CASE("a local move travels as one move, not as edits of the shifted rows") {
    Doc a;
    Doc b;
    List<std::string> left;
    List<std::string> right;
    a.bind_list("names", left);
    b.bind_list("names", right);
    Link link(a, b);
    for (const char* name : {"a", "b", "c", "d"}) left.push_back(name);

    left.move(0, 3);
    CHECK(std::ranges::equal(right, std::initializer_list<std::string>{"b", "c", "d", "a"}));
    left.set(1, "C");
    CHECK(std::ranges::equal(right, std::initializer_list<std::string>{"b", "C", "d", "a"}));
}

// A peer joining a long list replays it in linear time.
TEST_CASE("joining a long shared list is linear") {
    const double small = fastest_of_three([] { return join_seconds(2'500); });
    const double large = fastest_of_three([] { return join_seconds(10'000); });
    CHECK(large < 8 * small + 0.05);
}

namespace {

// A row that names its shared fields itself: what a build without reflection uses, and what wins
// with reflection too. `note` is a core::Field share() names, so it travels only through share().
struct Cue {
    crdt::Field<std::string> label{};
    core::Field<int> note{0};

    Cue() = default;
    Cue(const Cue& other) : label(other.label.get()), note(other.note.get()) {}
    Cue& operator=(const Cue& other) {
        label.set(other.label.get());
        note.set(other.note.get());
        return *this;
    }
    void share(auto&& field) {
        field("label", label);
        field("note", note);
    }
};

} // namespace

TEST_CASE("a row struct that names its fields with share() travels per field") {
    Doc a;
    Doc b;
    List<Cue> left;
    List<Cue> right;
    a.bind_list("cues", left);
    b.bind_list("cues", right);
    Link link(a, b);

    Cue cue;
    cue.label = std::string("intro");
    cue.note = 60;
    left.push_back(cue);
    REQUIRE(right.size() == 1);
    CHECK(right[0].label.get() == "intro");
    CHECK(right[0].note.get() == 60);

    Cue changed = right[0];
    changed.note = 62;
    right.set(0, changed);
    CHECK(left[0].note.get() == 62);
    CHECK(left[0].label.get() == "intro");
}

#if __cpp_impl_reflection

namespace {

struct Row {
    Field<std::string> name;
    Field<double> gain;
};

} // namespace

TEST_CASE("a struct row's field edit reaches the same row on the peer") {
    Doc a;
    Doc b;
    List<Row> left;
    List<Row> right;
    a.bind_list("rows", left);
    b.bind_list("rows", right);
    Wired wired = wire(a, b);

    left.push_back(Row{.name = std::string("ada"), .gain = 1.0});
    REQUIRE(right.size() == 1);
    CHECK(right[0].name.get() == "ada");
    CHECK(right[0].gain.get() == 1.0);

    // A row is edited whole: core::List hands out a const item, and a Field is move-only, so a
    // changed row is a new Row set in place (only its changed fields travel).
    left.set(0, Row{.name = std::string("ada"), .gain = 2.5});
    CHECK(right[0].name.get() == "ada");
    CHECK(right[0].gain.get() == 2.5);
}

TEST_CASE("a struct row moved on one peer keeps the field edited on the other") {
    Doc a;
    Doc b;
    List<Row> left;
    List<Row> right;
    a.bind_list("rows", left);
    b.bind_list("rows", right);
    Wired wired = wire(a, b);

    left.push_back(Row{.name = std::string("ada"), .gain = 1.0});
    left.push_back(Row{.name = std::string("bob"), .gain = 2.0});
    REQUIRE(right.size() == 2);
    wired.unwire();

    left.move(1, 0);
    right.set(1, Row{.name = std::string("bob"), .gain = 3.0});

    exchange_updates(a, b);

    REQUIRE(left.size() == 2);
    REQUIRE(right.size() == 2);
    CHECK(left[0].name.get() == "bob");
    CHECK(left[0].gain.get() == 3.0);
    for (std::size_t i = 0; i < left.size(); ++i) {
        CHECK(left[i].name.get() == right[i].name.get());
        CHECK(left[i].gain.get() == right[i].gain.get());
    }
}

TEST_CASE("a struct row erased on one peer while the other edits it is gone on both") {
    Doc a;
    Doc b;
    List<Row> left;
    List<Row> right;
    a.bind_list("rows", left);
    b.bind_list("rows", right);
    Wired wired = wire(a, b);

    left.push_back(Row{.name = std::string("ada"), .gain = 1.0});
    left.push_back(Row{.name = std::string("bob"), .gain = 2.0});
    REQUIRE(right.size() == 2);
    wired.unwire();

    left.erase(0);
    right.set(0, Row{.name = std::string("ada"), .gain = 9.0});

    exchange_updates(a, b);

    REQUIRE(left.size() == 1);
    REQUIRE(right.size() == 1);
    CHECK(left[0].name.get() == "bob");
    CHECK(right[0].name.get() == "bob");
}

TEST_CASE("bind finds a crdt::List member, dotted under a nested struct") {
    struct Model {
        List<int> tags;
        struct Nested {
            List<int> steps;
        } in;
    };

    Doc a;
    Doc b;
    Model left;
    Model right;
    bind(a, left);
    bind(b, right);
    Wired wired = wire(a, b);

    left.tags.push_back(7);
    left.in.steps.push_back(3);

    REQUIRE(right.tags.size() == 1);
    CHECK(right.tags[0] == 7);
    REQUIRE(right.in.steps.size() == 1);
    CHECK(right.in.steps[0] == 3);
}

#endif // __cpp_impl_reflection
