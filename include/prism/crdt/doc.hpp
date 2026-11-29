#pragma once

#include <prism/core/connection.hpp>
#include <prism/core/enum_names.hpp>
#include <prism/core/field.hpp>
#include <prism/crdt/list.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace prism::text {
class Document;   // bind_text: the Document type, kept out of this header (ycpp stays in src/crdt/)
}

namespace prism::crdt {

class Presence;   // the carets of the peers editing one bound text
class Review;     // what an agent changed in a fork, laid over the original (review.hpp)

// What one shared key holds: the scalars a Yjs map carries, in the shape a peer in another
// language reads back. bind() converts to and from T, so ycpp stays in src/crdt/.
using Value = std::variant<std::monostate, std::int64_t, double, bool, std::string>;

namespace value_detail {

// A double holds integers exactly up to this magnitude. A wider one travels as decimal text,
// because a peer sees Yjs numbers as IEEE 754 doubles (a JS Number).
inline constexpr std::int64_t largest_exact_integer = std::int64_t{1} << 53;

template <typename T>
concept shared_scalar = std::integral<T> || std::floating_point<T> ||
                        std::same_as<T, std::string> || std::is_scoped_enum_v<T>;

// A widget shares one member: a slider's number, a dropdown's choice. Everything else it carries
// (a range, a caption, the option names) is drawn locally and never enters the document.
template <typename T>
concept shared_through_value = requires(const T& t) {
    requires shared_scalar<std::remove_cvref_t<decltype((t.value))>>;
};

// A whole number a double holds exactly travels as a Yjs number, which a JS peer reads as a plain
// Number. A wider one travels as decimal text: every peer sees a Yjs number as an IEEE 754 double
// and would round it.
inline Value integral_value(std::int64_t value) {
    if (value > largest_exact_integer || value < -largest_exact_integer)
        return std::to_string(value);
    return static_cast<double>(value);
}

inline Value integral_value(std::uint64_t value) {
    if (value > static_cast<std::uint64_t>(largest_exact_integer)) return std::to_string(value);
    return static_cast<double>(value);
}

template <typename T>
bool parse_integer(std::string_view text, T& out) {
    const char* const first = text.data();
    const char* const last = first + text.size();
    if constexpr (std::is_signed_v<T>) {
        std::int64_t parsed{};
        const auto [end, error] = std::from_chars(first, last, parsed);
        if (error != std::errc{} || end != last || !std::in_range<T>(parsed)) return false;
        out = static_cast<T>(parsed);
    } else {
        std::uint64_t parsed{};
        const auto [end, error] = std::from_chars(first, last, parsed);
        if (error != std::errc{} || end != last || !std::in_range<T>(parsed)) return false;
        out = static_cast<T>(parsed);
    }
    return true;
}

// An enum travels as its enumerator name, so a peer that does not share the C++ numbering still
// reads the same value. The name is matched against the type's own enumerators, which is what
// core's enum helpers give whether or not the build has reflection.
template <typename T>
bool enum_from_name(std::string_view name, T& out) {
    for (std::size_t i = 0; i < core::enum_count<T>(); ++i) {
        if (core::enum_label<T>(i) != name) continue;
        out = core::enum_from_index<T>(i);
        return true;
    }
    return false;
}

// A field value on its way to a Doc. The order matters: bool is an integer, and every case a map
// key can hold must be matched before the numeric ones.
template <typename T>
Value to_value(const T& value) {
    if constexpr (std::is_scoped_enum_v<T>) {
        return core::enum_label<T>(core::enum_index(value));
    } else if constexpr (std::same_as<T, std::string>) {
        return value;
    } else if constexpr (std::same_as<T, bool>) {
        return value;
    } else if constexpr (std::floating_point<T>) {
        return static_cast<double>(value);
    } else if constexpr (std::integral<T>) {
        if constexpr (std::is_signed_v<T>)
            return integral_value(static_cast<std::int64_t>(value));
        else
            return integral_value(static_cast<std::uint64_t>(value));
    } else {
        static_assert(shared_scalar<T>,
                      "a crdt field holds an integer, a floating point number, a bool, a "
                      "std::string or a scoped enum, and nothing else");
        return std::monostate{};
    }
}

// Reads value into out, or returns false and leaves out alone when the types disagree: a peer can
// write anything into a key, and an unknown enum name is as wrong as a string in a number.
template <typename T>
bool from_value(const Value& value, T& out) {
    if constexpr (std::is_scoped_enum_v<T>) {
        const auto* name = std::get_if<std::string>(&value);
        return name && enum_from_name(*name, out);
    } else if constexpr (std::same_as<T, std::string>) {
        const auto* text = std::get_if<std::string>(&value);
        if (!text) return false;
        out = *text;
        return true;
    } else if constexpr (std::same_as<T, bool>) {
        const auto* flag = std::get_if<bool>(&value);
        if (!flag) return false;
        out = *flag;
        return true;
    } else if constexpr (std::floating_point<T>) {
        if (const auto* number = std::get_if<double>(&value)) {
            out = static_cast<T>(*number);
            return true;
        }
        // A peer that stores whole numbers sends an integer where a double field is expected.
        if (const auto* integer = std::get_if<std::int64_t>(&value)) {
            out = static_cast<T>(*integer);
            return true;
        }
        return false;
    } else if constexpr (std::integral<T>) {
        // A Yjs number is a double: an exact whole one converts back, 2.5 and 1e300 do not.
        if (const auto* number = std::get_if<double>(&value)) {
            const double whole = std::trunc(*number);
            if (whole != *number || whole < -static_cast<double>(largest_exact_integer) ||
                whole > static_cast<double>(largest_exact_integer))
                return false;
            const auto rounded = static_cast<std::int64_t>(whole);
            if (!std::in_range<T>(rounded)) return false;
            out = static_cast<T>(rounded);
            return true;
        }
        // A wide integer comes as decimal text, and a peer that is not a JS one may send a long.
        if (const auto* integer = std::get_if<std::int64_t>(&value)) {
            if (!std::in_range<T>(*integer)) return false;
            out = static_cast<T>(*integer);
            return true;
        }
        if (const auto* text = std::get_if<std::string>(&value)) return parse_integer(*text, out);
        return false;
    } else {
        static_assert(shared_scalar<T>,
                      "a crdt field holds an integer, a floating point number, a bool, a "
                      "std::string or a scoped enum, and nothing else");
        return false;
    }
}

// What a T contributes to the map: the value itself, or the member a widget shares.
template <typename T>
Value to_shared_value(const T& value) {
    if constexpr (shared_through_value<T>) return to_value(value.value);
    else return to_value(value);
}

template <typename T>
bool from_shared_value(const Value& value, T& out) {
    if constexpr (shared_through_value<T>) return from_value(value, out.value);
    else return from_value(value, out);
}

// Two values for one key. A whole number reads back as a long or as a Yjs number depending on how
// the peer encoded it, so numbers compare numerically and everything else exactly.
inline bool same_value(const Value& lhs, const Value& rhs) {
    const auto* left_integer = std::get_if<std::int64_t>(&lhs);
    const auto* left_number = std::get_if<double>(&lhs);
    const auto* right_integer = std::get_if<std::int64_t>(&rhs);
    const auto* right_number = std::get_if<double>(&rhs);
    if (left_integer && right_integer) return *left_integer == *right_integer;
    if (left_number && right_number) return *left_number == *right_number;
    if (left_integer && right_number) return static_cast<double>(*left_integer) == *right_number;
    if (left_number && right_integer) return *left_number == static_cast<double>(*right_integer);
    return lhs == rhs;
}

// The key a field is bound to, with the token that says the field is still there. The field's own
// hub holds this, so the token dies with the field; the Doc keeps the weak side.
struct Tracked_key {
    std::string map_path;
    std::string key;
    std::shared_ptr<const bool> alive;
};

} // namespace value_detail

// A list item as the shared map holds it: one "v" for a shared scalar, one entry per crdt::Field
// member for a struct (dotted under a nested struct, as Doc::map does for fields). This is the
// templated half of the list binding; the non-template half in src/crdt/doc.cpp speaks ycpp and
// never names T.
namespace list_detail {

using Fields = std::vector<std::pair<std::string, Value>>;

#if __cpp_impl_reflection

inline std::string member_name(std::string_view prefix, std::string_view name) {
    if (prefix.empty()) return std::string(name);
    return std::string(prefix) + '.' + std::string(name);
}

template <typename T>
void encode_members(const T& item, std::string_view prefix, Fields& out) {
    static constexpr auto members = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unchecked()));
    template for (constexpr auto m : members) {
        using M = std::remove_cvref_t<typename[:std::meta::type_of(m):]>;
        const std::string name = member_name(prefix, std::meta::identifier_of(m));
        if constexpr (is_crdt_field_v<M>) {
            out.emplace_back(name, value_detail::to_shared_value(item.[:m:].get()));
        } else if constexpr (std::is_class_v<M> && reflect_detail::has_crdt_fields<M>()) {
            encode_members(item.[:m:], name, out);
        }
    }
}

