#pragma once

#include <prism/core/connection.hpp>
#include <prism/core/read_log.hpp>
#include <prism/core/sum_tree.hpp>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// A text document: blocks (a paragraph, a line of code, a heading, a list item...) holding text
// and styled spans, edited in place, observed, and undone (doc/design/text-stack.md).
//
//   text::Document doc{"first line\nsecond line"};
//   doc.insert({1, 0}, "the ");                 // a Position is {block, byte}
//   doc.style({{0, 0}, {0, 5}}, Style::strong);
//   doc.on_change().connect([](const Change& c) { ... blocks c.first.. changed ... });
//
// An edit replaces only the blocks it touches, so a view lays out only those again. The blocks sit
// in a SumTree keyed on their bytes: a byte offset finds its block in O(log n). Logic thread only,
// like every model value.
namespace prism::text {

// What a span of text is. The theme decides how each looks, so a highlighter or a parser never
// picks a color that a dark theme cannot show.
enum class Style : std::uint8_t {
    strong, emphasis, code, strike, link,                              // rich text
    keyword, type, string, number, comment, preprocessor, function,    // code
    match, current_match, error, warning, inserted, deleted,            // decorations
};

// Whether text typed right at a span's end joins it: yes for bold (typing on in bold), no for a
// link (typing after a link is not part of it). The rule of Peritext, the rich-text CRDT.
constexpr bool grows_at_end(Style s) { return s != Style::link; }

// The styles a shared rich text carries, in y-quill's delta: a peer's formatting replaces these and
// leaves the others alone, since a highlighter's or a view's decoration is this replica's own.
constexpr bool is_inline(Style s) {
    return s == Style::strong || s == Style::emphasis || s == Style::code || s == Style::strike ||
           s == Style::link;
}

// table_row: a table's row, its cells apart by tabs ('\t'); level 1 marks the header row.
enum class BlockKind : std::uint8_t { paragraph, heading, quote, bullet, ordered, code, rule, table_row };

struct Span {
    std::size_t begin = 0, end = 0;   // bytes in the block's text
    Style style = Style::strong;
    std::string target{};             // a link's address
    bool operator==(const Span&) const = default;
};

struct Block {
    std::string text{};
    std::vector<Span> spans{};
    BlockKind kind = BlockKind::paragraph;
    int level = 0;               // a heading's level (1-6), a list item's depth
    std::string info{};          // a code block's language; a list item's marker ("•", "3.", "☑")
    std::uint64_t version = 0;   // new at each change: what a layout cache keys on
};

struct Position {
    std::size_t block = 0, byte = 0;
    auto operator<=>(const Position&) const = default;
};

struct Range {
    Position begin, end;
    [[nodiscard]] bool empty() const { return begin == end; }
    bool operator==(const Range&) const = default;
};

// Blocks [first, first + removed) were replaced by blocks [first, first + inserted).
struct Change {
    std::size_t first = 0, removed = 0, inserted = 0;
    bool operator==(const Change&) const = default;
};

// Undo and redo, kept elsewhere: a document bound to a crdt::Doc has its history in the shared
// document, so Ctrl+Z undoes this peer's own edits and a peer's edit drops nothing
// (doc/design/sync.md step 6). A member left empty falls back to the document's own stack.
struct History {
    std::function<bool()> undo{}, redo{}, can_undo{}, can_redo{};
    std::function<void()> break_group{};
};

class Document {
public:
    Document() : Document(std::string_view{}) {}
    explicit Document(std::string_view text);   // one block per line
    explicit Document(std::vector<Block> blocks);   // what a parser builds; at least one block kept

    // Reads are noted like a Field's: a core::Derived reading a document follows it.
    [[nodiscard]] std::size_t size() const { core::read_log_detail::note_read(this); return blocks_.size(); }
    [[nodiscard]] const Block& operator[](std::size_t i) const { core::read_log_detail::note_read(this); return blocks_[i]; }
    [[nodiscard]] std::size_t bytes() const { return blocks_.total() - 1; }   // newlines included
    [[nodiscard]] Position end() const { return {size() - 1, blocks_[size() - 1].text.size()}; }
    [[nodiscard]] Position position_at(std::size_t offset) const;
    [[nodiscard]] std::size_t offset_of(Position p) const { return blocks_.prefix(p.block) + p.byte; }
    [[nodiscard]] std::string text() const { return text({{0, 0}, end()}); }
    [[nodiscard]] std::string text(Range r) const;

