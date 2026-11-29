// crdt::Doc::bind_rich_text: one text::Document follows one shared Yjs text in the shape a y-quill
// page writes, so spans, block kinds and levels travel and merge with the characters
// (doc/design/sync.md step 5).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/crdt/doc.hpp>
#include <prism/crdt/sync.hpp>
#include <prism/text/document.hpp>

#include <ycpp/any.hpp>
#include <ycpp/doc.hpp>
#include <ycpp/text.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace prism;
using namespace prism::crdt;
using namespace prism::text;

namespace {

// Two Docs, each with a Document bound to the same rich text, synced both ways. `unwire` lets a test
// edit both sides before `exchange` merges them; keep the rig alive, since dropping the Connections
// unsyncs the peers again.
struct Peers {
    Document text_a;
    Document text_b;
    Doc a;
    Doc b;
    core::Connection to_b;
    core::Connection to_a;

    Peers() {
        a.bind_rich_text("text", text_a);
        b.bind_rich_text("text", text_b);
        to_b = a.on_update().connect([this](std::span<const std::byte> update) { b.apply_update(update); });
        to_a = b.on_update().connect([this](std::span<const std::byte> update) { a.apply_update(update); });
    }

    void unwire() {
        to_b.disconnect();
        to_a.disconnect();
    }

    // What each peer wrote, handed to the other: both sides read the other's state before applying,
    // so neither's update depends on the order they land in.
    void exchange() {
        const std::vector<std::byte> from_a = a.encode_since(b.state_vector());
        const std::vector<std::byte> from_b = b.encode_since(a.state_vector());
        a.apply_update(from_b);
        b.apply_update(from_a);
    }
};

// The update a Doc holds, applied to a raw ycpp document: what a peer in another language reads.
void copy_into(ycpp::Doc& peer, const Doc& doc) {
    const std::vector<std::byte> update = doc.encode_since({});
    REQUIRE(peer
                .apply_update(std::span(reinterpret_cast<const ycpp::byte*>(update.data()),
                                        update.size()))
                .has_value());
}

void copy_into(Doc& doc, const ycpp::Doc& peer) {
    const std::vector<ycpp::byte> update = peer.encode_state_as_update(ycpp::StateVector{});
    doc.apply_update(std::span(reinterpret_cast<const std::byte*>(update.data()), update.size()));
}

const ycpp::Any* find(const ycpp::AnyMap& op, std::string_view key) {
    for (const auto& [name, value] : op.entries)
        if (name == key) return &value;
    return nullptr;
}

std::string value_text(const ycpp::Any& value) {
    switch (value.kind()) {
    case ycpp::AnyKind::boolean: return value.as_bool() ? "true" : "false";
    case ycpp::AnyKind::integer: return std::to_string(value.as_integer());
    case ycpp::AnyKind::string: return std::string(value.as_string());
    default: return "?";
    }
}

// The attributes an op carries, as `key=value` pairs sorted and `,` apart. A null one says a format
// is turned off, which reads as none: that is how the delta spells an absent style.
std::string attrs_text(const ycpp::AnyMap& op) {
    const ycpp::Any* attributes = find(op, "attributes");
    if (attributes == nullptr || attributes->kind() != ycpp::AnyKind::map) return {};
    std::vector<std::string> pairs;
    for (const auto& [key, value] : attributes->as_map().entries) {
        if (value.kind() == ycpp::AnyKind::null || value.kind() == ycpp::AnyKind::undefined) continue;
        pairs.push_back(std::string(key) + "=" + value_text(value));
    }
    std::ranges::sort(pairs);
    std::string out;
    for (const std::string& pair : pairs) {
        if (!out.empty()) out += ',';
        out += pair;
    }
    return out;
}

// A delta as a test reads it: one entry per run, the text it inserts then its attributes.
std::vector<std::string> shape(const std::vector<ycpp::Any>& delta) {
    std::vector<std::string> out;
    for (const ycpp::Any& op : delta) {
        if (op.kind() != ycpp::AnyKind::map) continue;
        const ycpp::Any* inserted = find(op.as_map(), "insert");
        const std::string text =
            inserted != nullptr && inserted->kind() == ycpp::AnyKind::string ? std::string(inserted->as_string()) : "?";
        out.push_back(text + "|" + attrs_text(op.as_map()));
    }
    return out;
}

// A task item's box, as the Markdown parser writes it for the Document's `info` (■ / □): the
// attribute says checked or not, rather than the block kind.
const std::string unchecked_box = "\xE2\x96\xA1";
const std::string checked_box = "\xE2\x96\xA0";

} // namespace