// Only the fields a peer sent: one absent, or of another type, leaves the member at its default.
template <typename T>
void decode_members(T& item, const Fields& fields, std::string_view prefix) {
    static constexpr auto members = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unchecked()));
    template for (constexpr auto m : members) {
        using M = std::remove_cvref_t<typename[:std::meta::type_of(m):]>;
        const std::string name = member_name(prefix, std::meta::identifier_of(m));
        if constexpr (is_crdt_field_v<M>) {
            const auto found = std::ranges::find_if(fields, [&name](const auto& field) {
                return field.first == name;
            });
            if (found != fields.end()) {
                auto next = item.[:m:].get();
                if (value_detail::from_shared_value(found->second, next)) {
                    item.[:m:].set(std::move(next));
                }
            }
        } else if constexpr (std::is_class_v<M> && reflect_detail::has_crdt_fields<M>()) {
            decode_members(item.[:m:], fields, name);
        }
    }
}

#endif // __cpp_impl_reflection

template <typename T>
inline constexpr bool shared_item_v =
    value_detail::shared_scalar<T> || value_detail::shared_through_value<T>;

// The manual tier of a struct row, for a build without reflection (the browser's): the struct names
// its shared fields itself, as a model without reflection writes its view() by hand.
//
//   struct Marker {
//       crdt::Field<std::string> name;
//       crdt::Field<double> position;
//       void share(auto&& field) { field("name", name); field("position", position); }
//   };
//
// share() wins over reflection when both are there: it is what the struct says.
struct field_probe {
    template <typename U>
    void operator()(std::string_view, core::Field<U>&) const {}
};

