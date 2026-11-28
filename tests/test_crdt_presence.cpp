// crdt::Presence: each peer's caret, name and selection through Yjs awareness, in the shape the
// Yjs editor bindings write (doc/design/sync.md, step 6; tasks 3 and 4 of the presence plan).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/crdt/doc.hpp>
#include <prism/crdt/presence.hpp>
#include <prism/crdt/sync.hpp>
#include <prism/core/connection.hpp>
#include <prism/text/document.hpp>
#include <prism/text/view.hpp>

#include <ycpp/any.hpp>
#include <ycpp/awareness.hpp>
#include <ycpp/doc.hpp>
#include <ycpp/json.hpp>
#include <ycpp/relative_position.hpp>
#include <ycpp/text.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace prism;
using namespace prism::crdt;
using namespace prism::text;

namespace {

constexpr std::string_view kKey = "markdown";
constexpr core::Color kBlue = core::Color::rgba(0x30, 0xbc, 0xed);
constexpr core::Color kOrange = core::Color::rgba(0xf5, 0x9e, 0x0b);

// The clock Presence::tick takes, as the Doc stamps its awareness states with.
std::uint64_t now_ms() {
    const auto since_epoch = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(since_epoch).count());
}

std::span<const ycpp::byte> ycpp_bytes(const std::vector<std::byte>& bytes) {
    return {reinterpret_cast<const ycpp::byte*>(bytes.data()), bytes.size()};
}

std::span<const std::byte> prism_bytes(std::span<const ycpp::byte> bytes) {
    return {reinterpret_cast<const std::byte*>(bytes.data()), bytes.size()};
}

std::optional<ycpp::Any> parse(std::string_view json) {
    std::expected<ycpp::Any, ycpp::Error> parsed = ycpp::parse_json(json);
    if (!parsed) return std::nullopt;
    return std::move(*parsed);
}

const ycpp::Any* field_of(const ycpp::Any& object, std::string_view name) {
    if (object.kind() != ycpp::AnyKind::map) return nullptr;
    for (const auto& entry : object.as_map().entries) {
        if (std::string_view(entry.first) == name) return &entry.second;
    }
    return nullptr;
}

// The shared text, as a Yjs document: it reads back the item ids a hand-written state names.
void mirror_text(ycpp::Doc& mirror, const Doc& source) {
    const std::vector<std::byte> state = source.encode_since({});
    REQUIRE(mirror.apply_update(ycpp_bytes(state)).has_value());
}

// Two peers, each its own Doc and bound Document, its own Presence, joined by the real sync.
struct Peer {
    Document text;
    Doc doc;
    std::unique_ptr<Presence> presence;

    Peer(std::string_view name, core::Color color) {
        doc.bind_text(kKey, text);
        presence = std::make_unique<Presence>(doc, kKey, text, User{std::string(name), color});
    }
};

struct Twins {
    Peer a{"A", kBlue};
    Peer b{"B", kOrange};
    Link link{a.doc, b.doc};
};

// A peer that is not a PRISM editor: its state arrives as the awareness payload the wire carries.
struct FakePeer {
    std::uint64_t client;
    ycpp::Doc mirror;
    ycpp::Awareness awareness;

    FakePeer(std::uint64_t id, const Doc& shared) : client(id), mirror(id), awareness(id, now_ms()) {
        mirror_text(mirror, shared);
    }

    ycpp::TextRef text() { return mirror.text(kKey); }

    void publish(Doc& target, std::string_view state) {
        const std::optional<ycpp::Any> parsed = parse(state);
        REQUIRE(parsed.has_value());
        awareness.set_local_state(*parsed, now_ms());
        const auto update = awareness.encode_update(std::span<const std::uint64_t>(&client, 1));
        REQUIRE(update.has_value());
        target.apply_awareness(prism_bytes(*update));
    }
};

void publish_state(Doc& target, std::uint64_t client, std::string_view state) {
    FakePeer peer(client, target);
    peer.publish(target, state);
}

