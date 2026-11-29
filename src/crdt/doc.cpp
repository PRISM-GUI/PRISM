#include <prism/crdt/doc.hpp>

#include <prism/core/utf8.hpp>
#include <prism/text/document.hpp>

#include "fractional_index.hpp"
#include "review_build.hpp"
#include "rich_text.hpp"
#include "utf16.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <ycpp/awareness.hpp>
#include <ycpp/doc.hpp>
#include <ycpp/json.hpp>
#include <ycpp/map.hpp>
#include <ycpp/relative_position.hpp>
#include <ycpp/snapshot.hpp>
#include <ycpp/text.hpp>
#include <ycpp/undo_manager.hpp>

namespace prism::crdt {

namespace {

// One field bound to one key of the root map (a nested struct's key is dotted: "in.on"): how to
// write a value into it, and the connection that carries its edits the other way.
struct Binding {
    std::string key;
    std::function<bool(const Value&)> write;
    Value initial;   // the field's value as the code set it: what an absent key means
    core::Connection changed;
};

// Yjs gives every replica a random 32-bit client id, which is what keeps two peers' edits apart
// and lets a merge keep both. A hosted build asks the OS, plus a counter that keeps replicas in one
// process apart; a board has no entropy source, so it takes the clock instead.
// simplify: a board booted at the same tick as another picks the same seed; upgrade: the chip's
// unique id, or the platform's entropy source where it has one.
std::uint64_t next_client_id() {
    static std::atomic<std::uint64_t> counter{0};
#if defined(PRISM_FRAME_PORT)
    const std::uint64_t seed = static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
#else
    const std::uint64_t seed = std::random_device{}();
#endif
    // 32 bits, as Yjs's own random client id is: a JS peer reads it as a plain Number and must not
    // see it rounded.
    return (seed + counter.fetch_add(1)) & 0xffffffffULL;
}

// The clock an awareness state is stamped with: one that only moves forward while the process
// runs, which is all "this peer has been quiet too long" needs.
std::uint64_t now_ms() {
    const auto since_epoch = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(since_epoch).count());
}

std::vector<std::byte> copy_bytes(std::span<const ycpp::byte> bytes) {
    if (bytes.empty()) return {};
    const auto* begin = reinterpret_cast<const std::byte*>(bytes.data());
    return std::vector<std::byte>(begin, begin + bytes.size());
}

std::span<const ycpp::byte> as_ycpp(std::span<const std::byte> bytes) {
    return {reinterpret_cast<const ycpp::byte*>(bytes.data()), bytes.size()};
}

// A stored map value in the variant the fields speak. Anything else (a nested array, a map, a null)
// is not a scalar and reads as monostate, which no field accepts: it is left alone.
Value output_value(const ycpp::Any& value) {
    switch (value.kind()) {
        case ycpp::AnyKind::boolean: return value.as_bool();
        case ycpp::AnyKind::integer: return value.as_integer();
        case ycpp::AnyKind::real: return value.as_real();
        case ycpp::AnyKind::big_int: return value.as_big_int();
        case ycpp::AnyKind::string: return std::string(value.as_string());
        default: return std::monostate{};
    }
}

ycpp::Any input_for(const Value& value) {
    if (const auto* text = std::get_if<std::string>(&value)) return ycpp::Any(std::string_view(*text));
    if (const auto* flag = std::get_if<bool>(&value)) return ycpp::Any(*flag);
    if (const auto* number = std::get_if<double>(&value)) return ycpp::Any(*number);
    if (const auto* integer = std::get_if<std::int64_t>(&value)) return ycpp::Any(*integer);
    return ycpp::Any(nullptr);
}

std::string join_key(std::string_view map_path, std::string_view key) {
    return map_path.empty() ? std::string(key) : std::string(map_path) + '.' + std::string(key);
}

std::optional<Value> current_value(const ycpp::MapRef& map, std::string_view key) {
    std::optional<ycpp::Any> output = map.get(key);
    if (!output.has_value()) return std::nullopt;
    return output_value(*output);
}

// A scalar is never nested too deep, the one error a set reports; a refused write sends nothing.
bool write_value(ycpp::MapRef& map, std::string_view key, const Value& value) {
    return map.set(key, input_for(value)).has_value();
}

// One entry of a shared list: the item id (its key in the list's root map), the sort key that places
// it, and the item's shared fields (one "v" for a scalar item, one per struct member).
struct ListEntry {
    std::string id;
    std::string order;
    list_detail::Fields fields;
};

// ycpp hands its observers a function pointer and a context, as awareness does: keep the entry when
// it reads like one, leave it out otherwise. An entry another language wrote by hand -- not a map,
// no sort key, a sort key that is not a string -- names no row this code can place, so it is skipped
// and never thrown on.
constexpr std::size_t max_sort_key = 4096;

void collect_list_entry(void* context, std::string_view key, const ycpp::Any& value) {
    auto* entries = static_cast<std::vector<ListEntry>*>(context);
    if (value.kind() != ycpp::AnyKind::map) return;
    const ycpp::AnyMap& item = value.as_map();
    const ycpp::Any* order = nullptr;
    for (const auto& [name, field] : item.entries)
        if (std::string_view(name) == "o") order = &field;
    if (order == nullptr || order->kind() != ycpp::AnyKind::string) return;
    // Placing a row next to this one walks its key a digit at a time (fractional_index.hpp): an
    // absurd key a peer wrote by hand would exhaust the stack. Keys this code writes grow by about a
    // character per six inserts at one gap, far below the cap.
    // simplify: a run past the cap is not re-keyed; upgrade: rebalance a run as keys pass 64.
    if (order->as_string().empty() || order->as_string().size() > max_sort_key) return;
    ListEntry entry;
    entry.id = std::string(key);
    entry.order = std::string(order->as_string());
    for (const auto& [name, field] : item.entries)
        if (std::string_view(name) != "o") entry.fields.emplace_back(std::string(name), output_value(field));
    entries->push_back(std::move(entry));
}

// The list as another replica left it: its entries in list order, which is (sort key, item id), so
// two peers that each insert at the same place agree on which comes first.
std::vector<ListEntry> list_entries(const ycpp::MapRef& map) {
    std::vector<ListEntry> entries;
    map.for_each(&collect_list_entry, &entries);
    std::ranges::sort(entries, {}, [](const ListEntry& entry) {
        return std::pair<std::string_view, std::string_view>(entry.order, entry.id);
    });
    return entries;
}

// Does a local item describe the same row as a shared entry? Every field the local item has is in
// the entry with the same value; a field the entry lacks, or holds as something else, says the row
// changed. Extra fields on the entry are ignored: another replica's version of this code may share
// more of a struct than this one does, and that is no reason to rewrite the row.
bool same_fields(const list_detail::Fields& local, const list_detail::Fields& shared) {
    return std::ranges::all_of(local, [&shared](const auto& field) {
        const auto found = std::ranges::find_if(shared, [&field](const auto& other) {
            return other.first == field.first;
        });
        return found != shared.end() && value_detail::same_value(field.second, found->second);
    });
}

// Rotates one per-slot mirror (`ids`, `keys`) the way core::List::move rotates the items: the moved
// end swings over the others it passed.
template <typename T>
void rotate_like_move(std::vector<T>& values, std::size_t from, std::size_t to) {
    const auto first = values.begin() + static_cast<std::ptrdiff_t>(std::min(from, to));
    const auto last = values.begin() + static_cast<std::ptrdiff_t>(std::max(from, to)) + 1;
    if (from < to) std::rotate(first, first + 1, last);
    else std::rotate(first, last - 1, last);
}

std::vector<std::byte> encoded_state_vector(const ycpp::Doc& doc) {
    ycpp::Encoder encoder;
    doc.state_vector().encode(encoder);
    return copy_bytes(encoder.bytes());
}

// A peer's state vector, or the empty one when it sent none or sent something unreadable: an empty
// state vector asks for the whole document, which is the safe answer to a catch-up request.
ycpp::StateVector decoded_state_vector(std::span<const std::byte> peer_state) {
    if (peer_state.empty()) return ycpp::StateVector{};
    ycpp::Decoder decoder(as_ycpp(peer_state));
    std::expected<ycpp::StateVector, ycpp::Error> decoded = ycpp::StateVector::decode(decoder);
    if (!decoded.has_value()) return ycpp::StateVector{};
    return std::move(*decoded);
}

std::vector<std::byte> encoded_since(const ycpp::Doc& doc, std::span<const std::byte> peer_state) {
    return copy_bytes(doc.encode_state_as_update(decoded_state_vector(peer_state)));
}

// The changed run in the middle of two texts, both ends cut back to a code point start so no UTF-8
// sequence is split (typing é after é must not cut between its two bytes).
struct Difference {
    std::size_t begin = 0, old_end = 0;   // bytes into the text before the edit
    std::string inserted{};               // what took their place
};

Difference difference(std::string_view before, std::string_view after) {
    const std::size_t shortest = std::min(before.size(), after.size());
    std::size_t prefix = 0;
    while (prefix < shortest && before[prefix] == after[prefix]) ++prefix;
    prefix = core::utf8::snap(before, prefix);
    std::size_t suffix = 0;
    while (suffix < shortest - prefix &&
           before[before.size() - 1 - suffix] == after[after.size() - 1 - suffix])
        ++suffix;
    while (suffix > 0 && core::utf8::is_continuation(before[before.size() - suffix])) --suffix;
    return {prefix, before.size() - suffix, std::string(after.substr(prefix, after.size() - suffix - prefix))};
}

// One entry of a text's delta, as YText.toDelta writes them: {"insert": text},
// {"delete": units} or {"retain": units}, the number in UTF-16 units.
const ycpp::Any* delta_value(const ycpp::AnyMap& op, std::string_view key) {
    for (const auto& [name, value] : op.entries)
        if (std::string_view(name) == key) return &value;
    return nullptr;
}

std::optional<std::string_view> delta_text(const ycpp::AnyMap& op, std::string_view key) {
    const ycpp::Any* value = delta_value(op, key);
    if (value == nullptr || value->kind() != ycpp::AnyKind::string) return std::nullopt;
    return value->as_string();
}

// An embed (an image, a shared map) is one UTF-16 unit in a Yjs text. A plain-text Document shows it
// as U+FFFC, the object replacement character, which also counts one: skipping it would shift every
// later index from that peer. Erasing the U+FFFC locally erases the embed.
constexpr std::string_view object_replacement = "\xEF\xBF\xBC";

std::optional<std::string_view> inserted_text(const ycpp::AnyMap& op) {
    if (const std::optional<std::string_view> text = delta_text(op, "insert")) return text;
    if (delta_value(op, "insert") != nullptr) return object_replacement;
    return std::nullopt;
}

std::size_t delta_count(const ycpp::AnyMap& op, std::string_view key) {
    const ycpp::Any* value = delta_value(op, key);
    if (value == nullptr) return 0;
    if (value->kind() == ycpp::AnyKind::integer)
        return static_cast<std::size_t>(std::max<std::int64_t>(0, value->as_integer()));
    if (value->kind() == ycpp::AnyKind::real)
        return static_cast<std::size_t>(std::max(0.0, value->as_real()));
    return 0;
}

// Blocks' text joined by newlines: a Document's text, read from the shared blocks.
std::string joined(const std::vector<prism::text::Block>& blocks) {
    std::string text;
    for (const prism::text::Block& block : blocks) {
        if (&block != &blocks.front()) text += '\n';
        text += block.text;
    }
    return text;
}

} // namespace