template <typename T>
concept shares_fields = requires(T& item) { item.share(field_probe{}); };

template <typename T>
Fields encode_item(const T& item) {
    if constexpr (shared_item_v<T>) {
        return {{"v", value_detail::to_shared_value(item)}};
    } else if constexpr (shares_fields<T>) {
        Fields fields;
        // share() is not const, as decode_item writes through it; this visitor only reads.
        const_cast<T&>(item).share([&fields](std::string_view name, const auto& field) {
            fields.emplace_back(std::string(name), value_detail::to_shared_value(field.get()));
        });
        return fields;
    } else {
#if __cpp_impl_reflection
        static_assert(reflect_detail::has_crdt_fields<T>(),
                      "a crdt list item is a shared scalar or a struct with crdt::Field members");
        Fields fields;
        encode_members(item, {}, fields);
        return fields;
#else
        static_assert(shared_item_v<T>,
                      "without reflection a crdt list item is a shared scalar, or a struct that "
                      "names its fields with share() (see shares_fields)");
        return {};
#endif
    }
}

// The item those fields describe. A shared scalar absent or of another type is skipped (nullopt); a
// struct always comes back, its unreadable fields left at their defaults.
template <typename T>
std::optional<T> decode_item(const Fields& fields) {
    if constexpr (shared_item_v<T>) {
        const auto found = std::ranges::find_if(fields, [](const auto& field) {
            return field.first == "v";
        });
        if (found == fields.end()) return std::nullopt;
        T item{};
        if (!value_detail::from_shared_value(found->second, item)) return std::nullopt;
        return item;
    } else if constexpr (shares_fields<T>) {
        static_assert(std::default_initializable<T>,
                      "a crdt list item struct default-constructs, so a missing field has a value");
        T item{};
        item.share([&fields](std::string_view name, auto& field) {
            const auto found = std::ranges::find_if(fields, [name](const auto& entry) {
                return entry.first == name;
            });
            if (found == fields.end()) return;
            auto next = field.get();
            if (value_detail::from_shared_value(found->second, next)) field.set(std::move(next));
        });
        return item;
    } else {
#if __cpp_impl_reflection
        static_assert(std::default_initializable<T>,
                      "a crdt list item struct default-constructs, so a missing field has a value");
        T item{};
        decode_members(item, fields, {});
        return item;
#else
        static_assert(shared_item_v<T>,
                      "without reflection a crdt list item is a shared scalar, or a struct that "
                      "names its fields with share() (see shares_fields)");
        return std::nullopt;
#endif
    }
}