    // Each returns where the edit ends. Text may hold newlines: they split blocks.
    Position insert(Position at, std::string_view text);
    void erase(Range r);
    Position replace(Range r, std::string_view text);
    // The same edit as replace, made by a peer: no undo step is recorded. The local undo and redo
    // history is dropped, since its steps hold block indexes the arriving text has moved; with a
    // history delegate (set_history) the shared history survives untouched.
    Position replace_from_peer(Range r, std::string_view text);
    // A peer's formatting for one block: its spans, kind, level and info replaced by these. No undo
    // step, and the history (local or delegated) is kept: what another peer wrote says nothing about
    // what this one edited. The text is left alone, one Change reports the block, and the styles a
    // shared text does not carry (is_inline) stay as this replica computed them.
    void format_from_peer(std::size_t block, std::vector<Span> spans, BlockKind kind, int level,
                          std::string info = {});
    // Each range (in order, apart, each within one block) replaced by `with`, as one edit: what
    // text::replace_all is made of.
    void replace_each(const std::vector<Range>& ranges, std::string_view with);
    void style(Range r, Style s, std::string target = {});
    void unstyle(Range r, Style s);
    void set_kind(std::size_t block, BlockKind kind, int level = 0, std::string info = {});
    // Everything replaced by `other`'s blocks, as one edit: a view showing this document follows
    // (assigning a new Document over it would leave the view on the old one). Undoable.
    void assign(Document other);
    // The same, with no undo back to what was there: a file opened, not an edit.
    void reset(Document other);

    // Edits between two breaks undo as one step: an editor breaks on a pause, a caret jump, a
    // new word. Undo and redo restore text, spans and kinds alike.
    void break_undo_group();
    bool undo();
    bool redo();
    [[nodiscard]] bool can_undo() const;
    [[nodiscard]] bool can_redo() const;
    // Where a caret goes after the last undo or redo: the end of what it changed.
    [[nodiscard]] Position replayed_at() const { return replayed_at_; }
    // Undo and redo go where the delegate says; passing {} takes the local stack back.
    void set_history(History history);

    // The language a code view of this document highlights by (a name text::language knows:
    // "cpp", "python"...). Every view of the document follows it; empty leaves each view's own.
    // What an app sets when a file opens, so the editor showing it changes colors with it.
    void set_language(std::string name);
    [[nodiscard]] const std::string& language() const { return language_; }

    core::SenderHub<const Change&>& on_change() { return changed_; }
    // The language changed, no text did: a view resets its highlighting and draws again.
    core::SenderHub<>& on_language_change() { return language_changed_; }

private:
    struct Bytes {
        std::size_t operator()(const Block& b) const { return b.text.size() + 1; }   // + its newline
    };
    // Blocks [first, first + after) replaced the `before` blocks: what undo puts back. And where
    // the caret goes: after undoing it (the edit's start, or the end of the text it erased), and
    // after redoing it (the edit's end).
    struct Step {
        std::size_t first;
        std::vector<Block> before;
        std::size_t after;
        Position undo_caret{}, redo_caret{};
    };

    core::SumTree<Block, std::size_t, Bytes> blocks_;
    core::SenderHub<const Change&> changed_;
    std::string language_{};
    core::SenderHub<> language_changed_;
    std::vector<Step> undo_, redo_;
    bool grouping_ = false;
    Position replayed_at_{};
    Position undo_caret_{}, redo_caret_{};   // the edit under way, for the step it records
    std::uint64_t next_version_ = 1;
    History history_{};                     // where undo goes when someone else keeps it
    bool from_peer_ = false;                // a peer's formatting under way: no step is recorded

    // The one edit every other is made of: blocks [first, first + removed) become `blocks`.
    void splice(std::size_t first, std::size_t removed, std::vector<Block> blocks);
    void rewrite(std::size_t first, std::vector<Block> blocks);
    std::vector<Block> take(std::size_t first, std::size_t count) const;
    void record(std::size_t first, std::vector<Block> before, std::size_t after);
    bool replay(std::vector<Step>& from, std::vector<Step>& to, bool undoing);
    void carets(Position undo, Position redo) { undo_caret_ = undo; redo_caret_ = redo; }
};

} // namespace prism::text