struct Doc::Impl {
    Impl() : Impl(std::span<const ycpp::byte>{}, true) {}

    // A fork's: the state it starts from is applied before this replica's own observers go in, so
    // seeding it tells nobody, and gc stays off so a review can still read what was removed.
    explicit Impl(std::span<const ycpp::byte> state) : Impl(state, false) {}

    // Where both of those end: gc as the replica wants it, then a state to start from, applied before
    // this replica's own observers go in.
    Impl(std::span<const ycpp::byte> state, bool gc)
        : doc(next_client_id(), gc), root_map(doc.map("model")), awareness(doc.client_id(), now_ms()) {
        awareness_clients.insert(doc.client_id());
        awareness.observe(&Impl::awareness_event, this);
        if (!state.empty()) static_cast<void>(doc.apply_update(state));
        local_updates = doc.on_update(&Impl::forward_update, this);
        app_undo = undo_manager("model");
    }

    // One undo manager over one root type: `model`, or a list's `list:<key>`. It records this
    // replica's own transactions only, so a peer's update neither enters its stack nor clears it
    // (capture_local), and its timeout reads this Impl's clock, which a test may step.
    std::unique_ptr<ycpp::UndoManager> undo_manager(std::string_view root) {
        auto manager = std::make_unique<ycpp::UndoManager>(doc, ycpp::UndoOptions{
                                                                   .capture_timeout = 500,
                                                                   .ignore_remote_map_changes = false,
                                                                   .now = &Impl::clock_of,
                                                                   .now_context = this,
                                                               });
        manager->add_to_scope(std::nullopt, root);
        manager->set_capture_transaction(&Impl::capture_local, this);
        return manager;
    }