// What the non-template half asks of a bound list: the header alone can name an item's type, so it
// moves items as their shared fields. `replace` sets one item, for a value the peer changed.
struct Hooks {
    std::function<std::size_t()> size;
    std::function<Fields(std::size_t)> encode;
    std::function<bool(std::size_t, const Fields&)> insert;
    std::function<bool(std::size_t, const Fields&)> replace;
    std::function<void(std::size_t)> erase;
    std::function<void(std::size_t, std::size_t)> move;
    // Expires with the list: the list's own hubs hold the token, so a Doc outliving its list stops
    // calling the hooks above.
    std::weak_ptr<const bool> alive;
};

} // namespace list_detail

// One ycpp document, and the fields bound to keys of its root map: a local edit goes out as an
// update (Yjs v1, which a JS or Python peer reads), an applied update lands in the field through
// set(), so views and Derived follow it like any other edit. Logic thread only, like every model
// value. Field<T> values are converted here; ycpp never reaches this header.
class Doc {
public:
    class Map;

    Doc();
    ~Doc();
    Doc(const Doc&) = delete;
    Doc& operator=(const Doc&) = delete;

    // A second Doc holding this one's state, for an agent to edit apart from this replica, then
    // reviewed with review() below. The state travels as an update, so the fork starts from what this
    // replica holds now; it has its own client id and nothing bound, and deleted content is kept, so
    // a review can show what the agent removed. Nothing is shared until one side's update is applied
    // to the other.
    [[nodiscard]] Doc fork() const;

    // Binds field to key of the root map. Binding never writes: a key the map already holds wins
    // over the field's value, and an absent one leaves the field alone. The defaults come from the
    // code, so every peer starts from the same ones and nobody pushes a default over a value. What
    // travels is a real local edit. Takes a crdt::Field too: it is-a core::Field, and binding does
    // not care which. A widget-typed field (a slider, a dropdown) shares its `.value` member; its
    // own settings stay local to this replica. The field stays at its address while bound (a model
    // struct is not moved once attached).
    template <typename T>
    void bind(std::string_view key, core::Field<T>& field) {
        bind_under({}, key, field);
    }

    // Binds list to the shared list this key names (a root Yjs map named `list:<key>`, next to the
    // `model` map), so each follows the other. Binding never writes: the list takes what the shared
    // list holds, even when it is empty. Every list operation travels -- insert, erase, set, move,
    // clear, replace_all -- and a peer's are merged, so an item inserted at the same place on two
    // peers keeps both. An item is a shared scalar (what a field holds) or a struct whose
    // crdt::Field members travel per field, by reflection through bind(doc, model); without
    // reflection, bind scalar lists by hand. The list stays at its address while bound, as a bound
    // field does: a move would carry the binding's callbacks to the new object while the binding
    // writes to the old one.
    template <typename T>
    void bind_list(std::string_view key, List<T>& list) {
        bind_list_under({}, key, list);
    }

    // A prefix for the keys of a nested struct: binding "on" under map("in") binds "in.on" in the
    // root map. A dotted key, not a nested map: two replicas creating the same nested map each
    // would keep only one of them, and the other's edits with it.
    Map map(std::string_view key);

