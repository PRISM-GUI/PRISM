#pragma once

#include <prism/core/connection.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace prism::crdt {

class Doc;

// The three y-protocols sync sub-types (sync.js): step1 asks for the peer's state vector, step2
// answers with what the peer lacks, update carries a live edit.
enum class SyncKind : std::uint8_t { step1 = 0, step2 = 1, update = 2 };

// One whole binary message, as a WebSocket frame carries it: the sync message type, the sub-type
// and the payload length as var-uints (lib0's encoding), then the payload.
std::vector<std::byte> encode_sync(SyncKind, std::span<const std::byte> payload);

struct SyncMessage { SyncKind kind; std::vector<std::byte> payload; };

// nullopt: not sync, or malformed. An awareness message (type 1) decodes through
// decode_awareness() instead; a bad var-uint or a length past the end is not a message to act on
// either.
std::optional<SyncMessage> decode_sync(std::span<const std::byte> message);

// Message type 1: an awareness update (y-protocols/awareness), one payload of client states as
// Awareness::encode_update() writes it. Its own type, so neither decodes as the other.
std::vector<std::byte> encode_awareness(std::span<const std::byte> update);

struct AwarenessMessage { std::vector<std::byte> payload; };

// nullopt: not an awareness message, or malformed (a bad var-uint, a length past the end).
std::optional<AwarenessMessage> decode_awareness(std::span<const std::byte> message);

// One peer's half of a y-protocols session over a Doc. start() sends SyncStep1 and then the local
// awareness state, if any; receive() handles one message; a local edit, and a local awareness
// change, leave through send(). No socket here: a transport is a thin shell around this, so the
// same session serves the desktop, the browser and an ESP-IDF board.
class SyncSession {
public:
    SyncSession(Doc& doc, std::function<void(std::span<const std::byte>)> send);
    // The connection back to the Doc holds this session's address: a copy would be wired to the
    // original.
    SyncSession(const SyncSession&) = delete;
    void start();                                  // sends SyncStep1, then the local presence
    void receive(std::span<const std::byte> message);

private:
    void send_message(SyncKind kind, std::span<const std::byte> payload);
    void send_awareness(std::span<const std::byte> update);

    Doc* doc_;
    std::function<void(std::span<const std::byte>)> send_;
    // A local edit leaves through send() as it happens. A received one is applied, and the Doc
    // emits nothing for an applied update, so it never goes back out. Same for a peer's awareness
    // state: applied, never relayed by the session.
    core::Connection updates_;
    core::Connection awareness_;
};

// Two Docs in one process, kept in step through the real y-protocols messages: each side's session
// hands what it sends to the other's, and both start at once, so each catches up on what the other
// already held. What two replicas on one page (examples/crdt_twins) are joined by.
class Link {
public:
    Link(Doc& a, Doc& b);
    Link(const Link&) = delete;

private:
    SyncSession a_to_b_;
    SyncSession b_to_a_;
};

} // namespace prism::crdt