    // Yjs reads the capture timeout from the wall clock; here it comes from the injected one when
    // set, so two edits at a test's chosen times group the way the test says.
    std::uint64_t clock_ms() const { return clock != nullptr ? clock(clock_context) : now_ms(); }
    static std::uint64_t clock_of(void* self) { return static_cast<Impl*>(self)->clock_ms(); }

    // A peer's update being applied is not this replica's edit: the manager leaves it alone.
    static bool capture_local(void* self, const ycpp::Doc&, const ycpp::Any&) {
        return !static_cast<Impl*>(self)->applying_remote;
    }

    // ycpp reports every transaction once, with its own update: a local one goes to the peers as it
    // is, with no diff to compute (a diff against a state vector walks the whole store for its delete
    // set, which made each local edit cost the size of the document). A peer's update being applied
    // is not sent back.
    static void forward_update(void* context, std::span<const ycpp::byte> update) {
        auto* self = static_cast<Impl*>(context);
        if (self->applying_remote || update.empty()) return;
        self->updates.emit(std::span<const std::byte>(reinterpret_cast<const std::byte*>(update.data()),
                                                      update.size()));
    }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    // ycpp hands its observers a function pointer and a context: this one keeps the client set and
    // sends a local change out, and stays quiet about a peer's update being applied here.
    static void awareness_event(void* context, ycpp::AwarenessKind kind,
                                const ycpp::AwarenessChanges& changes, const ycpp::Any&) {
        static_cast<Impl*>(context)->record_awareness(kind, changes);
    }

    void record_awareness(ycpp::AwarenessKind kind, const ycpp::AwarenessChanges& changes) {
        for (const std::uint64_t client : changes.added) awareness_clients.insert(client);
        for (const std::uint64_t client : changes.updated) awareness_clients.insert(client);
        for (const std::uint64_t client : changes.removed) awareness_clients.erase(client);
        std::vector<std::uint64_t> touched(changes.added.begin(), changes.added.end());
        touched.insert(touched.end(), changes.updated.begin(), changes.updated.end());
        touched.insert(touched.end(), changes.removed.begin(), changes.removed.end());
        // Presence rebuilds its marks on any state change, a peer's applied one included; only an
        // update carries one to the peers, so an applied one stays off the wire.
        if (kind == ycpp::AwarenessKind::update && !touched.empty()) awareness_changed.emit();
        if (kind != ycpp::AwarenessKind::update || applying_awareness || touched.empty()) return;
        const auto encoded = awareness.encode_update(touched);
        if (!encoded) return;
        const std::vector<std::byte> bytes = copy_bytes(*encoded);
        awareness_updates.emit(std::span<const std::byte>(bytes));
    }

    // A Document bound to one shared text: `shadow` is that text as last synced, so a local edit
    // diffs against it and a peer's delta replays onto the Document from it. `busy` marks our own
    // writes, which must not come back as a local edit to send. `undo` is the history the Document
    // undoes through, scoped to this text alone, so Ctrl+Z takes back only this replica's writing.
    struct TextBinding {
        ~TextBinding() {
            observer.disconnect();
            // Before the manager goes: a Document that outlives this binding must not keep calling
            // into it, and one destroyed first (the token expired) has nothing left to clear.
            if (!alive.expired()) document->set_history({});
        }

        Impl* owner = nullptr;
        std::string key;
        ycpp::TextRef text;
        std::string shadow;
        prism::text::Document* document = nullptr;   // qualified: `text` names the member above
        std::weak_ptr<const bool> alive;   // the Document's on_change handler owns the token
        core::Connection changed;
        ycpp::Connection observer;
        std::unique_ptr<ycpp::UndoManager> undo;
        bool busy = false;
        // A rich text shares its spans and block kinds too, on the characters and the newlines.
        bool rich = false;
    };

    // The binding of one shared text, or null when this replica does not edit it.
    TextBinding* binding_for(std::string_view name) const {
        for (const std::unique_ptr<TextBinding>& binding : texts)
            if (std::string_view(binding->key) == name) return binding.get();
        return nullptr;
    }

    // A local edit: the whole text against the shadow, sent as one delete and one insert.
    void text_local(TextBinding& b) {
        if (b.busy) return;
        if (b.rich) {
            rich_local(b);
            return;
        }
        // simplify: the text is diffed whole and its UTF-16 length counted from the start on every
        // edit, O(n); upgrade: a UTF-16 count in the Document's sum tree, and a diff of the blocks
        // that changed.
        const std::string now = b.document->text();
        const Difference change = difference(b.shadow, now);
        const std::size_t at = utf16::units(b.shadow, change.begin);
        const std::size_t gone = utf16::units(b.shadow, change.old_end) - at;
        if (gone == 0 && change.inserted.empty()) return;
        // A Yjs text holds valid UTF-8 only: what is not becomes U+FFFD, so the insert cannot be
        // refused, and the Document takes the same replacement below.
        const std::string inserted = core::utf8::sanitize(change.inserted);
        b.busy = true;
        {
            ycpp::Doc::TransactionGuard one_update = doc.transact();
            if (gone > 0) b.text.erase(at, gone);
            if (!inserted.empty()) static_cast<void>(b.text.insert(at, inserted));
        }
        if (inserted != change.inserted)
            b.document->replace_from_peer({b.document->position_at(change.begin),
                                           b.document->position_at(change.begin + change.inserted.size())},
                                          inserted);
        b.busy = false;
        b.shadow.replace(change.begin, change.old_end - change.begin, inserted);
    }