    // Binds document to the shared text this key names (a root Yjs text, next to the `model` map),
    // so each follows the other. Binding never writes: the document takes what the shared text
    // holds, even when it is empty. A local edit goes out as one delete and one insert; a peer's
    // edit lands in the Document with no undo step, and leaves its history alone, because that
    // history is the shared text's own (see set_history on text::Document). A Document destroyed
    // before its Doc is let go of, like a field (the `alive` token of bind_under). The Document
    // stays at its address while bound, as a bound field or a Document an editor shows does: a
    // move would carry the binding's callback to the new object while the binding writes to the
    // old one.
    // Qualified in full: `text` also names the member function declared just below.
    void bind_text(std::string_view key, prism::text::Document& document);

    // The same, for a rich text: the spans, block kinds and levels travel too, in the shape a
    // y-quill page writes and reads (bold, italic, code, strike and link on the characters; a
    // heading, a list item, a quote, a code block, a rule or a table row on the newline ending the
    // block). A Quill page on the same Yjs document therefore shows and edits the same formatting,
    // and two peers' formatting merges as Yjs merges it. bind_text stays plain, for a code editor or
    // a Markdown source: the two never share a key.
    void bind_rich_text(std::string_view key, prism::text::Document& document);

    // The shared text this key names, as UTF-8: what a peer in another language reads of it.
    std::string text(std::string_view key) const;

    // What `fork` changed in the shared text bound to `key` here: a read-only Document to show where
    // the editor shows the original, its added text marked inserted and its removed text marked
    // deleted, plus the changes left to accept or reject. Accepting one edits this replica's text as
    // the user would have (the peers hear of it, Ctrl+Z undoes it); rejecting one drops it, and
    // neither leaves it in the review. Built for a text bound with bind_text or bind_rich_text, and
    // rebuilt from this replica's current state on every action, so the user's own edits in the
    // meantime show as no change at all.
    [[nodiscard]] Review review(const Doc& fork, std::string_view key) const;

    // Undo this replica's own edits to the bound fields and lists: a peer's edits are neither
    // undone nor touched, and a peer's update clears nothing. Edits within the capture timeout
    // (500 ms, as Yjs) undo as one step; stop_capturing() starts a new one. A bound text keeps its
    // history in the shared text itself, reached through its Document (Ctrl+Z in an editor does):
    // this is the app-level history of everything else. Not called for: undo of a peer's edits,
    // one history shared by the peers, undo for presence.
    bool undo();
    bool redo();
    [[nodiscard]] bool can_undo() const;
    [[nodiscard]] bool can_redo() const;
    void stop_capturing();
    // Where the capture timeout reads the time from, in milliseconds: a test steps it by hand. Left
    // unset, the wall clock.
    using UndoClock = std::uint64_t (*)(void* context);
    void set_undo_clock(UndoClock now, void* context = nullptr);

    // A local edit, encoded: what to hand a peer.
    core::SenderHub<std::span<const std::byte>>& on_update();
    void apply_update(std::span<const std::byte> update);

    std::vector<std::byte> state_vector() const;
    std::vector<std::byte> encode_since(std::span<const std::byte> peer_state) const;

    // The root map as JSON: what a peer in another language sees of this document.
    std::string to_json() const;

