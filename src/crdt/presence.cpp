#include <chrono>
#include <prism/crdt/presence.hpp>

#include <prism/core/connection.hpp>
#include <prism/crdt/doc.hpp>
#include <prism/text/document.hpp>

#include "utf16.hpp"

#include <ycpp/any.hpp>
#include <ycpp/json.hpp>

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::crdt {

namespace {

const ycpp::Any* member(const ycpp::Any& object, std::string_view name) {
    if (object.kind() != ycpp::AnyKind::map) return nullptr;
    for (const auto& [key, value] : object.as_map().entries)
        if (std::string_view(key) == name) return &value;
    return nullptr;
}

std::optional<std::string_view> text_member(const ycpp::Any& object, std::string_view name) {
    const ycpp::Any* value = member(object, name);
    if (value == nullptr || value->kind() != ycpp::AnyKind::string) return std::nullopt;
    return value->as_string();
}

std::optional<std::uint8_t> hex_byte(std::string_view digits) {
    if (digits.size() != 2) return std::nullopt;
    std::uint8_t value = 0;
    for (const char digit : digits) {
        value = static_cast<std::uint8_t>(value << 4);
        if (digit >= '0' && digit <= '9') value = static_cast<std::uint8_t>(value + (digit - '0'));
        else if (digit >= 'a' && digit <= 'f')
            value = static_cast<std::uint8_t>(value + (digit - 'a' + 10));
        else if (digit >= 'A' && digit <= 'F')
            value = static_cast<std::uint8_t>(value + (digit - 'A' + 10));
        else return std::nullopt;
    }
    return value;
}

// "#rrggbb", the shape the Yjs bindings write; "#rrggbbaa" when a peer names its alpha.
std::optional<core::Color> parse_color(std::string_view text) {
    if (text.size() != 7 && text.size() != 9) return std::nullopt;
    if (text.front() != '#') return std::nullopt;
    text.remove_prefix(1);
    const std::optional<std::uint8_t> red = hex_byte(text.substr(0, 2));
    const std::optional<std::uint8_t> green = hex_byte(text.substr(2, 2));
    const std::optional<std::uint8_t> blue = hex_byte(text.substr(4, 2));
    if (!red || !green || !blue) return std::nullopt;
    const std::optional<std::uint8_t> alpha =
        text.size() == 8 ? hex_byte(text.substr(6, 2)) : std::optional<std::uint8_t>(0xff);
    if (!alpha) return std::nullopt;
    return core::Color::rgba(*red, *green, *blue, *alpha);
}

// Lowercase, as the Yjs bindings write it.
std::string hex_color(core::Color color) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string text = "#";
    for (const std::uint8_t part : {color.r, color.g, color.b}) {
        text += digits[part >> 4];
        text += digits[part & 0x0f];
    }
    return text;
}

std::string user_state(const User& user) {
    const std::string color = hex_color(user.color);
    return "{\"user\":{\"name\":" + ycpp::to_json_string(user.name) + ",\"color\":\"" + color +
           "\",\"colorLight\":\"" + color + "33\"}";
}

} // namespace

struct Presence::Impl {
    Impl(Doc& doc, std::string_view key, text::Document& document, User user)
        : doc(doc), key(key), document(document), user(std::move(user)) {}

    Doc& doc;
    std::string key;
    text::Document& document;
    User user;
    core::Connection caret_changed;
    core::Connection text_changed;
    core::Connection awareness_changed;
};

Presence::Presence(Doc& doc, std::string_view key, text::Document& document, User user)
    : impl_(std::make_unique<Impl>(doc, key, document, std::move(user))) {
    // Any activity also runs the timeout check: renewing the local state and dropping quiet peers
    // needs no timer while someone types or moves a caret.
    // simplify: a peer idle for 30 s is dropped by Yjs peers until its next move; upgrade: an app
    // timer calling tick() every few seconds.
    impl_->caret_changed = mine.on_change().connect([this](const text::Range&) {
        publish();
        tick();
    });
    impl_->text_changed = document.on_change().connect([this](const text::Change&) {
        rebuild();
        tick();
    });
    impl_->awareness_changed = doc.on_awareness_changed().connect([this] { rebuild(); });
}

Presence::~Presence() = default;

void Presence::tick() {
    tick(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                        std::chrono::steady_clock::now().time_since_epoch())
                                        .count()));
}

void Presence::tick(std::uint64_t now_ms) {
    static_cast<void>(impl_->doc.check_awareness(now_ms));
}

void Presence::publish() {
    std::string state = user_state(impl_->user);
    if (impl_->document.text().empty()) {
        // An empty document has no character to stick a position to: the peer shows no caret.
        impl_->doc.set_awareness_state(state + ",\"cursor\":null}");
        return;
    }
    const text::Range selection = mine.get();
    const std::optional<std::string> anchor =
        impl_->doc.sticky_position(impl_->key, impl_->document.offset_of(selection.begin));
    const std::optional<std::string> head =
        impl_->doc.sticky_position(impl_->key, impl_->document.offset_of(selection.end));
    if (!anchor || !head) return;
    impl_->doc.set_awareness_state(state + ",\"cursor\":{\"anchor\":" + *anchor +
                                   ",\"head\":" + *head + "}}");
}

void Presence::rebuild() {
    std::vector<text::PeerMark> marks;
    for (const std::uint64_t client : impl_->doc.awareness_clients()) {
        if (client == impl_->doc.client_id()) continue;
        const std::optional<std::string> state = impl_->doc.awareness_state(client);
        if (!state) continue;
        if (std::optional<text::PeerMark> mark = mark_of(*state)) marks.push_back(std::move(*mark));
    }
    if (marks != others.get()) others.set(std::move(marks));
}

std::optional<text::PeerMark> Presence::mark_of(std::string_view state_json) const {
    const std::expected<ycpp::Any, ycpp::Error> state = ycpp::parse_json(state_json);
    if (!state || state->kind() != ycpp::AnyKind::map) return std::nullopt;
    const ycpp::Any* user = member(*state, "user");
    if (user == nullptr) return std::nullopt;
    const std::optional<std::string_view> name = text_member(*user, "name");
    const std::optional<std::string_view> color = text_member(*user, "color");
    if (!name || !color) return std::nullopt;
    const std::optional<core::Color> parsed = parse_color(*color);
    if (!parsed) return std::nullopt;
    const ycpp::Any* cursor = member(*state, "cursor");
    if (cursor == nullptr || cursor->kind() != ycpp::AnyKind::map) return std::nullopt;
    const ycpp::Any* anchor = member(*cursor, "anchor");
    const ycpp::Any* head = member(*cursor, "head");
    if (anchor == nullptr || head == nullptr) return std::nullopt;
    const std::optional<std::size_t> begin =
        impl_->doc.resolved_offset(impl_->key, ycpp::to_json(*anchor));
    const std::optional<std::size_t> end = impl_->doc.resolved_offset(impl_->key, ycpp::to_json(*head));
    if (!begin || !end) return std::nullopt;
    return text::PeerMark{{impl_->document.position_at(*begin), impl_->document.position_at(*end)},
                          *parsed, std::string(*name)};
}

} // namespace prism::crdt