TEST_CASE("each rich style travels to the other peer, and comes off there") {
    Peers p;
    p.unwire();
    Link link(p.a, p.b);   // the real y-protocols messages, both ways
    p.text_a.insert({0, 0}, "hello");
    REQUIRE(p.text_b.text() == "hello");

    struct Case {
        Style style;
        std::string target;
    };
    for (const Case& c : {Case{Style::strong, ""}, Case{Style::emphasis, ""}, Case{Style::code, ""},
                          Case{Style::strike, ""}, Case{Style::link, "https://example.com"}}) {
        p.text_a.style({{0, 0}, {0, 5}}, c.style, c.target);
        REQUIRE(p.text_b[0].spans.size() == 1);
        CHECK(p.text_b[0].spans[0] == Span{0, 5, c.style, c.target});

        p.text_a.unstyle({{0, 0}, {0, 5}}, c.style);
        CHECK(p.text_b[0].spans.empty());
    }
}

TEST_CASE("each block kind travels to the other peer, and comes off there") {
    Peers p;
    p.unwire();
    Link link(p.a, p.b);
    p.text_a.insert({0, 0}, "hello");
    REQUIRE(p.text_b.text() == "hello");

    struct Case {
        BlockKind kind;
        int level;
        std::string info;      // what the Document carries: a bullet's glyph, a list's number
        std::string arrived;   // what the peer rebuilds from the attributes, not from `info`
    };
    for (const Case& c : {Case{BlockKind::heading, 2, "", ""}, Case{BlockKind::quote, 0, "", ""},
                          Case{BlockKind::bullet, 1, "\xE2\x97\xA6", "\xE2\x97\xA6"},
                          Case{BlockKind::ordered, 0, "1.", "1."}, Case{BlockKind::bullet, 0, unchecked_box, unchecked_box},
                          Case{BlockKind::bullet, 2, checked_box, checked_box}, Case{BlockKind::code, 0, "cpp", "cpp"},
                          Case{BlockKind::rule, 0, "", ""}, Case{BlockKind::table_row, 1, "", ""}}) {
        p.text_a.set_kind(0, c.kind, c.level, c.info);
        CHECK(p.text_b[0].kind == c.kind);
        CHECK(p.text_b[0].level == c.level);
        CHECK(p.text_b[0].info == c.arrived);
    }

    p.text_a.set_kind(0, BlockKind::paragraph);
    CHECK(p.text_b[0].kind == BlockKind::paragraph);
    CHECK(p.text_b[0].level == 0);
}

// The shared text has the shape y-quill writes: the characters, formats as attributes on them, and
// the kind of a block on the newline that ends it, with one final newline always there.
TEST_CASE("the shared text is the delta a Quill page writes") {
    Doc a;
    Document text;
    a.bind_rich_text("text", text);
    text.insert({0, 0}, "hello world");
    text.style({{0, 6}, {0, 11}}, Style::strong);
    text.set_kind(0, BlockKind::heading, 2);

    ycpp::Doc peer(99);
    copy_into(peer, a);
    CHECK(shape(peer.text("text").to_delta()) ==
          std::vector<std::string>{"hello |", "world|bold=true", "\n|header=2"});
}

