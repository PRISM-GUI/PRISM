#include <prism/crdt/doc.hpp>

#include <prism/core/utf8.hpp>
#include <prism/text/document.hpp>

#include "fractional_index.hpp"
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
#include <utility>
#include <vector>

#include <ycpp/awareness.hpp>
#include <ycpp/doc.hpp>
#include <ycpp/json.hpp>
#include <ycpp/map.hpp>
#include <ycpp/relative_position.hpp>
#include <ycpp/text.hpp>

namespace prism::crdt {

namespace {

// One field bound to one key of the root map (a nested struct's key is dotted: "in.on"): how to
// write a value into it, and the connection that carries its edits the other way.
struct Binding {
    std::string key;
    std::function<bool(const Value&)> write;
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
void collect_list_entry(void* context, std::string_view key, const ycpp::Any& value) {
    auto* entries = static_cast<std::vector<ListEntry>*>(context);
    if (value.kind() != ycpp::AnyKind::map) return;
    const ycpp::AnyMap& item = value.as_map();
    const ycpp::Any* order = nullptr;
    for (const auto& [name, field] : item.entries)
        if (std::string_view(name) == "o") order = &field;
    if (order == nullptr || order->kind() != ycpp::AnyKind::string) return;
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

} // namespace

struct Doc::Impl {
    Impl() : doc(next_client_id()), root_map(doc.map("model")), awareness(doc.client_id(), now_ms()) {
        awareness_clients.insert(doc.client_id());
        awareness.observe(&Impl::awareness_event, this);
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
    // writes, which must not come back as a local edit to send.
    struct TextBinding {
        ~TextBinding() { observer.disconnect(); }

        Impl* owner = nullptr;
        std::string key;
        ycpp::TextRef text;
        std::string shadow;
        prism::text::Document* document = nullptr;   // qualified: `text` names the member above
        std::weak_ptr<const bool> alive;   // the Document's on_change handler owns the token
        core::Connection changed;
        ycpp::Connection observer;
        bool busy = false;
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
        const std::vector<std::byte> before = encoded_state_vector(doc);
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
        const std::vector<std::byte> update = encoded_since(doc, before);
        if (!update.empty()) updates.emit(std::span<const std::byte>(update));
    }

    // A peer's transaction, as its delta: retain moves over the shadow, delete and insert change
    // it where the cursor stands. One byte cursor suffices, because each part is applied to the
    // text as it has become: an insert advances it past what it inserted.
    // simplify: one replace_from_peer per part, each dropping the Document's undo history again;
    // upgrade: sticky positions (ycpp) and one splice for the whole delta.
    void text_remote(TextBinding& b, std::span<const ycpp::Any> delta) {
        if (b.busy) return;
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

    // A list bound to one shared root map: the hooks that move items on the list side, the item ids
    // in list order (so a moved item keeps its identity), and the hubs' connections. `applying`
    // marks our own writes, which must not come back as a local edit to send.
    struct ListBinding {
        std::string root_name;
        ycpp::MapRef map;
        list_detail::Hooks hooks;
        std::vector<std::string> ids;
        std::vector<core::Connection> connections;
        bool applying = false;
    };

    // An item id: unique per replica (Yjs client id) and per item, so two peers inserting at one
    // place never pick the same one.
    std::string new_item_id() {
        return std::to_string(doc.client_id()) + ':' + std::to_string(next_item++);
    }

    // A local list operation, as the list's hubs report it: settle the whole list against the shared
    // map. Each item keeps its identity where it can be recognised, by its own id while it still
    // holds that row, else by its content (a move changes an item's place without changing the
    // item), else by the row that sat at its index and changed value in place (a set).
    void list_local(ListBinding& b) {
        if (b.applying) return;
        const std::size_t count = b.hooks.size();
        const std::vector<ListEntry> shared = list_entries(b.map);
        std::unordered_map<std::string_view, std::size_t> by_id;
        for (std::size_t i = 0; i < shared.size(); ++i) by_id.emplace(shared[i].id, i);

        struct Row {
            std::string id;
            list_detail::Fields fields;
            std::optional<std::size_t> entry;
        };
        std::vector<Row> rows;
        rows.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            Row row;
            if (i < b.ids.size()) row.id = b.ids[i];
            row.fields = b.hooks.encode(i);
            rows.push_back(std::move(row));
        }
        std::vector<bool> taken(shared.size(), false);

        for (Row& row : rows) {
            if (row.id.empty()) continue;
            const auto found = by_id.find(row.id);
            if (found == by_id.end() || taken[found->second]) continue;
            if (!same_fields(row.fields, shared[found->second].fields)) continue;
            row.entry = found->second;
            taken[found->second] = true;
        }
        for (Row& row : rows) {
            if (row.entry) continue;
            for (std::size_t e = 0; e < shared.size(); ++e) {
                if (taken[e] || !same_fields(row.fields, shared[e].fields)) continue;
                row.entry = e;
                taken[e] = true;
                break;
            }
        }
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].entry || i >= b.ids.size()) continue;
            const auto found = by_id.find(b.ids[i]);
            if (found == by_id.end() || taken[found->second]) continue;
            rows[i].entry = found->second;
            taken[found->second] = true;
        }