// y-codemirror's relativePositionToJSON: a root text's name, the id of the character the position
// sticks to, and the association, as an object (never a string).
std::string relative_json(const ycpp::RelativePosition& position) {
    REQUIRE(position.tname.has_value());
    std::string json = "{\"tname\":\"" + std::string(*position.tname) + "\",";
    if (position.item.has_value()) {
        json += "\"item\":{\"client\":" + std::to_string(position.item->client) +
                ",\"clock\":" + std::to_string(position.item->clock) + "},";
    }
    json += "\"assoc\":" + std::to_string(position.assoc) + "}";
    return json;
}

std::string cursor_state(std::string_view name, std::string_view color,
                         const ycpp::RelativePosition& anchor,
                         const ycpp::RelativePosition& head) {
    return "{\"user\":{\"name\":\"" + std::string(name) + "\",\"color\":\"" + std::string(color) +
           "\",\"colorLight\":\"" + std::string(color) + "33\"},\"cursor\":{\"anchor\":" +
           relative_json(anchor) + ",\"head\":" + relative_json(head) + "}}";
}

} // namespace

TEST_CASE("a peer's caret reaches the other peer with its name and colour") {
    Twins t;
    t.a.text.insert({0, 0}, "hello world");
    REQUIRE(t.b.text.text() == "hello world");

    t.a.presence->mine = Range{{0, 5}, {0, 5}};

    REQUIRE(t.b.presence->others.get().size() == 1);
    const PeerMark& mark = t.b.presence->others.get().front();
    CHECK(mark.name == "A");
    CHECK(mark.color == kBlue);
    CHECK(mark.selection == Range{{0, 5}, {0, 5}});
    CHECK(t.a.presence->others.get().empty());   // a peer is not its own peer mark
}

TEST_CASE("typing before a peer's caret carries the mark with its character") {
    Twins t;
    t.a.text.insert({0, 0}, "hello world");
    t.a.presence->mine = Range{{0, 5}, {0, 5}};
    REQUIRE(t.b.presence->others.get().size() == 1);

    t.b.text.insert({0, 0}, "AB");
    REQUIRE(t.b.text.text() == "ABhello world");
    REQUIRE(t.b.presence->others.get().size() == 1);
    CHECK(t.b.presence->others.get().front().selection == Range{{0, 7}, {0, 7}});

    t.b.text.insert({0, 13}, "!");   // after it: the mark stays on its character
    CHECK(t.b.presence->others.get().front().selection == Range{{0, 7}, {0, 7}});
}

TEST_CASE("a caret at the very end follows text appended after it") {
    Twins t;
    t.a.text.insert({0, 0}, "hello");
    t.a.presence->mine = Range{{0, 5}, {0, 5}};
    REQUIRE(t.b.presence->others.get().size() == 1);

    t.b.text.insert({0, 5}, " world");
    REQUIRE(t.b.text.text() == "hello world");
    CHECK(t.b.presence->others.get().front().selection == Range{{0, 11}, {0, 11}});
}

TEST_CASE("a backwards selection keeps its direction across the wire") {
    Twins t;
    t.a.text.insert({0, 0}, "hello world");
    t.a.presence->mine = Range{{0, 8}, {0, 3}};   // anchor after the caret

    REQUIRE(t.b.presence->others.get().size() == 1);
    CHECK(t.b.presence->others.get().front().selection == Range{{0, 8}, {0, 3}});
}

TEST_CASE("a caret whose character a peer deletes lands where Yjs puts it") {
    Twins t;
    t.a.text.insert({0, 0}, "hello world");
    t.a.presence->mine = Range{{0, 5}, {0, 5}};   // sticks to the space at index 5
    REQUIRE(t.b.presence->others.get().size() == 1);

    t.b.text.erase({{0, 3}, {0, 8}});   // "lo wo" goes, the space with it
    REQUIRE(t.b.text.text() == "helrld");
    REQUIRE(t.b.presence->others.get().size() == 1);
    CHECK(t.b.presence->others.get().front().selection == Range{{0, 3}, {0, 3}});
}