    // Presence, in the shape the Yjs editor bindings write (y-protocols/awareness): a JSON state
    // per client, the local one under client_id(). `{"user":{"name":"A"},"cursor":{...}}`, cursor
    // null when the peer shows no caret. A field the bindings do not know travels on unchanged.
    std::uint64_t client_id() const;
    // Publishes this replica's state: the peers hear of it through on_awareness(), and a peer that
    // connects later asks for it. "null", or empty, publishes nothing about this replica.
    void set_awareness_state(std::string_view json);
    [[nodiscard]] std::optional<std::string> awareness_state(std::uint64_t client) const;
    [[nodiscard]] std::vector<std::uint64_t> awareness_clients() const;   // who is present, this one included
    // This replica's state as an update any peer applies, or empty when it publishes none.
    [[nodiscard]] std::vector<std::byte> encode_awareness() const;
    // A peer's update: applies the states it carries, and never emits on_awareness() (no echo).
    void apply_awareness(std::span<const std::byte> update);
    core::SenderHub<std::span<const std::byte>>& on_awareness();
    // Drops what these clients published, and tells the peers, whose marks then go: a transport
    // attributes to a lost peer the clients it published, and calls this.
    void forget_awareness(std::span<const std::uint64_t> clients);

private:
    // Presence: the binding's two conversions, so ycpp stays in src/crdt/. The byte offset of the
    // bound Document as the relative position JSON a Yjs editor writes, and the byte offset a
    // peer's relative position resolves to in it. Either is nullopt when the key has no binding,
    // or the position names no item of this text: a malformed or stale state shows nothing.
    friend class Presence;
    // Review: the bound Document of a key, to edit as a local edit when a change is accepted, and the
    // item ids that tell a settled change from one still to review.
    friend class Review;
    [[nodiscard]] prism::text::Document* bound_text(std::string_view key) const;
    // Review: fills `review` from this replica's state as it is now and `fork`'s, leaving the changes
    // the review already settled out. The walk that builds it never writes to either replica.
    void build_review(Review& review, const Doc& fork) const;
    [[nodiscard]] std::optional<std::string> sticky_position(std::string_view key,
                                                             std::size_t byte) const;
    [[nodiscard]] std::optional<std::size_t> resolved_offset(std::string_view key,
                                                             std::string_view position_json) const;
    // Emits when any awareness state changed, this replica's included: the marks are rebuilt.
    core::SenderHub<>& on_awareness_changed();
    // Renews the local state when half the timeout went by, and drops the peers quiet for the
    // whole of it. Returns the clients dropped.
    std::vector<std::uint64_t> check_awareness(std::uint64_t now_ms);

    // bind() for the root map (an empty prefix) and for a dotted prefix under it. The header
    // converts T to a Value and back, and hands over the connection that reports the field's own
    // edits, because a SenderHub<const T&> cannot be named without T.
    template <typename T>
    void bind_under(std::string_view map_path, std::string_view key, core::Field<T>& field) {
        static_assert(value_detail::shared_scalar<T> || value_detail::shared_through_value<T>,
                      "a crdt field holds an integer, a floating point number, a bool, a "
                      "std::string or a scoped enum, or a widget whose value is one, and nothing "
                      "else");
        // The token below is owned by the lambda watching the field, and held weakly by the lambda
        // writing to it: a Doc outliving its field stops hearing from it, and never calls into the
        // field again.
        auto alive = std::make_shared<const bool>(true);
        auto write = [&field, token = std::weak_ptr<const bool>(alive)](const Value& value) {
            if (token.expired()) return false;
            // Starts from what the field holds, so a widget keeps its own range or option names
            // and only its shared member changes.
            T next = field.get();
            if (!value_detail::from_shared_value(value, next)) return false;
            field.set(std::move(next));
            return true;
        };
        core::Connection changed = field.on_change().connect(
            [this, bound = value_detail::Tracked_key{std::string(map_path), std::string(key),
                                                     std::move(alive)}](const T& next) {
                field_changed(bound.map_path, bound.key, value_detail::to_shared_value(next));
            });
        bind_value(map_path, key, value_detail::to_shared_value(field.get()), std::move(write),
                   std::move(changed));
    }