        std::vector<std::string> ids;
        ids.reserve(count);
        for (const Row& row : rows) ids.push_back(row.entry ? shared[*row.entry].id : new_item_id());

        std::vector<std::size_t> kept;
        for (const Row& row : rows)
            if (row.entry) kept.push_back(*row.entry);
        // The local order is the shared one when every row kept its entry and those entries already
        // come in list order; otherwise a move changed the order and some keys must be rewritten.
        const bool ordered = kept.size() == count && std::ranges::is_sorted(kept);

        std::vector<std::string> keys(count);
        if (ordered) {
            for (std::size_t i = 0; i < count; ++i) keys[i] = shared[kept[i]].order;
        } else {
            // Keep the shared key of every row that still comes after its predecessor, so a move
            // rewrites only what it has to, then give the others a key between their neighbours.
            std::optional<std::string> last_key;
            for (std::size_t i = 0; i < count; ++i) {
                if (!rows[i].entry) continue;
                const std::string& key = shared[*rows[i].entry].order;
                if (last_key && key <= *last_key) continue;
                keys[i] = key;
                last_key = key;
            }
            std::optional<std::string> before;
            for (std::size_t i = 0; i < count; ++i) {
                if (!keys[i].empty()) {
                    before = keys[i];
                    continue;
                }
                std::optional<std::string_view> after;
                for (std::size_t j = i + 1; j < count; ++j)
                    if (!keys[j].empty()) {
                        after = keys[j];
                        break;
                    }
                keys[i] = between(before ? std::string_view(*before) : std::string_view{},
                                  after ? *after : std::string_view{});
                before = keys[i];
            }
        }

        const std::vector<std::byte> before = encoded_state_vector(doc);
        bool wrote = false;
        {
            ycpp::Doc::TransactionGuard one_update = doc.transact();
            for (std::size_t e = 0; e < shared.size(); ++e)
                if (!taken[e]) wrote = b.map.erase(shared[e].id) || wrote;
            for (std::size_t i = 0; i < count; ++i) {
                ycpp::MapRef item = b.map.map(ids[i]);
                const Value order = keys[i];
                const std::optional<Value> stored_order = current_value(item, "o");
                if (!stored_order || !value_detail::same_value(*stored_order, order))
                    wrote = write_value(item, "o", order) || wrote;
                for (const auto& [name, value] : rows[i].fields) {
                    const std::optional<Value> stored = current_value(item, name);
                    if (stored && value_detail::same_value(*stored, value)) continue;
                    wrote = write_value(item, name, value) || wrote;
                }
            }
        }
        b.ids = std::move(ids);
        // simplify: the whole list and its map are compared on every local edit, O(rows), and a move
        // reports every slot it passed (List::move), so moving n rows costs O(n²); upgrade: use the
        // index the hub reported and write only that slot.
        if (!wrote) return;
        const std::vector<std::byte> update = encoded_since(doc, before);
        if (!update.empty()) updates.emit(std::span<const std::byte>(update));
    }

    // A peer's change: make the list the shared order with the fewest operations (`set` for a
    // changed value, `move` for a changed place), so views follow one sequence and never see a
    // rebuild.
    void list_remote(ListBinding& b) {
        if (b.applying) return;
        const std::vector<ListEntry> shared = list_entries(b.map);
        std::unordered_map<std::string_view, std::size_t> position;
        for (std::size_t i = 0; i < shared.size(); ++i) position.emplace(shared[i].id, i);
        b.applying = true;
        for (std::size_t i = b.ids.size(); i-- > 0;) {
            if (position.contains(b.ids[i])) continue;
            b.hooks.erase(i);
            b.ids.erase(b.ids.begin() + static_cast<std::ptrdiff_t>(i));
        }
        std::size_t at = 0;
        for (const ListEntry& entry : shared) {
            const auto found = std::ranges::find(b.ids, entry.id);
            if (found == b.ids.end()) {
                if (!b.hooks.insert(at, entry.fields)) continue;
                b.ids.insert(b.ids.begin() + static_cast<std::ptrdiff_t>(at), entry.id);
                ++at;
                continue;
            }
            const std::size_t from = static_cast<std::size_t>(found - b.ids.begin());
            if (from != at) {
                b.hooks.move(from, at);
                std::string id = std::move(b.ids[from]);
                b.ids.erase(b.ids.begin() + static_cast<std::ptrdiff_t>(from));
                b.ids.insert(b.ids.begin() + static_cast<std::ptrdiff_t>(at), std::move(id));
            }
            if (!same_fields(b.hooks.encode(at), entry.fields)) b.hooks.replace(at, entry.fields);
            ++at;
        }
        b.applying = false;
    }