TEST_CASE("a peer with an empty document publishes cursor null and shows no mark") {
    Twins t;
    t.a.text.insert({0, 0}, "hi");
    t.a.presence->mine = Range{{0, 1}, {0, 1}};
    REQUIRE(t.b.presence->others.get().size() == 1);

    t.a.text.erase({{0, 0}, {0, 2}});
    t.a.presence->mine = Range{};   // an empty document has one place, and no caret to show
    REQUIRE(t.a.text.text().empty());

    CHECK(t.b.presence->others.get().empty());
    const std::optional<std::string> state = t.a.doc.awareness_state(t.a.doc.client_id());
    REQUIRE(state.has_value());
    const std::optional<ycpp::Any> parsed = parse(*state);
    REQUIRE(parsed.has_value());
    const ycpp::Any* cursor = field_of(*parsed, "cursor");
    REQUIRE(cursor != nullptr);
    CHECK(cursor->kind() == ycpp::AnyKind::null);
}

TEST_CASE("the state this peer writes is the shape y-codemirror writes") {
    Twins t;
    t.a.text.insert({0, 0}, "hello world");
    t.a.presence->mine = Range{{0, 2}, {0, 5}};

    const std::optional<std::string> written = t.a.doc.awareness_state(t.a.doc.client_id());
    REQUIRE(written.has_value());
    const std::optional<ycpp::Any> state = parse(*written);
    REQUIRE(state.has_value());
    REQUIRE(state->kind() == ycpp::AnyKind::map);
    CHECK(state->as_map().entries.size() == 2);   // user and cursor, nothing else

    const ycpp::Any* user = field_of(*state, "user");
    REQUIRE(user != nullptr);
    REQUIRE(user->kind() == ycpp::AnyKind::map);
    CHECK(user->as_map().entries.size() == 3);
    const ycpp::Any* name = field_of(*user, "name");
    const ycpp::Any* color = field_of(*user, "color");
    const ycpp::Any* light = field_of(*user, "colorLight");
    REQUIRE(name != nullptr);
    REQUIRE(color != nullptr);
    REQUIRE(light != nullptr);
    REQUIRE(name->kind() == ycpp::AnyKind::string);
    REQUIRE(color->kind() == ycpp::AnyKind::string);
    REQUIRE(light->kind() == ycpp::AnyKind::string);
    CHECK(name->as_string() == "A");
    CHECK(color->as_string() == "#30bced");
    CHECK(light->as_string() == "#30bced33");

    const ycpp::Any* cursor = field_of(*state, "cursor");
    REQUIRE(cursor != nullptr);
    REQUIRE(cursor->kind() == ycpp::AnyKind::map);
    CHECK(cursor->as_map().entries.size() == 2);
    const ycpp::Any* anchor = field_of(*cursor, "anchor");
    const ycpp::Any* head = field_of(*cursor, "head");
    REQUIRE(anchor != nullptr);
    REQUIRE(head != nullptr);
    CHECK(anchor->kind() == ycpp::AnyKind::map);   // an object, not a string
    CHECK(head->kind() == ycpp::AnyKind::map);

    // The same positions Yjs's own relativePositionToJSON writes for this text.
    ycpp::Doc mirror(4242);
    mirror_text(mirror, t.a.doc);
    const std::optional<ycpp::RelativePosition> at_two = mirror.text(kKey).sticky_index(2);
    const std::optional<ycpp::RelativePosition> at_five = mirror.text(kKey).sticky_index(5);
    REQUIRE(at_two.has_value());
    REQUIRE(at_five.has_value());
    const std::optional<ycpp::RelativePosition> written_anchor =
        ycpp::relative_position_from_json(ycpp::to_json(*anchor));
    const std::optional<ycpp::RelativePosition> written_head =
        ycpp::relative_position_from_json(ycpp::to_json(*head));
    REQUIRE(written_anchor.has_value());
    REQUIRE(written_head.has_value());
    CHECK(*written_anchor == *at_two);
    CHECK(*written_head == *at_five);
}

