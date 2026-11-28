#include <prism/crdt/room.hpp>

#include <prism/crdt/doc.hpp>
#include <prism/crdt/sync.hpp>

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace prism::crdt {

struct Room::Impl {
    explicit Impl(Doc& document) : doc(&document) {}

    // The room speaks first, so a client answers with what it already has: that is how an edit made
    // before its session existed still reaches this Doc.
    void join(PeerId peer, Send send) {
        auto session = std::make_unique<SyncSession>(*doc, send);
        session->start();
        sessions.emplace(peer, Session{std::move(send), std::move(session), {}});
    }

    // The sender's own session applies its message to the room's Doc (answering a step1, applying a
    // step2 or update); a step2/update then goes on to the peers unchanged, because applying it
    // here emits nothing on Doc::on_update(). A step1 is answered only, never passed on.
    void receive(PeerId peer, std::span<const std::byte> message) {
        const auto session = sessions.find(peer);
        if (session == sessions.end()) return;   // it left before this arrived
        const std::optional<AwarenessMessage> awareness = decode_awareness(message);
        const std::vector<std::uint64_t> before =
            awareness ? doc->awareness_clients() : std::vector<std::uint64_t>{};
        session->second.sync->receive(message);
        if (awareness) attribute(peer, before);
        relay(peer, message);
    }

    void relay(PeerId sender, std::span<const std::byte> message) {
        if (const std::optional<SyncMessage> decoded = decode_sync(message)) {
            if (decoded->kind == SyncKind::step1) return;
        } else if (!decode_awareness(message)) {
            return;
        }
        for (const auto& [peer, session] : sessions)
            if (peer != sender) session.send(message);
    }

    // A client the room had not heard of appeared in this peer's message: it is that peer's, and
    // goes with it. The others keep theirs, and a client whose state went away leaves them all.
    void attribute(PeerId peer, const std::vector<std::uint64_t>& before) {
        const std::vector<std::uint64_t> after = doc->awareness_clients();
        const auto gone = [&after](std::uint64_t client) {
            return std::find(after.begin(), after.end(), client) == after.end();
        };
        for (auto& entry : sessions) std::erase_if(entry.second.clients, gone);
        auto& clients = sessions[peer].clients;
        for (const std::uint64_t client : after)
            if (client != doc->client_id() &&
                std::find(before.begin(), before.end(), client) == before.end())
                clients.insert(client);
    }

    // A peer that left takes the states it published with it: they are dropped here, and the peers
    // still connected hear of it through their sessions.
    void leave(PeerId peer) {
        const auto session = sessions.find(peer);
        if (session == sessions.end()) return;
        const std::vector<std::uint64_t> clients(session->second.clients.begin(),
                                                 session->second.clients.end());
        sessions.erase(session);
        if (!clients.empty()) doc->forget_awareness(clients);
    }

    struct Session {
        Send send;
        std::unique_ptr<SyncSession> sync;
        std::set<std::uint64_t> clients;   // the awareness clients this peer published
    };

    Doc* doc;
    std::map<PeerId, Session> sessions;
};

Room::Room(Doc& doc) : impl_(std::make_unique<Impl>(doc)) {}
Room::~Room() = default;

void Room::join(PeerId peer, Send send) { impl_->join(peer, std::move(send)); }

void Room::receive(PeerId peer, std::span<const std::byte> message) {
    impl_->receive(peer, message);
}

void Room::leave(PeerId peer) { impl_->leave(peer); }

std::size_t Room::size() const { return impl_->sessions.size(); }

} // namespace prism::crdt