    // A peer's transaction, as its delta: retain moves over the shadow, delete and insert change
    // it where the cursor stands. One byte cursor suffices, because each part is applied to the
    // text as it has become: an insert advances it past what it inserted.
    // simplify: one replace_from_peer per part; upgrade: sticky positions (ycpp) and one splice for
    // the whole delta.
    void text_remote(TextBinding& b, std::span<const ycpp::Any> delta) {
        if (b.busy) return;
        if (b.rich) {
            b.busy = true;
            rich_remote(b);
            b.busy = false;
            return;
        }
        std::size_t at = 0;   // bytes into the shadow
        b.busy = true;
        for (const ycpp::Any& part : delta) {
            if (part.kind() != ycpp::AnyKind::map) continue;
            const ycpp::AnyMap& op = part.as_map();
            if (const std::optional<std::string_view> inserted = inserted_text(op)) {
                peer_edit(b, at, at, *inserted);
                at += inserted->size();
                continue;
            }
            if (const std::size_t gone = delta_count(op, "delete"); gone > 0) {
                peer_edit(b, at, utf16::byte_at(b.shadow, at, gone), {});
                continue;
            }
            at = utf16::byte_at(b.shadow, at, delta_count(op, "retain"));
        }
        b.busy = false;
    }

    // Bytes [begin, end) of the shadow become `inserted`; the Document follows, unless it died
    // first (its on_change handler owned the token, so this is the only thing left to check).
    void peer_edit(TextBinding& b, std::size_t begin, std::size_t end, std::string_view inserted) {
        if (!b.alive.expired())
            b.document->replace_from_peer({b.document->position_at(begin), b.document->position_at(end)},
                                          inserted);
        b.shadow.replace(begin, end - begin, inserted);
    }

    // A local edit of a rich text: the characters as a plain binding sends them, then every block
    // whose formatting the shared text does not hold yet. The Document is the truth here, and the
    // shared text follows it; what a peer's formatting says comes back through text_remote.
    void rich_local(TextBinding& b) {
        const std::string now = b.document->text();
        const Difference change = difference(b.shadow, now);
        const bool characters = change.old_end > change.begin || !change.inserted.empty();
        // Read before the transaction: the attributes in force where the text lands are those of the
        // shared text as it stands, not of the text being written.
        const std::vector<ycpp::TextRun> runs = characters ? b.text.runs() : std::vector<ycpp::TextRun>{};
        b.busy = true;
        {
            ycpp::Doc::TransactionGuard one_update = doc.transact();
            ensure_final_newline(b.text);
            if (characters) rich_characters(b, change, runs);
            push_formatting(b);
        }
        b.shadow = b.document->text();
        b.busy = false;
    }

    // A shared text ends with the newline that carries the last block's kind, so every block has one.
    // Empty, or written by a peer without it, the text gains it at the first local edit — with an
    // explicit empty map, so the newline takes no attribute from the run before it.
    void ensure_final_newline(ycpp::TextRef& text) const {
        const std::string shared = text.to_string();
        if (!shared.empty() && shared.back() == '\n') return;
        static_cast<void>(text.insert(utf16::units(shared, shared.size()), "\n", ycpp::AnyMap{}));
    }

    // The characters, as text_local sends them: one delete and one insert, the insert carrying the
    // styles the Document has where it lands, and the attributes this code does not map as they are
    // in force at that point of the shared text.
    void rich_characters(TextBinding& b, const Difference& change, const std::vector<ycpp::TextRun>& runs) {
        const std::size_t at = utf16::units(b.shadow, change.begin);
        const std::size_t gone = utf16::units(b.shadow, change.old_end) - at;
        if (gone > 0) b.text.erase(at, gone);
        if (change.inserted.empty()) return;
        const std::string inserted = core::utf8::sanitize(change.inserted);
        const prism::text::Position start = b.document->position_at(change.begin);
        const ycpp::AnyMap attributes =
            rich_detail::insert_attributes((*b.document)[start.block], start.byte, runs, at);
        static_cast<void>(b.text.insert(at, inserted, attributes));
        if (inserted != change.inserted)
            b.document->replace_from_peer({b.document->position_at(change.begin),
                                           b.document->position_at(change.begin + change.inserted.size())},
                                          inserted);
    }

    // The formatting the shared text does not hold yet, written: for each block that differs, the
    // pieces of its characters whose styles do, and its newline when its kind does. The characters
    // are in step by now, so the two block lists line up.
    // simplify: the whole text is read on every local edit, O(n); upgrade: the blocks the Change
    // names.
    void push_formatting(TextBinding& b) {
        const std::vector<prism::text::Block> shared = rich_detail::blocks_in(b.text.runs());
        if (shared.size() != b.document->size()) return;
        std::size_t unit = 0;   // where the block starts in the shared text
        for (std::size_t i = 0; i < shared.size(); ++i) {
            const prism::text::Block& block = (*b.document)[i];
            if (!rich_detail::same_format(shared[i], block)) format_block(b.text, unit, block, shared[i]);
            unit += utf16::units(block.text, block.text.size()) + 1;   // its characters, then its newline
        }
    }