TEST_CASE("a delta a Quill page wrote is read back as spans and kinds") {
    ycpp::Doc peer(77);
    ycpp::TextRef shared = peer.text("text");
    REQUIRE(shared.insert(0, "hello ").has_value());
    REQUIRE(shared.insert(6, "world", ycpp::AnyMap{.entries = {{"bold", ycpp::Any(true)}}}).has_value());
    REQUIRE(shared.insert(11, "\n", ycpp::AnyMap{.entries = {{"header", ycpp::Any(std::int64_t{2})}}}).has_value());

    Doc doc;
    Document text;
    doc.bind_rich_text("text", text);
    copy_into(doc, peer);

    REQUIRE(text.size() == 1);
    CHECK(text[0].text == "hello world");
    REQUIRE(text[0].spans.size() == 1);
    CHECK(text[0].spans[0] == Span{6, 11, Style::strong, ""});
    CHECK(text[0].kind == BlockKind::heading);
    CHECK(text[0].level == 2);
}

TEST_CASE("a bold and a typing inside it merge") {
    Peers p;
    p.text_a.insert({0, 0}, "hello world");
    REQUIRE(p.text_b.text() == "hello world");
    p.unwire();

    p.text_a.style({{0, 6}, {0, 11}}, Style::strong);
    p.text_b.insert({0, 8}, "X");
    p.exchange();

    CHECK(p.text_a.text() == "hello woXrld");
    CHECK(p.text_b.text() == "hello woXrld");
    for (const Document* seen : {&p.text_a, &p.text_b}) {
        REQUIRE((*seen)[0].spans.size() == 1);
        CHECK((*seen)[0].spans[0] == Span{6, 12, Style::strong, ""});
    }
}

TEST_CASE("a heading and a typing in it merge") {
    Peers p;
    p.text_a.insert({0, 0}, "title");
    REQUIRE(p.text_b.text() == "title");
    p.unwire();

    p.text_a.set_kind(0, BlockKind::heading, 2);
    p.text_b.insert({0, 5}, "!");
    p.exchange();

    for (const Document* seen : {&p.text_a, &p.text_b}) {
        CHECK((*seen)[0].text == "title!");
        CHECK((*seen)[0].kind == BlockKind::heading);
        CHECK((*seen)[0].level == 2);
    }
}

// Whether text typed right after a link on one peer, while the other makes the link, lands inside
// it is Yjs's call: the typing and the link's end marker sit at one place, ordered by client id.
// What must hold is that both peers agree.
TEST_CASE("a link and a typing right after it merge the same way on both peers") {
    Peers p;
    p.text_a.insert({0, 0}, "hello");
    REQUIRE(p.text_b.text() == "hello");
    p.unwire();

    p.text_a.style({{0, 0}, {0, 5}}, Style::link, "https://example.com");
    p.text_b.insert({0, 5}, " world");
    p.exchange();

    CHECK(p.text_a.text() == "hello world");
    CHECK(p.text_b.text() == "hello world");
    CHECK(p.text_a[0].spans == p.text_b[0].spans);
    REQUIRE_FALSE(p.text_a[0].spans.empty());
    CHECK(p.text_a[0].spans[0].begin == 0);
    CHECK(p.text_a[0].spans[0].style == Style::link);
}

TEST_CASE("typing at the end of a bold span stays bold, and after a link stays out of it") {
    {
        Peers p;
        p.text_a.insert({0, 0}, "hi");
        p.text_a.style({{0, 0}, {0, 2}}, Style::strong);
        p.text_a.insert({0, 2}, "!");
        REQUIRE(p.text_b.text() == "hi!");
        REQUIRE(p.text_b[0].spans.size() == 1);
        CHECK(p.text_b[0].spans[0] == Span{0, 3, Style::strong, ""});
    }
    {
        Peers p;
        p.text_a.insert({0, 0}, "hi");
        p.text_a.style({{0, 0}, {0, 2}}, Style::link, "https://example.com");
        p.text_a.insert({0, 2}, "!");
        REQUIRE(p.text_b.text() == "hi!");
        REQUIRE(p.text_b[0].spans.size() == 1);
        CHECK(p.text_b[0].spans[0] == Span{0, 2, Style::link, "https://example.com"});
    }
}

TEST_CASE("undo takes a bold back off both peers") {
    Peers p;
    p.text_a.insert({0, 0}, "hello");
    p.text_a.break_undo_group();
    p.text_a.style({{0, 0}, {0, 5}}, Style::strong);
    REQUIRE(p.text_b[0].spans.size() == 1);

    CHECK(p.text_a.undo());
    CHECK(p.text_a[0].spans.empty());
    CHECK(p.text_b[0].spans.empty());
    CHECK(p.text_a.text() == "hello");
    CHECK(p.text_b.text() == "hello");
}

