#pragma once

#include <prism/core/field.hpp>
#include <prism/text/view.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::crdt {

class Doc;

// One peer in a shared text, as the other peers see it: the name its flag carries and the colour of
// its caret and selection.
struct User {
    std::string name;
    render::Color color;
};

// The carets of the peers editing one shared text, published and read through Yjs awareness in the
// shape the Yjs editor bindings write (doc/design/sync.md, step 6):
//
//   {"user":{"name":"A","color":"#30bced","colorLight":"#30bced33"},
//    "cursor":{"anchor":<RelativePosition>,"head":<RelativePosition>}}
//
// `mine` is this replica's selection, written by its editor when the caret moves: a change becomes
// two sticky positions (anchor and head) and a local awareness update. `others` is every other
// peer's caret in the document, rebuilt when a peer's state changes or the text moves its position;
// a peer with no caret, one whose position no longer resolves, and one whose state is not the shape
// above contribute nothing. Each caret move and text change also renews the local state and drops
// peers quiet for longer than the Yjs timeout (30 s); an app with a timer may call `tick()` too,
// so an idle replica keeps its place in Yjs peers' lists.
class Presence {
public:
    Presence(Doc& doc, std::string_view key, text::Document& document, User user);
    ~Presence();
    Presence(const Presence&) = delete;
    Presence& operator=(const Presence&) = delete;

    // The local editor's {anchor, caret}, in the order they stand (a backwards selection keeps its
    // direction). The editor writes it; nothing here writes back to it.
    core::Field<text::Range> mine;
    // Every other peer's caret and selection: what the view draws over the text.
    core::Field<std::vector<text::PeerMark>> others;

    void tick();                       // on the steady clock the Doc stamps states with
    void tick(std::uint64_t now_ms);   // the same clock, given: what a test drives

private:
    struct Impl;

    // Writes `mine` as this replica's awareness state, or cursor null when the document has no
    // place to stick a position to.
    void publish();
    // Reads every peer's state back into `others`, once, and leaves it alone when it did not move.
    void rebuild();
    std::optional<text::PeerMark> mark_of(std::string_view state_json) const;

    std::unique_ptr<Impl> impl_;
};

} // namespace prism::crdt