    // One block's formatting, written: the pieces of its characters whose styles differ from
    // `before`, then its newline when its kind, level or info did.
    void format_block(ycpp::TextRef& text, std::size_t unit, const prism::text::Block& block,
                      const prism::text::Block& before) {
        const std::vector<std::size_t> offsets = rich_detail::unit_offsets(block.text);
        for (const rich_detail::Piece& piece : rich_detail::pieces(before, block))
            static_cast<void>(text.format(unit + offsets[piece.begin],
                                          offsets[piece.end] - offsets[piece.begin], piece.attributes));
        if (before.kind == block.kind && before.level == block.level && before.info == block.info) return;
        static_cast<void>(text.format(unit + offsets.back(), 1, rich_detail::newline_of(block)));
    }

    // A peer's transaction on a rich text: its delta also carries the final newline, which is not
    // the Document's, so the characters are the shared text without it, diffed against the shadow,
    // and the formatting is read after.
    // simplify: the whole text is diffed, O(n), and a diff can place an insert inside a run of
    // equal characters differently from the peer (only a caret notices); upgrade: replay the delta
    // with the final newline left out.
    void rich_remote(TextBinding& b) {
        if (b.alive.expired()) return;
        const std::string shared = joined(rich_detail::blocks_in(b.text.runs()));
        const Difference change = difference(b.shadow, shared);
        if (change.old_end > change.begin || !change.inserted.empty())
            peer_edit(b, change.begin, change.old_end, change.inserted);
        rich_refresh(b);
    }

    // What the shared text says of the blocks: every block whose spans, kind, level or info differ
    // from the Document's takes them from there, with no step of its own and the history kept.
    // simplify: the whole text is read on every change, O(n); upgrade: the blocks the delta touched.
    void rich_refresh(TextBinding& b) {
        if (b.alive.expired()) return;
        const std::vector<prism::text::Block> shared = rich_detail::blocks_in(b.text.runs());
        if (shared.size() != b.document->size()) return;   // the characters are not in step yet
        for (std::size_t i = 0; i < shared.size(); ++i) {
            if (rich_detail::same_format((*b.document)[i], shared[i])) continue;
            b.document->format_from_peer(i, shared[i].spans, shared[i].kind, shared[i].level, shared[i].info);
        }
        b.shadow = b.document->text();
    }

    // A list bound to one shared root map: the hooks that move items on the list side, the item ids
    // in list order (so a moved item keeps its identity) with their sort keys (so an insert places
    // itself between its neighbours without reading the map), and the hubs' connections.
    // `applying` marks our own writes, which must not come back as a local edit to send.
    struct ListBinding {
        std::string root_name;
        ycpp::MapRef map;
        list_detail::Hooks hooks;
        std::vector<std::string> ids;
        std::vector<std::string> keys;   // parallel to ids: the item's sort key
        std::vector<core::Connection> connections;
        bool applying = false;
    };

    // The binding of one shared list, or null when this replica does not edit it (a list whose hubs
    // report before its binding is stored, during bind_shared_list).
    ListBinding* list_binding(std::string_view name) const {
        for (const std::unique_ptr<ListBinding>& binding : lists)
            if (std::string_view(binding->root_name) == name) return binding.get();
        return nullptr;
    }

    // An item id: unique per replica (Yjs client id) and per item, so two peers inserting at one
    // place never pick the same one. One already in the map is passed over: a peer may have written
    // a row under an id this replica would pick next, and reusing it would overwrite that row.
    std::string new_item_id(const ycpp::MapRef& map) {
        std::string id;
        do id = std::to_string(doc.client_id()) + ':' + std::to_string(next_item++);
        while (map.contains(id));
        return id;
    }

    // A local insert: one new entry, keyed between the rows it lands between, written with its
    // fields in one transaction. Every other row keeps its key, so this costs one write, not a pass
    // over the list.
    void list_inserted(ListBinding& b, std::size_t index, list_detail::Fields fields) {
        if (b.applying || b.hooks.alive.expired()) return;
        index = std::min(index, b.ids.size());
        const std::string_view before_key = index > 0 ? std::string_view(b.keys[index - 1]) : std::string_view{};
        const std::string_view after_key = index < b.keys.size() ? std::string_view(b.keys[index]) : std::string_view{};
        const std::string key = between(before_key, after_key);
        const std::string id = new_item_id(b.map);
        b.ids.insert(b.ids.begin() + static_cast<std::ptrdiff_t>(index), id);
        b.keys.insert(b.keys.begin() + static_cast<std::ptrdiff_t>(index), key);
        {
            ycpp::Doc::TransactionGuard one_update = doc.transact();
            ycpp::MapRef item = b.map.map(id);
            static_cast<void>(write_value(item, "o", key));
            for (const auto& [name, value] : fields) static_cast<void>(write_value(item, name, value));
        }
    }

    // A local erase: the entry leaves the map, its id and key leave the mirror.
    void list_removed(ListBinding& b, std::size_t index) {
        if (b.applying || b.hooks.alive.expired() || index >= b.ids.size()) return;
        static_cast<void>(b.map.erase(b.ids[index]));
        b.ids.erase(b.ids.begin() + static_cast<std::ptrdiff_t>(index));
        b.keys.erase(b.keys.begin() + static_cast<std::ptrdiff_t>(index));
    }

    // A local set: one row, and only the fields whose shared value differs. A set that changes
    // nothing sends nothing.
    void list_updated(ListBinding& b, std::size_t index, list_detail::Fields fields) {
        if (b.applying || b.hooks.alive.expired() || index >= b.ids.size()) return;
        bool wrote = false;
        {
            ycpp::Doc::TransactionGuard one_update = doc.transact();
            ycpp::MapRef item = b.map.map(b.ids[index]);
            for (const auto& [name, value] : fields) {
                const std::optional<Value> stored = current_value(item, name);
                if (stored && value_detail::same_value(*stored, value)) continue;
                wrote = write_value(item, name, value) || wrote;
            }
        }
        if (!wrote) return;
    }