TEST_CASE("a hostile attribute is ignored, and an unknown one left alone") {
    ycpp::Doc hostile(78);
    ycpp::TextRef written = hostile.text("text");
    REQUIRE(written.insert(0, "ab").has_value());
    REQUIRE(written
                .insert(2, "\n", ycpp::AnyMap{.entries = {{"header", ycpp::Any("x")},
                                                           {"link", ycpp::Any(std::int64_t{3})},
                                                           {"blockquote", ycpp::Any(std::int64_t{1})}}})
                .has_value());

    Doc doc;
    Document text;
    doc.bind_rich_text("text", text);
    copy_into(doc, hostile);

    CHECK(text.text() == "ab");
    CHECK(text[0].kind == BlockKind::paragraph);   // "x" is no heading level, 1 is no bool
    CHECK(text[0].spans.empty());                  // and an attribute on a character is no link

    // An attribute this code does not know is neither shown nor formatted away by a local edit, and
    // text typed inside it takes it, as a Quill page would.
    Doc kept;
    Document shown;
    kept.bind_rich_text("text", shown);
    ycpp::Doc painter(79);
    ycpp::TextRef run = painter.text("text");
    REQUIRE(run.insert(0, "cd", ycpp::AnyMap{.entries = {{"color", ycpp::Any("#f00")}}}).has_value());
    copy_into(kept, painter);

    shown.insert({0, 2}, "!");
    ycpp::Doc reader(80);
    copy_into(reader, kept);
    CHECK(shape(reader.text("text").to_delta()) == std::vector<std::string>{"cd!|color=#f00", "\n|"});
}

// An embed (a Quill image) is one unit of the shared text: the Document shows it as U+FFFC, as a
// plain binding does, so a local edit after it lands where it was typed.
TEST_CASE("an embed a Quill page wrote holds its place, and an edit after it lands right") {
    ycpp::Doc quill(81);
    ycpp::TextRef written = quill.text("text");
    REQUIRE(written.insert(0, "a").has_value());
    REQUIRE(written.insert_embed(1, ycpp::Any("image.png")).has_value());
    REQUIRE(written.insert(2, "b\n").has_value());

    Doc doc;
    Document text;
    doc.bind_rich_text("text", text);
    copy_into(doc, quill);
    CHECK(text.text() == "a\xEF\xBF\xBC" "b");

    text.insert({0, text[0].text.size()}, "c");
    ycpp::Doc reader(82);
    copy_into(reader, doc);
    CHECK(reader.text("text").to_string() == "abc\n");
}

// A paste of several formatted blocks (what assign does with a parsed Markdown file): every block's
// formatting reaches the peer, and the peer that pasted keeps its own.
TEST_CASE("a paste of several formatted blocks keeps its formatting on both peers") {
    Peers p;
    std::vector<Block> pasted{
        Block{.text = "Title", .kind = BlockKind::heading, .level = 1},
        Block{.text = "some bold text", .spans = {Span{5, 9, Style::strong, ""}}},
        Block{.text = "one", .kind = BlockKind::bullet, .info = "\xE2\x80\xA2"},
        Block{.text = "two", .kind = BlockKind::bullet, .info = "\xE2\x80\xA2"},
    };
    p.text_a.assign(Document{pasted});

    for (const Document* seen : {&p.text_a, &p.text_b}) {
        REQUIRE(seen->size() == 4);
        CHECK((*seen)[0].kind == BlockKind::heading);
        CHECK((*seen)[0].level == 1);
        REQUIRE((*seen)[1].spans.size() == 1);
        CHECK((*seen)[1].spans[0] == Span{5, 9, Style::strong, ""});
        CHECK((*seen)[2].kind == BlockKind::bullet);
        CHECK((*seen)[3].kind == BlockKind::bullet);
        CHECK((*seen)[3].text == "two");
    }
}