    // bind_list() for the root map (an empty prefix) and for a list under a dotted prefix. The
    // header converts T to a Value and back, and wires the list's own hubs, because a
    // SenderHub<size_t, const T&> cannot be named without T.
    template <typename T>
    void bind_list_under(std::string_view map_path, std::string_view key, List<T>& list) {
        static_assert(value_detail::shared_scalar<T> || value_detail::shared_through_value<T> ||
                          list_detail::shares_fields<T> ||
#if __cpp_impl_reflection
                          reflect_detail::has_crdt_fields<T>()
#else
                          false
#endif
                      ,
                      "a crdt list item is a shared scalar (an integer, a floating point number, a "
                      "bool, a std::string or a scoped enum, or a widget whose value is one) or a "
                      "struct whose crdt::Field members travel per field (by reflection, or named by "
                      "a share() member: see list_detail::shares_fields)");
        std::string root = "list:";
        if (!map_path.empty()) {
            root += map_path;
            root += '.';
        }
        root += key;

        list_detail::Hooks hooks;
        hooks.size = [&list] { return list.size(); };
        hooks.encode = [&list](std::size_t index) { return list_detail::encode_item(list[index]); };
        hooks.insert = [&list](std::size_t index, const list_detail::Fields& fields) {
            auto item = list_detail::decode_item<T>(fields);
            if (!item) return false;
            list.insert(index, std::move(*item));
            return true;
        };
        hooks.replace = [&list](std::size_t index, const list_detail::Fields& fields) {
            auto item = list_detail::decode_item<T>(fields);
            if (!item) return false;
            list.set(index, std::move(*item));
            return true;
        };
        hooks.erase = [&list](std::size_t index) { list.erase(index); };
        hooks.move = [&list](std::size_t from, std::size_t to) { list.move(from, to); };

        // One lambda per hub, so each operation travels as itself: an insert writes one new entry, a
        // move re-keys one row, a set only the fields it changed. A move also reports the slots it
        // shifted as updates, which say a row changed place rather than content: `moving()` tells
        // the two apart, and the move that follows has already rewritten what it had to.
        // Each lambda owns a share of the token, so a Doc outliving its list stops writing to it.
        List<T>* bound = &list;
        auto alive = std::make_shared<const bool>(true);
        hooks.alive = alive;
        std::vector<core::Connection> connections;
        connections.push_back(list.on_insert().connect(
            [this, root, alive](std::size_t index, const T& item) {
                list_inserted(root, index, list_detail::encode_item(item));
                static_cast<void>(alive);
            }));
        connections.push_back(list.on_remove().connect(
            [this, root, alive](std::size_t index) {
                list_removed(root, index);
                static_cast<void>(alive);
            }));
        connections.push_back(list.on_update().connect(
            [this, root, alive, bound](std::size_t index, const T& item) {
                if (!bound->moving()) list_updated(root, index, list_detail::encode_item(item));
                static_cast<void>(alive);
            }));
        connections.push_back(list.on_move().connect(
            [this, root, alive](std::size_t from, std::size_t to) {
                list_moved(root, from, to);
                static_cast<void>(alive);
            }));
        bind_shared_list(root, std::move(hooks), std::move(connections));
    }

    // The non-template half of the list binding, as bind_value is for a field: each of the list's
    // hubs reports one operation, and this writes just that one row into the shared map named
    // root_name. A name this replica does not bind (a list whose hubs report while it is being
    // bound) reaches no binding, and writes nothing.
    void bind_shared_list(std::string_view root_name, list_detail::Hooks hooks,
                          std::vector<core::Connection> connections);

    // What bind_text and bind_rich_text share: one binding of one shared text, differing in whether
    // its spans and block kinds travel with the characters.
    void bind_shared_text(std::string_view key, prism::text::Document& document, bool rich);
    void list_inserted(std::string_view root_name, std::size_t index, list_detail::Fields fields);
    void list_removed(std::string_view root_name, std::size_t index);
    void list_updated(std::string_view root_name, std::size_t index, list_detail::Fields fields);
    void list_moved(std::string_view root_name, std::size_t from, std::size_t to);

    // The non-template half: the header has converted T already.
    // `initial` is the field's value as the code set it: what the field shows while its key is
    // absent (never written, or its first write undone).
    void bind_value(std::string_view map_path, std::string_view key, Value initial,
                    std::function<bool(const Value&)> write, core::Connection changed);
    void field_changed(std::string_view map_path, std::string_view key, const Value& value);

    struct Impl;
    // A Doc over an Impl built elsewhere: fork()'s, whose state is seeded and whose gc is off.
    explicit Doc(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// A group of keys in the root map, reached by the dotted prefix that names it.
class Doc::Map {
public:
    template <typename T>
    void bind(std::string_view key, core::Field<T>& field) {
        owner_->bind_under(path_, key, field);
    }

    template <typename T>
    void bind_list(std::string_view key, List<T>& list) {
        owner_->bind_list_under(path_, key, list);
    }

    // A group nested in this one: the prefixes join with a dot.
    Map map(std::string_view key) const;

private:
    friend class Doc;
    Map(Doc& owner, std::string path) : owner_(&owner), path_(std::move(path)) {}

    Doc* owner_;
    std::string path_;
};

} // namespace prism::crdt