    ycpp::Doc doc;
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
        bindings.clear();
        texts.clear();
        lists.clear();
    }
};

Doc::Doc() : impl_(std::make_unique<Impl>()) {}
Doc::~Doc() = default;

core::SenderHub<std::span<const std::byte>>& Doc::on_update() { return impl_->updates; }

void Doc::apply_update(std::span<const std::byte> update) {
    if (update.empty()) return;
    if (!impl_->doc.apply_update(as_ycpp(update)).has_value()) return;
    // Every field takes what the map now holds. A value of the wrong type, or a field that is gone,
    // is simply skipped: write() says so.
    // simplify: every bound key is reread on every update; upgrade: observe the root map, and
    // reconcile only the keys it reports.
    for (Binding& binding : impl_->bindings) {
        const std::optional<Value> stored = current_value(impl_->root_map, binding.key);
        if (stored.has_value()) binding.write(*stored);
    }
    // simplify: every bound list is reconciled on every applied update; upgrade: observe the list's
    // own root map, and reconcile only the list it reports.
    for (const std::unique_ptr<Impl::ListBinding>& binding : impl_->lists) impl_->list_remote(*binding);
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
    auto binding = std::make_unique<Impl::TextBinding>();
    binding->owner = impl_.get();
    binding->key = std::string(key);
    binding->text = impl_->doc.text(binding->key);
    binding->shadow = binding->text.to_string();
    binding->document = &document;
    document.reset(prism::text::Document{binding->shadow});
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

Doc::Map Doc::map(std::string_view key) { return Map(*this, std::string(key)); }

Doc::Map Doc::Map::map(std::string_view key) const { return Map(*owner_, join_key(path_, key)); }

void Doc::bind_value(std::string_view map_path, std::string_view key,
                     std::function<bool(const Value&)> write, core::Connection changed) {
    // A nested struct's fields are keys of the root map with a dotted name: creating a nested map
    // lazily loses an edit when two replicas each create one for the same key.
    const std::string name = join_key(map_path, key);
    // Binding never writes: a key the map holds replaces the field's value, an absent one leaves the
    // field as the code set it, so a joining peer cannot push its defaults over a peer's values.
    if (const std::optional<Value> stored = current_value(impl_->root_map, name)) {
        write(*stored);
    }
    impl_->bindings.push_back(Binding{name, std::move(write), std::move(changed)});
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
    while (binding->hooks.size() > 0) binding->hooks.erase(binding->hooks.size() - 1);
    impl_->list_remote(*binding);
    // Last: the erase and insert above report through the list's hubs, and must find no binding yet.
    impl_->lists.push_back(std::move(binding));
}

void Doc::list_changed(std::string_view root_name) {
    for (const std::unique_ptr<Impl::ListBinding>& binding : impl_->lists) {
        if (std::string_view(binding->root_name) != root_name) continue;
        impl_->list_local(*binding);
    }
}

void Doc::field_changed(std::string_view map_path, std::string_view key, const Value& value) {
    const std::string name = join_key(map_path, key);
    if (const std::optional<Value> stored = current_value(impl_->root_map, name)) {
        // Already there: a remote update that just landed in the field, or its deferred emit after
        // the transaction that carried it. Nothing to write, and nothing to send back.
        if (value_detail::same_value(*stored, value)) return;
    }
    // simplify: a local set encodes the whole diff against a state vector taken just before the
    // write, which walks the document; upgrade: a transaction origin and an update observer, and
    // emit what it reports for a local origin only.
    const std::vector<std::byte> before = encoded_state_vector(impl_->doc);
    if (!write_value(impl_->root_map, name, value)) return;
    const std::vector<std::byte> update = encoded_since(impl_->doc, before);
    if (!update.empty()) impl_->updates.emit(std::span<const std::byte>(update));
}

} // namespace prism::crdt