    // A local move: the mirror rotates as core::List::move rotated the items, and only the one row
    // whose place changed gets a new key, between its new neighbours. The slots move() reported as
    // updated are not rewritten: the list said they only changed place (moving()).
    void list_moved(ListBinding& b, std::size_t from, std::size_t to) {
        if (b.applying || b.hooks.alive.expired()) return;
        if (from == to || from >= b.ids.size() || to >= b.ids.size()) return;
        rotate_like_move(b.ids, from, to);
        rotate_like_move(b.keys, from, to);
        const std::string_view before_key = to > 0 ? std::string_view(b.keys[to - 1]) : std::string_view{};
        const std::string_view after_key = to + 1 < b.keys.size() ? std::string_view(b.keys[to + 1]) : std::string_view{};
        const std::string key = between(before_key, after_key);
        b.keys[to] = key;
        {
            ycpp::Doc::TransactionGuard one_update = doc.transact();
            ycpp::MapRef item = b.map.map(b.ids[to]);
            static_cast<void>(write_value(item, "o", key));
        }
    }

    // A peer's change: make the list the shared order with the fewest operations (`set` for a
    // changed value, `move` for a changed place), so views follow one sequence and never see a
    // rebuild.
    void list_remote(ListBinding& b) {
        if (b.applying || b.hooks.alive.expired()) return;   // the list went before this Doc
        const std::vector<ListEntry> shared = list_entries(b.map);
        std::unordered_map<std::string_view, std::size_t> position;
        for (std::size_t i = 0; i < shared.size(); ++i) position.emplace(shared[i].id, i);
        b.applying = true;
        for (std::size_t i = b.ids.size(); i-- > 0;) {
            if (position.contains(b.ids[i])) continue;
            b.hooks.erase(i);
            b.ids.erase(b.ids.begin() + static_cast<std::ptrdiff_t>(i));
            b.keys.erase(b.keys.begin() + static_cast<std::ptrdiff_t>(i));
        }
        // Rows before `at` are placed, so a row's current place is searched from `at` on: a list
        // already in order, or a peer joining it, replays in linear time. A row this list does not
        // hold is known without a search. Only real reorderings cost more, as core::List::move does.
        const std::unordered_set<std::string> local(b.ids.begin(), b.ids.end());   // copies: b.ids grows below
        std::size_t at = 0;
        for (const ListEntry& entry : shared) {
            const auto found = local.contains(entry.id)
                                   ? std::find(b.ids.begin() + static_cast<std::ptrdiff_t>(at), b.ids.end(), entry.id)
                                   : b.ids.end();
            if (found == b.ids.end()) {
                if (!b.hooks.insert(at, entry.fields)) continue;
                b.ids.insert(b.ids.begin() + static_cast<std::ptrdiff_t>(at), entry.id);
                b.keys.insert(b.keys.begin() + static_cast<std::ptrdiff_t>(at), entry.order);
                ++at;
                continue;
            }
            const std::size_t from = static_cast<std::size_t>(found - b.ids.begin());
            if (from != at) {
                b.hooks.move(from, at);
                rotate_like_move(b.ids, from, at);
                rotate_like_move(b.keys, from, at);
            }
            // The shared key is the one that places the row: this replica takes it, wherever its
            // own insert had guessed.
            b.keys[at] = entry.order;
            if (!same_fields(b.hooks.encode(at), entry.fields)) b.hooks.replace(at, entry.fields);
            ++at;
        }
        b.applying = false;
    }

    // Every bound field takes what the map now holds, and every bound list what its root map does:
    // what an applied update and an undo both leave to the replicas' own state.
    // simplify: every bound key is reread on every update; upgrade: observe the root map, and
    // reconcile only the keys it reports.
    void reconcile() {
        for (Binding& binding : bindings) {
            // An absent key is the code's value again: never set, or its first write undone.
            const std::optional<Value> stored = current_value(root_map, binding.key);
            binding.write(stored.value_or(binding.initial));
        }
        // simplify: every bound list is reconciled on every applied update; upgrade: observe the
        // list's own root map, and reconcile only the list it reports.
        for (const std::unique_ptr<ListBinding>& binding : lists) list_remote(*binding);
    }

    ycpp::Doc doc;
    ycpp::Connection local_updates;   // forward_update; let go of first in ~Impl
    bool applying_remote = false;     // Doc::apply_update is applying a peer's update: no echo
    // This replica's own history over the `model` map, and over every bound list's root map (each
    // added to its scope as the list is bound). A bound text has its own, on its TextBinding.
    std::unique_ptr<ycpp::UndoManager> app_undo;
    UndoClock clock = nullptr;        // set_undo_clock; null reads the wall clock
    void* clock_context = nullptr;
    ycpp::MapRef root_map;
    core::SenderHub<std::span<const std::byte>> updates;
    // The peers' presence, and this replica's own: an encoded update per local change.
    ycpp::Awareness awareness;
    core::SenderHub<std::span<const std::byte>> awareness_updates;
    core::SenderHub<> awareness_changed;   // any state changed, a peer's applied one too
    std::set<std::uint64_t> awareness_clients;   // ycpp holds the states; this is who has one
    bool applying_awareness = false;              // a peer's update is being applied: no echo
    bool published_awareness = false;             // set by set_awareness_state: tell the peers
    std::vector<Binding> bindings;
    // Addresses are stable: a text's observer carries its binding as its context.
    std::vector<std::unique_ptr<TextBinding>> texts;
    std::vector<std::unique_ptr<ListBinding>> lists;
    std::uint64_t next_item = 0;
    // The fields', texts' and lists' callbacks reach into this Doc: let go of them before the
    // document goes. The document is a member, so it is destroyed after this body, where all are
    // empty.
    ~Impl() {
        local_updates.disconnect();
        bindings.clear();
        texts.clear();
        lists.clear();
    }
};

