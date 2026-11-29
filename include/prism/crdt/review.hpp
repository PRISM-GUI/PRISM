#pragma once

#include <prism/text/document.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace prism::crdt {

class Doc;

// What an agent changed in one fork of a shared text, laid over the original: the text both would
// read (the agent's additions marked inserted, its removals marked deleted, so a view shows them
// green and struck through) and the changes left to accept or reject. Read only: an editor showing
// a review shows this Document in place of the original's, and every action comes back here.
//
// Built from a fork() and a key the original binds (bind_text or bind_rich_text), and rebuilt from
// the original's current state on every action, so an edit the user made in the meantime is simply
// not a change. Accepting a change edits the original as the user could have: it reaches the peers,
// and the original's undo takes it back.
//
// Both Docs outlive the review: it keeps a pointer to each one, as a bound field does, and cannot
// outlast either of them.
class Review {
public:
    // What one change did: characters added, characters removed, or new formatting over characters
    // neither added nor removed (only a rich text carries formatting, so only it reports these).
    enum class Kind : std::uint8_t { inserted, deleted, formatted };

    // One change, as the range it covers in document(): the characters an insertion added, the
    // characters a deletion removed, or the characters whose formatting the agent changed. A stretch
    // of adjacent runs can be one change, since Yjs reports an insertion as several runs wherever
    // their attributes differ. A {block, byte} range, as every other Document API takes, so an
    // editor can select the change with it.
    struct Change {
        Kind kind = Kind::inserted;
        prism::text::Range range{};
        bool operator==(const Change&) const = default;
    };

    Review(const Review&) = delete;
    Review& operator=(const Review&) = delete;
    Review(Review&&) noexcept;
    Review& operator=(Review&&) noexcept;
    ~Review();

    // The text to show: the original's, with the agent's changes marked.
    [[nodiscard]] const prism::text::Document& document() const;

    // The changes left, in document order, each with the range it covers in document().
    [[nodiscard]] const std::vector<Change>& changes() const;

    // How many changes are left to accept or reject.
    [[nodiscard]] std::size_t size() const;

    // Applies one change to the original, as a local edit of the bound Document. The peers hear of
    // it, and the original's Ctrl+Z takes it back. The review is rebuilt without it.
    void accept(std::size_t index);
    // Drops one change: the original keeps what it held, and the review is rebuilt without it.
    void reject(std::size_t index);
    void accept_all();
    void reject_all();

private:
    friend class Doc;
    Review(const Doc& original, const Doc& fork, std::string_view key);

    // Rebuilds what this shows from the original's current state, leaving the settled changes out.
    void rebuild();

    // Marks a change done: every run it came from, so none of them is offered again.
    void settle(std::size_t index);
    void settle_all();

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace prism::crdt