TEST_CASE("a state written the way y-codemirror writes it is read") {
    Twins t;
    t.a.text.insert({0, 0}, "hello world");
    REQUIRE(t.b.text.text() == "hello world");

    ycpp::Doc mirror(4242);
    mirror_text(mirror, t.a.doc);
    const std::optional<ycpp::RelativePosition> at_three = mirror.text(kKey).sticky_index(3);
    const std::optional<ycpp::RelativePosition> at_eight = mirror.text(kKey).sticky_index(8);
    REQUIRE(at_three.has_value());
    REQUIRE(at_eight.has_value());

    publish_state(t.b.doc, 5000, cursor_state("C", "#ff0000", *at_three, *at_eight));

    REQUIRE(t.b.presence->others.get().size() == 1);
    const PeerMark& mark = t.b.presence->others.get().front();
    CHECK(mark.name == "C");
    CHECK(mark.color == core::Color::rgba(0xff, 0x00, 0x00));
    CHECK(mark.selection == Range{{0, 3}, {0, 8}});
}

TEST_CASE("a malformed cursor shows nothing and does not throw") {
    Twins t;
    t.a.text.insert({0, 0}, "hello");
    REQUIRE(t.b.text.text() == "hello");

    CHECK_NOTHROW(publish_state(t.b.doc, 6001,
                                R"({"user":{"name":"X","color":"#00ff00","colorLight":"#00ff0033"},)"
                                R"("cursor":7})"));
    CHECK(t.b.presence->others.get().empty());

    ycpp::RelativePosition missing;
    missing.tname = std::pmr::string(kKey);
    missing.item = ycpp::ID{t.a.doc.client_id(), 9999};   // a clock the text never reached
    CHECK_NOTHROW(publish_state(t.b.doc, 6002, cursor_state("Y", "#0000ff", missing, missing)));
    CHECK(t.b.presence->others.get().empty());

    CHECK_NOTHROW(publish_state(t.b.doc, 6003,
                                R"({"user":{"name":"Z","color":"#123456","colorLight":"#12345633"},)"
                                R"("cursor":null})"));
    CHECK(t.b.presence->others.get().empty());
}

TEST_CASE("a quiet peer times out and a later state brings it back") {
    Twins t;
    t.a.text.insert({0, 0}, "hello");
    t.a.presence->mine = Range{{0, 5}, {0, 5}};
    REQUIRE(t.b.presence->others.get().size() == 1);

    t.b.presence->tick(now_ms() + 31000);
    CHECK(t.b.presence->others.get().empty());

    t.a.presence->mine = Range{{0, 3}, {0, 3}};
    REQUIRE(t.b.presence->others.get().size() == 1);
    CHECK(t.b.presence->others.get().front().selection == Range{{0, 3}, {0, 3}});
}

TEST_CASE("twenty peers: every mark moves, rebuilt once per text change") {
    Twins t;
    t.a.text.insert({0, 0}, "hello world");
    REQUIRE(t.b.text.text() == "hello world");

    std::vector<std::unique_ptr<FakePeer>> peers;
    for (int i = 0; i < 20; ++i) {
        auto peer = std::make_unique<FakePeer>(1000 + static_cast<std::uint64_t>(i), t.b.doc);
        const std::size_t at = 1 + static_cast<std::size_t>(i) % 10;
        const std::optional<ycpp::RelativePosition> position = peer->text().sticky_index(at);
        REQUIRE(position.has_value());
        peer->publish(t.b.doc,
                      cursor_state("P" + std::to_string(i), "#30bced", *position, *position));
        peers.push_back(std::move(peer));
    }
    REQUIRE(t.b.presence->others.get().size() == 20);

    int rebuilt = 0;
    core::Connection watched = t.b.presence->others.on_change().connect(
        [&rebuilt](const std::vector<PeerMark>&) { ++rebuilt; });

    t.b.text.insert({0, 0}, "XY");
    REQUIRE(t.b.text.text() == "XYhello world");

    const std::vector<PeerMark>& marks = t.b.presence->others.get();
    REQUIRE(marks.size() == 20);
    for (int i = 0; i < 20; ++i) {
        const std::string name = "P" + std::to_string(i);
        const auto found = std::find_if(marks.begin(), marks.end(),
                                        [&name](const PeerMark& mark) { return mark.name == name; });
        REQUIRE(found != marks.end());
        const std::size_t index = 3 + static_cast<std::size_t>(i) % 10;   // "XY" typed before it
        CHECK(found->selection == Range{{0, index}, {0, index}});
    }
    CHECK(rebuilt <= 2);   // the change and its awareness echo, never once per peer (20)
    static_cast<void>(watched);   // the connection has to outlive the edit above
}