Doc::Doc() : impl_(std::make_unique<Impl>()) {}
Doc::Doc(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Doc::~Doc() = default;

Doc Doc::fork() const { return Doc(std::make_unique<Impl>(impl_->doc.encode_state_as_update())); }

core::SenderHub<std::span<const std::byte>>& Doc::on_update() { return impl_->updates; }

void Doc::apply_update(std::span<const std::byte> update) {
    if (update.empty()) return;
    impl_->applying_remote = true;
    const bool applied = impl_->doc.apply_update(as_ycpp(update)).has_value();
    impl_->applying_remote = false;
    if (!applied) return;
    impl_->reconcile();
}

// An undo is one local transaction, so the peers receive it like any other edit; what it changed
// reaches the fields and lists the way an applied update does.
bool Doc::undo() {
    if (!impl_->app_undo->undo()) return false;
    impl_->reconcile();
    return true;
}

bool Doc::redo() {
    if (!impl_->app_undo->redo()) return false;
    impl_->reconcile();
    return true;
}

bool Doc::can_undo() const { return impl_->app_undo->can_undo(); }
bool Doc::can_redo() const { return impl_->app_undo->can_redo(); }

void Doc::stop_capturing() {
    impl_->app_undo->stop_capturing();
    for (const std::unique_ptr<Impl::TextBinding>& binding : impl_->texts) binding->undo->stop_capturing();
}

// The managers read the clock through Impl, so this reaches those built before it and after.
void Doc::set_undo_clock(UndoClock now, void* context) {
    impl_->clock = now;
    impl_->clock_context = context;
}

std::vector<std::byte> Doc::state_vector() const {
    return encoded_state_vector(impl_->doc);
}

std::vector<std::byte> Doc::encode_since(std::span<const std::byte> peer_state) const {
    return encoded_since(impl_->doc, peer_state);
}

std::string Doc::to_json() const { return impl_->root_map.to_json(); }

std::uint64_t Doc::client_id() const { return impl_->doc.client_id(); }

void Doc::set_awareness_state(std::string_view json) {
    if (json.empty() || json == "null") {
        impl_->published_awareness = false;
        impl_->awareness.set_local_state(ycpp::Any{}, now_ms());
        return;
    }
    const std::expected<ycpp::Any, ycpp::Error> state = ycpp::parse_json(json);
    if (!state) return;   // not a state this codec carries: the last one stands
    impl_->published_awareness = true;
    impl_->awareness.set_local_state(*state, now_ms());
}

std::optional<std::string> Doc::awareness_state(std::uint64_t client) const {
    const ycpp::Any* state = impl_->awareness.state_of(client);
    if (state == nullptr) return std::nullopt;
    return ycpp::to_json(*state);
}

std::vector<std::uint64_t> Doc::awareness_clients() const {
    return {impl_->awareness_clients.begin(), impl_->awareness_clients.end()};
}

std::vector<std::byte> Doc::encode_awareness() const {
    if (!impl_->published_awareness) return {};
    const std::uint64_t self = client_id();
    const auto encoded = impl_->awareness.encode_update(std::span<const std::uint64_t>(&self, 1));
    if (!encoded) return {};
    return copy_bytes(*encoded);
}

void Doc::apply_awareness(std::span<const std::byte> update) {
    if (update.empty()) return;
    impl_->applying_awareness = true;
    static_cast<void>(impl_->awareness.apply_update(as_ycpp(update), ycpp::Any{}, now_ms()));
    impl_->applying_awareness = false;
}

core::SenderHub<std::span<const std::byte>>& Doc::on_awareness() { return impl_->awareness_updates; }

void Doc::forget_awareness(std::span<const std::uint64_t> clients) {
    impl_->awareness.remove_states(clients, ycpp::Any{}, now_ms());
}

core::SenderHub<>& Doc::on_awareness_changed() { return impl_->awareness_changed; }

std::vector<std::uint64_t> Doc::check_awareness(std::uint64_t now) {
    const auto outdated = impl_->awareness.check_outdated(now);
    return {outdated.begin(), outdated.end()};
}

std::optional<std::string> Doc::sticky_position(std::string_view key, std::size_t byte) const {
    const Impl::TextBinding* binding = impl_->binding_for(key);
    if (binding == nullptr || binding->document == nullptr) return std::nullopt;
    const std::string text = binding->document->text();
    const std::optional<ycpp::RelativePosition> position =
        binding->text.sticky_index(utf16::units(text, byte));
    if (!position.has_value()) return std::nullopt;
    return ycpp::relative_position_to_json(*position);
}

std::optional<std::size_t> Doc::resolved_offset(std::string_view key,
                                                std::string_view position_json) const {
    const Impl::TextBinding* binding = impl_->binding_for(key);
    if (binding == nullptr || binding->document == nullptr) return std::nullopt;
    const std::optional<ycpp::RelativePosition> position =
        ycpp::relative_position_from_json(position_json);
    if (!position.has_value()) return std::nullopt;
    const std::optional<ycpp::AbsolutePosition> absolute = impl_->doc.absolute_position(*position);
    if (!absolute.has_value() || absolute->parent.has_value() ||
        std::string_view(absolute->name) != key)
        return std::nullopt;
    const std::string text = binding->document->text();
    return utf16::byte_at(text, 0, absolute->index);
}

// Binding never writes: the Document takes what the shared text holds, with no local edit to send
// — its starting content is an edit made after binding, by one peer.
void Doc::bind_text(std::string_view key, prism::text::Document& document) {
    bind_shared_text(key, document, false);
}

// The rich binding: the same text, and its formatting read from the same runs, so a page y-quill
// wrote shows as it is and a Document's styles reach it.
void Doc::bind_rich_text(std::string_view key, prism::text::Document& document) {
    bind_shared_text(key, document, true);
}

void Doc::bind_shared_text(std::string_view key, prism::text::Document& document, bool rich) {
    auto binding = std::make_unique<Impl::TextBinding>();
    binding->owner = impl_.get();
    binding->key = std::string(key);
    binding->text = impl_->doc.text(binding->key);
    binding->shadow = binding->text.to_string();
    binding->document = &document;
    binding->rich = rich;
    // The history the Document undoes through: this text's own, so Ctrl+Z takes back this replica's
    // writing and a peer's delta leaves the stack alone. Installed before the Document takes the
    // shared text, so that reset is not a step.
    binding->undo = impl_->undo_manager(binding->key);
    ycpp::UndoManager* undo = binding->undo.get();
    document.set_history(prism::text::History{
        .undo = [undo] { return undo->undo(); },
        .redo = [undo] { return undo->redo(); },
        .can_undo = [undo] { return undo->can_undo(); },
        .can_redo = [undo] { return undo->can_redo(); },
        .break_group = [undo] { undo->stop_capturing(); },
    });
    if (rich) {
        document.reset(prism::text::Document{rich_detail::blocks_in(binding->text.runs())});
        binding->shadow = document.text();
    } else {
        document.reset(prism::text::Document{binding->shadow});
    }
    // The token below is owned by the lambda watching the Document, and held weakly by the binding:
    // a Doc outliving its Document stops touching it, and never calls into it again.
    auto alive = std::make_shared<const bool>(true);
    binding->alive = alive;
    Impl::TextBinding* raw = binding.get();
    binding->changed = document.on_change().connect(
        [raw, keep_alive = std::move(alive)](const prism::text::Change&) {
            raw->owner->text_local(*raw);
            static_cast<void>(keep_alive);   // owned here, so the token dies with the Document
        });
    binding->observer = binding->text.observe(
        [](void* context, std::span<const ycpp::Any> delta) {
            auto* self = static_cast<Impl::TextBinding*>(context);
            self->owner->text_remote(*self, delta);
        },
        raw);
    impl_->texts.push_back(std::move(binding));
}

std::string Doc::text(std::string_view key) const { return impl_->doc.text(key).to_string(); }

prism::text::Document* Doc::bound_text(std::string_view key) const {
    const auto* binding = impl_->binding_for(key);
    return binding ? binding->document : nullptr;
}

void Doc::build_review(Review& review, const Doc& fork) const {
    Review::Impl& built = *review.impl_;
    // A document of its own: the two states meet here, so neither replica is written to, and gc stays
    // off so the characters the agent removed are still there to show.
    ycpp::Doc scratch(0, false);
    const auto absorb = [&scratch](const ycpp::Doc& from) {
        static_cast<void>(scratch.apply_update(from.encode_state_as_update()));
    };
    absorb(impl_->doc);
    absorb(fork.impl_->doc);

    const ycpp::Snapshot before = impl_->doc.snapshot();
    ycpp::TextRef text = scratch.text(built.key);
    const std::vector<ycpp::TextRun> merged = text.runs(nullptr, &before);
    const std::vector<ycpp::TextRun> original = text.runs(&before, nullptr);

    review_detail::Built next = review_detail::build(merged, original, built.settled);
    built.document = std::move(next.document);
    built.changes = std::move(next.changes);
    built.ids = std::move(next.ids);
    built.pieces = std::move(next.pieces);
}

Doc::Map Doc::map(std::string_view key) { return Map(*this, std::string(key)); }

Doc::Map Doc::Map::map(std::string_view key) const { return Map(*owner_, join_key(path_, key)); }

void Doc::bind_value(std::string_view map_path, std::string_view key, Value initial,
                     std::function<bool(const Value&)> write, core::Connection changed) {
    // A nested struct's fields are keys of the root map with a dotted name: creating a nested map
    // lazily loses an edit when two replicas each create one for the same key.
    const std::string name = join_key(map_path, key);
    // Binding never writes: a key the map holds replaces the field's value, an absent one leaves the
    // field as the code set it, so a joining peer cannot push its defaults over a peer's values.
    if (const std::optional<Value> stored = current_value(impl_->root_map, name)) {
        write(*stored);
    }
    impl_->bindings.push_back(Binding{name, std::move(write), std::move(initial), std::move(changed)});
}

// Binding never writes, as for a field and a text: the list takes what the shared list holds, even
// when it is empty, and a starting row is an edit made after binding, by one peer.
void Doc::bind_shared_list(std::string_view root_name, list_detail::Hooks hooks,
                           std::vector<core::Connection> connections) {
    auto binding = std::make_unique<Impl::ListBinding>();
    binding->root_name = std::string(root_name);
    binding->map = impl_->doc.map(binding->root_name);
    binding->hooks = std::move(hooks);
    binding->connections = std::move(connections);
    // The list's own root map joins this replica's history, before anything is written to it.
    impl_->app_undo->add_to_scope(std::nullopt, binding->root_name);
    while (binding->hooks.size() > 0) binding->hooks.erase(binding->hooks.size() - 1);
    impl_->list_remote(*binding);
    // Last: the erase and insert above report through the list's hubs, and must find no binding yet.
    impl_->lists.push_back(std::move(binding));
}

void Doc::list_inserted(std::string_view root_name, std::size_t index, list_detail::Fields fields) {
    if (Impl::ListBinding* binding = impl_->list_binding(root_name))
        impl_->list_inserted(*binding, index, std::move(fields));
}

void Doc::list_removed(std::string_view root_name, std::size_t index) {
    if (Impl::ListBinding* binding = impl_->list_binding(root_name))
        impl_->list_removed(*binding, index);
}

void Doc::list_updated(std::string_view root_name, std::size_t index, list_detail::Fields fields) {
    if (Impl::ListBinding* binding = impl_->list_binding(root_name))
        impl_->list_updated(*binding, index, std::move(fields));
}

void Doc::list_moved(std::string_view root_name, std::size_t from, std::size_t to) {
    if (Impl::ListBinding* binding = impl_->list_binding(root_name))
        impl_->list_moved(*binding, from, to);
}

void Doc::field_changed(std::string_view map_path, std::string_view key, const Value& value) {
    const std::string name = join_key(map_path, key);
    if (const std::optional<Value> stored = current_value(impl_->root_map, name)) {
        // Already there: a remote update that just landed in the field, or its deferred emit after
        // the transaction that carried it. Nothing to write, and nothing to send back.
        if (value_detail::same_value(*stored, value)) return;
    } else {
        // No key, and the field back at the code's value: what every peer shows for an absent key
        // (a first write undone here or by a peer). Writing it would be an edit nobody made.
        const auto bound = std::ranges::find(impl_->bindings, name, &Binding::key);
        if (bound != impl_->bindings.end() && value_detail::same_value(bound->initial, value)) return;
    }
    // The write's transaction reaches the peers through the update observer (Impl::forward_update).
    static_cast<void>(write_value(impl_->root_map, name, value));
}

} // namespace prism::crdt
