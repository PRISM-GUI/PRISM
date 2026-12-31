#pragma once

#include <prism/core/connection.hpp>
#include <prism/core/read_log.hpp>
#include <prism/core/sum_tree.hpp>
#include <prism/input/input_event.hpp>
#include <prism/render/draw_list.hpp>
#include <prism/ui/text_input_hooks.hpp>
#include <prism/ui/tone.hpp>

#include <algorithm>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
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
namespace prism::render {
class MovingPicture;   // render/moving_picture.hpp
}

namespace prism::text {

// What a span of text is. The theme decides how each looks, so a highlighter or a parser never
// picks a color that a dark theme cannot show.
enum class Style : std::uint8_t {
    strong, emphasis, code, strike, link,                              // rich text
    keyword, type, string, number, comment, preprocessor, function,    // code
    match, current_match, error, warning, inserted, deleted,            // decorations
    removed_line,   // a diff's: as deleted, not struck through, since its "-" says it
    ansi_black, ansi_red, ansi_green, ansi_yellow, ansi_blue, ansi_magenta, ansi_cyan, ansi_white,
    ansi_bright_black, ansi_bright_red, ansi_bright_green, ansi_bright_yellow, ansi_bright_blue,
    ansi_bright_magenta, ansi_bright_cyan, ansi_bright_white,           // a terminal's SGR colours
    dim, underline,                                                     // a terminal's other looks
    image,   // a picture's words, shown in its place until the program gives the picture (Document::set_picture)
    on_ansi_black, on_ansi_red, on_ansi_green, on_ansi_yellow, on_ansi_blue, on_ansi_magenta, on_ansi_cyan, on_ansi_white,
    on_ansi_bright_black, on_ansi_bright_red, on_ansi_bright_green, on_ansi_bright_yellow, on_ansi_bright_blue,
    on_ansi_bright_magenta, on_ansi_bright_cyan, on_ansi_bright_white,   // a terminal's SGR background colours
    hint,   // small and muted: an InlayHint
    suggested,   // greyed: what is proposed and not written (Document::suggest)
    parameter, property,   // code, as a language server tells it: an argument of a function, a member of an object
    variable, operator_,   // code: a shell's $HOME, an operator (a shell's | && > 2>&1)
};

// The SGR colour number of an ansi_* style (0-7 normal, 8-15 bright), which indexes Theme::terminal.
constexpr std::optional<int> terminal_index(Style s) {
    const int i = static_cast<int>(s) - static_cast<int>(Style::ansi_black);
    return i >= 0 && i < 16 ? std::optional<int>{i} : std::nullopt;
}

// The same for the background an on_ansi_* style gives.
constexpr std::optional<int> terminal_background_index(Style s) {
    const int i = static_cast<int>(s) - static_cast<int>(Style::on_ansi_black);
    return i >= 0 && i < 16 ? std::optional<int>{i} : std::nullopt;
}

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

// How large a document wants an image; 0: not said.
struct ImageSize {
    float width = 0.f, height = 0.f;
    float share = 0.f;   // of the column's width: 0.5 for width="50%"
    bool operator==(const ImageSize&) const = default;
};

struct Span {
    std::size_t begin = 0, end = 0;   // bytes in the block's text
    Style style = Style::strong;
    std::string target{};             // a link's address, or an image's
    ImageSize size{};                 // an image's
    bool operator==(const Span&) const = default;
};

// A line of decoded terminal output (text/ansi.hpp): its text and the spans over it.
struct AnsiLine {
    std::string text;
    std::vector<Span> spans;   // byte offsets of text
    bool operator==(const AnsiLine&) const = default;
};

enum class Align : std::uint8_t { left, centre, right };

// Written in <div data-bubble="right" data-max-width="75%" data-time="14:02">, a chat's message: its blocks in a
// box as wide as the widest of them, up to max_width, on that side, rounded; its time small and dim in its bottom
// right corner. The blocks of one <div> are one box: the first and the last say so (starts, ends).
enum class BubbleSide : std::uint8_t { none, left, right };
struct Bubble {
    BubbleSide side = BubbleSide::none;
    float max_width = 0.75f;   // of the view's width when at most 1, else in units of the view
    bool starts = false;       // the first block of its <div>
    bool ends = false;         // the last block of its <div>
    bool closer = false;       // and the next is a bubble on the same side: less space between them
    std::string time{};        // the last block's: drawn in the box's corner, not part of the text
    bool operator==(const Bubble&) const = default;
};

// A table's column, as its cells make it wide: the text of the widest, and the images of each cell with some.
struct Column {
    std::string widest{};
    std::vector<std::vector<Span>> images{};
    bool operator==(const Column&) const = default;
};

struct Block {
    std::string text{};
    std::vector<Span> spans{};
    BlockKind kind = BlockKind::paragraph;
    int level = 0;               // a heading's level (1-6), a list item's depth
    // A code block's language; a list item's marker ("•", "3.", "■"); a table row's sides, a letter for each cell:
    // "lcr" (left, centre, right; one missing: left).
    std::string info{};
    int source_line = -1;        // made from a source's line (text::markdown's, from 0); -1: not
    int inside = 0;              // the list items a code line, table row, quote... stands in; an item has its level
    bool loose = false;          // an item of a list written with blank lines between: shown with space
    Align align = Align::left;   // a paragraph or a heading written with align="center" or "right"
    bool space_after = false;    // the last of a table, a code block, a list or a quote: space before what follows
    ui::Tone tone = ui::Tone::normal;   // written in <div data-tone="info">: on a pale background of that tone
    Bubble bubble{};
    std::shared_ptr<const std::vector<Column>> columns{};   // a table row's, shared by the table's rows (size_tables)
    std::uint64_t version = 0;   // new at each change: what a layout cache keys on
};

// Marks the block each table, code block, list, quote and run of toned blocks in `blocks` ends on (space_after).
void space_groups(std::vector<Block>& blocks);

// Gives the rows of each table in `blocks` (table_row blocks in a row, a header starting one) their `columns`.
void size_tables(std::vector<Block>& blocks);

// The bytes each of a table row's cells takes, between the tabs that part them.
[[nodiscard]] std::vector<std::pair<std::size_t, std::size_t>> cells_of(std::string_view row);

// What is drawn for an image's address. `scale`: the picture's pixels per unit of the view, 2 for one made
// twice as large so that it is sharp on a dense screen.
struct Picture {
    std::shared_ptr<const render::Image> image;
    float scale = 1.f;
    bool first_of_many = false;   // of an animation (render::is_animated): a note on it says so
    std::shared_ptr<render::MovingPicture> moving{};   // plays in the place of `image`, which says the size
    // In a line of text, how far it goes below the line the letters stand on, in units of the view: a formula's. Unset, its
    // bottom is the text's.
    std::optional<float> depth{};
};
using Pictures = std::map<std::string, Picture, std::less<>>;   // by address
using DarkImages = std::map<std::string, std::string, std::less<>>;   // an image's address, that of its twin for dark themes

struct Position {
    std::size_t block = 0, byte = 0;
    auto operator<=>(const Position&) const = default;
};

struct Range {
    Position begin, end;
    [[nodiscard]] static Range spanning(Position a, Position b) { return {std::min(a, b), std::max(a, b)}; }
    [[nodiscard]] bool empty() const { return begin == end; }
    bool operator==(const Range&) const = default;
};

// A diagnostic a language server reports: an underline under the range, in the kind's colour, and a
// dot in the line-number gutter. Document state, so every view of the document shows it.
enum class MarkKind : std::uint8_t { error, warning, info };

struct Mark {
    Range range{};
    MarkKind kind = MarkKind::error;
    std::string message{};   // the server's text for it, for whatever shows the diagnostic in full
    bool operator==(const Mark&) const = default;
};

// Lines changed against a reference (a version control's last commit), for the gutter: blocks
// [first, first + count) added or modified, or lines deleted just before block `first` (count 0).
enum class LineChangeKind : std::uint8_t { added, modified, deleted };

struct LineChange {
    std::size_t first = 0, count = 0;
    LineChangeKind kind = LineChangeKind::modified;
    bool operator==(const LineChange&) const = default;
};

// Whether a test ran a line: its number is coloured, and a line no test ran has a stripe too.
struct LineCoverage {
    std::size_t block = 0;
    bool covered = false;
    bool operator==(const LineCoverage&) const = default;
};

// A debugger's breakpoint in the gutter, on a block. It wins over a diagnostic's dot there. A
// conditional breakpoint is a dot with a mark inside; a logpoint is a diamond. A bookmark has its own
// place, left of the line's number: a line can have both.
enum class GutterMarkKind : std::uint8_t { breakpoint, breakpoint_disabled, breakpoint_conditional, logpoint, bookmark };

struct GutterMark {
    std::size_t block = 0;
    GutterMarkKind kind = GutterMarkKind::breakpoint;
    std::optional<std::int64_t> tag{};   // the app's own id for the mark; it travels with it through edits
    bool operator==(const GutterMark&) const = default;
};

// A short text in a column left of the line numbers, for blocks [first, first + count): who wrote them and when.
// Drawn once for neighbours that say the same. `tooltip`: shown when the pointer rests on it.
struct MarginText {
    std::size_t first = 0, count = 1;
    std::string text{};
    std::string tooltip{};
    bool operator==(const MarginText&) const = default;
};

// A short text drawn after the end of a block's line: an inline value while a debugger is paused.
// Not part of the document. `muted` is the note colour of the theme; the other tones are the
// colours of a toned list row.
struct LineNote {
    std::size_t block = 0;
    std::string text;
    ui::Tone tone = ui::Tone::muted;
    bool operator==(const LineNote&) const = default;
};

// A short text shown within a line, before the character at `at`, and no part of the text: a type, an argument's
// name. The caret at `at` stands before it.
struct InlayHint {
    Position at{};
    std::string text{};
    bool operator==(const InlayHint&) const = default;
};

// Bytes [begin, end) of a line.
struct Word {
    std::size_t begin = 0, end = 0;
    bool operator==(const Word&) const = default;
};

// Read-only rows drawn above a block (block == the block count: after the last one), outside the
// text: no selection, no copy. A `removed` phantom shows lines gone from the text, one row each; a
// `header` carries the words of a heading row. `tag` is the app's id, returned on a click.
enum class PhantomKind : std::uint8_t { removed, header };
struct PhantomLine {
    std::size_t block = 0;
    PhantomKind kind = PhantomKind::removed;
    std::vector<std::string> rows;
    std::int64_t tag = 0;
    std::vector<std::vector<Word>> words{};   // of a removed row, what changed in it: shown stronger
    bool operator==(const PhantomLine&) const = default;
};

// Blocks [first, first + count) not shown: one row stands for them, with `label`. A press on it opens
// them, as does a caret or a jump that goes in; the arrow keys go over.
struct Fold {
    std::size_t first = 0, count = 0;
    std::string label{};   // empty: "12 lines"
    bool of_section = false;   // a closed Section's: no row, its first line says it is closed
    bool operator==(const Fold&) const = default;
};

// A block that stays, `head`, and the `count` blocks under it, which the user hides and shows with the
// triangle beside it: a function's body, a Markdown page's <details>. One may hold others.
struct Section {
    std::size_t head = 0, count = 0;
    bool closed = false;
    std::string key{};   // a <details id="...">'s id: a new text's section of the same id is closed as this one was

    bool operator==(const Section&) const = default;
};

class Document;

// What could go at the caret: a source lists candidates, the editor matches and shows them. When
// the source answers from a cache it fills asynchronously, it calls Document::refresh_completion()
// as its answers arrive.
struct Completion {
    std::string label;      // what the list shows and the typing is matched against
    std::string insert{};   // what replaces the word; empty: the label
    std::string detail{};   // shown muted on the right: "keyword", a type, a signature
    bool snippet = false;   // `insert` is one: Document::insert_snippet
    // The bytes that it replaces before and after the caret, in its line: `"a-k"` whole, for `"a-key"`. None: the word typed.
    struct Around {
        std::size_t before = 0, after = 0;
        bool operator==(const Around&) const = default;
    };
    std::optional<Around> around{};
    bool does_more = false;   // than write it, such as add its import: offered even when it is typed whole
    bool operator==(const Completion&) const = default;
};

using Completer = std::function<std::vector<Completion>(const Document&, Position)>;
// The text a view shows when the pointer rests on a position: a symbol's signature and docs. Empty:
// nothing to show.
using HoverSource = std::function<std::string(const Document&, Position)>;
// The text shown when the pointer rests on a block's line-number gutter: its diagnostics. Empty:
// nothing to show.
using GutterHoverSource = std::function<std::string(const Document&, std::size_t block)>;
// A press on a block's line-number gutter (an editor with line numbers): a debugger toggles a
// breakpoint. The press does not move the caret.
using GutterClick = std::function<void(const Document&, std::size_t block)>;
// A press on a word of a phantom header (Document::set_phantom_lines): the header's tag and the
// word's index in its rows and the word itself. The press does not move the caret.
using PhantomClick = std::function<void(std::int64_t tag, std::size_t word, const std::string& text)>;
// A click on a link span (Style::link) of an editor with this set: the app follows the target, say
// by opening a file at a line. The click does not move the caret; a drag over a link selects.
using LinkClick = std::function<void(const Document&, const std::string& target)>;
// Turns the hover text into the document the tooltip shows: text::markdown for a language server's
// Markdown. Without one the text is drawn as it is.
using HoverFormat = std::function<Document(std::string_view)>;
// What is known of a name in the list of completions: its documentation. Empty: nothing to show, or not yet.
using CompletionAbout = std::function<std::string(const Completion&)>;

struct FindBar;   // text/find_bar.hpp

// A view that holds a caret: an editor. Registered with its document, so an application can move
// the caret (go to a definition) and follow it without knowing which widget shows the document.
struct Indent {
    int width = 4;       // columns of a step, and between two tab stops
    bool tabs = false;   // a step is typed as a tab
    bool operator==(const Indent&) const = default;
};

// What edit_lines (text/line_edits.hpp) does to whole lines.
// Where another caret goes, beside those there are: a line above or below them, or on the next place holding
// what is selected (the word at the caret first), or on all of them.
enum class AddCaret { above, below, next_match, all_matches };
enum class LineEdit { indent, unindent, comment, move_up, move_down, duplicate, remove };

// How a language writes a comment: to the line's end, or between two marks. Empty: not that way.
struct CommentMarks {
    std::string line{}, open{}, close{};
    bool operator==(const CommentMarks&) const = default;
};

enum class CaretShape { bar, block, underline };
enum class LinePlace { top, middle, bottom };   // of the view

// A key (KeyPress), typed text (TextInput) or a Paste; true: taken.
using KeyHandler = std::function<bool(const input::InputEvent&)>;
using PasteImageHandler = std::function<void(const input::PasteImage&)>;

// What a call takes, shown above `at` (its opening bracket) while its arguments are typed. Bytes [lit_begin, lit_end)
// of `text` are the argument typed now; `note`, on lines of its own, says more.
struct CallHint {
    Position at;
    std::string text;
    std::size_t lit_begin = 0, lit_end = 0;
    std::string note{};
    bool operator==(const CallHint&) const = default;
};

struct CaretHost {
    virtual ~CaretHost() = default;
    [[nodiscard]] virtual Position caret() const = 0;
    [[nodiscard]] virtual Position anchor() const = 0;   // the selection's other end
    virtual void set_caret(Position at, bool extend) = 0;
    virtual void jump_to(Range target) = 0;   // Document::jump_to
    virtual void open_find(std::optional<std::string> query, bool replace) = 0;   // its find bar
    virtual void step_find(int direction) = 0;
    virtual void close_find() = 0;
    virtual void edit_lines(LineEdit what) = 0;
    virtual void add_carets(AddCaret where) = 0;
    [[nodiscard]] virtual std::vector<Range> selections() const = 0;   // each {anchor, caret}, the main one last
    virtual void set_selections(const std::vector<Range>& all) = 0;
    virtual void complete(bool asked) = 0;
    virtual void go_to_bracket(bool select) = 0;
    virtual void insert_snippet(std::string_view source) = 0;
    [[nodiscard]] virtual std::pair<std::size_t, std::size_t> visible_lines() const = 0;   // the first, how many
    virtual void scroll_to(std::size_t block, LinePlace place) = 0;
};

// Bytes [begin, end) of a line, drawn in `style` over the colours of its language: what a language server knows of a name.
struct SemanticSpan {
    std::size_t block = 0, begin = 0, end = 0;
    Style style{};
    bool operator==(const SemanticSpan&) const = default;
};

// Blocks [first, first + removed) were replaced by blocks [first, first + inserted).
struct Change {
    std::size_t first = 0, removed = 0, inserted = 0;
    bool operator==(const Change&) const = default;
};

// The text from `begin` to `old_end` gave way to one that ends at `new_end`: what an edit did, to the byte.
struct Replaced {
    Position begin, old_end, new_end;
    bool exact = true;   // else worked out from the two texts (an undo, a reload): several edits may be in it
    bool operator==(const Replaced&) const = default;
};

// Where a position went in that edit; one in the text that went, to its start. At a place where text was only added,
// `after`: behind the new text.
[[nodiscard]] Position moved_by(const Replaced& edit, Position p, bool after);

// Where a position went when blocks [first, first + removed) became [first, first + inserted): one in
// the blocks the edit dropped is at their start.
[[nodiscard]] Position moved_by(const Change& change, Position p);

// Where a position goes when `text` is inserted at it: on to the block and the byte a line break in it leaves.
[[nodiscard]] Position after_bytes(Position from, std::string_view text);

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
    // Each range (in order, apart, each within one block) replaced by `with`, which holds no line
    // break, as one edit: what text::replace_all is made of. Text with breaks goes through replace.
    void replace_each(const std::vector<Range>& ranges, std::string_view with);
    void style(Range r, Style s, std::string target = {});
    void unstyle(Range r, Style s);
    void set_kind(std::size_t block, BlockKind kind, int level = 0, std::string info = {});
    // Everything replaced by `other`'s blocks, as one edit: a view showing this document follows
    // (assigning a new Document over it would leave the view on the old one). Undoable.
    void assign(Document other);
    // The same, with no undo back to what was there: a file opened, not an edit.
    void reset(Document other);

    // One block per line, with its spans, added at the end: what a console shows. The single empty
    // block of a new document is replaced by the first line. With max_lines > 0 the oldest blocks
    // go until size() <= max_lines. No undo step is recorded. The history is kept, unless blocks
    // were dropped from the top: its steps hold block indexes that moved, so a local one is
    // dropped (a delegated one is not ours to touch). Two Changes: the append, then the drop.
    void append(std::vector<AnsiLine> lines, std::size_t max_lines = 0);
    // One empty block left, no undo step; the local history is dropped like append's drop.
    void clear();

    // Edits between two breaks undo as one step: an editor breaks on a pause, a caret jump, a
    // new word. Undo and redo restore text, spans and kinds alike.
    void break_undo_group();
    // The edits `edits` makes, at several carets, undo as one step whatever breaks they ask for, and go on with the
    // step before when there was no break. Undo gives `carets` back, redo what `edits` returns (replayed_carets).
    void together(std::vector<Range> carets, const std::function<std::vector<Range>()>& edits);
    bool undo();
    bool redo();
    [[nodiscard]] bool can_undo() const;
    [[nodiscard]] bool can_redo() const;
    // Where a caret goes after the last undo or redo: the end of what it changed.
    [[nodiscard]] Position replayed_at() const { return replayed_at_; }
    // The carets of the step undone or redone last, when it was made `together`; else empty.
    [[nodiscard]] const std::vector<Range>& replayed_carets() const { return replayed_carets_; }
    // Undo and redo go where the delegate says; passing {} takes the local stack back.
    void set_history(History history);

    // The images of a parsed document (Style::image): their addresses, each once, in order. Nothing here
    // reads a file or the network: a program loads those it trusts and gives them back. A picture stays
    // for the texts set after it, and shows wherever its address is.
    [[nodiscard]] std::vector<std::string> images() const;
    void set_picture(std::string address, Picture picture);
    [[nodiscard]] const Pictures& pictures() const { return pictures_; }
    void set_dark_images(DarkImages twins) { dark_images_ = std::move(twins); }   // text::markdown's, for its own document
    [[nodiscard]] const DarkImages& dark_images() const { return dark_images_; }

    // The language a code view of this document highlights by (a name text::language knows:
    // "cpp", "python"...). Every view of the document follows it; empty leaves each view's own.
    // What an app sets when a file opens, so the editor showing it changes colors with it.
    void set_language(std::string name);
    [[nodiscard]] const std::string& language() const { return language_; }

    // How its lines are indented: what Tab types in a code editor, and how far apart the tab stops are.
    void set_indent(Indent indent);
    [[nodiscard]] const Indent& indent() const { return indent_; }

    // Whether long lines go on in the next row, in every view of this document; until then each view does as its options say.
    void set_wrap(bool on);
    [[nodiscard]] std::optional<bool> wrap() const { return wrap_; }

    // A thin line at each step of the indentation, and a dot or an arrow for each space or tab, in every view of this document.
    void set_indent_guides(bool on);
    [[nodiscard]] bool indent_guides() const { return indent_guides_; }
    void set_spaces_shown(bool on);
    [[nodiscard]] bool spaces_shown() const { return spaces_shown_; }

    // For modal editing (Vim's keys): `handler` gets what is pressed, typed or pasted in an editor of this document
    // before the menus, Tab and the editor. A press that types comes only as its text (an input method's too); not
    // asked while the find bar has the keyboard, nor for the keys of an open completion list (Escape excepted).
    void set_key_handler(KeyHandler handler) { key_handler_ = std::move(handler); }
    [[nodiscard]] const KeyHandler& key_handler() const { return key_handler_; }
    // For a picture pasted in an editor of this document, which holds only text: save it and write its name, say.
    void set_paste_image(PasteImageHandler handler) { paste_image_ = std::move(handler); }
    [[nodiscard]] const PasteImageHandler& paste_image() const { return paste_image_; }
    // A block or an underline is as wide as the character under it.
    void set_caret_shape(CaretShape shape);
    [[nodiscard]] CaretShape caret_shape() const { return caret_shape_; }
    // The lines wholly in sight in the view last used, the first and how many; and one of them brought to a place.
    [[nodiscard]] std::pair<std::size_t, std::size_t> visible_lines() const;
    void scroll_to(std::size_t block, LinePlace place);

    // Whether a code editor closes the brackets and quotes typed in it.
    void set_close_pairs(bool on) { close_pairs_ = on; }
    [[nodiscard]] bool close_pairs() const { return close_pairs_; }

    core::SenderHub<const Change&>& on_change() { return changed_; }
    // The same edits to the byte, each told before on_change: for what has a place in the text to follow.
    core::SenderHub<const Replaced&>& on_replaced() { return replaced_; }
    // For an observer of on_change: what that edit did to the byte, when it is one that says so.
    [[nodiscard]] const std::optional<Replaced>& edit_told() const { return told_; }
    // The language or the indentation changed, no text did: a view resets its highlighting and draws again.
    core::SenderHub<>& on_language_change() { return language_changed_; }

    // The caret in a view showing this document. set_caret moves every such view's caret and
    // scrolls it into view (a language server's go-to-definition); on_caret fires as one moves.
    // With no view showing the document (none yet, or the last one closed), the caret set or left
    // waits for the next view that shows it.
    void add_caret_host(CaretHost* host);
    void remove_caret_host(CaretHost* host);
    [[nodiscard]] std::optional<Position> caret() const;
    // Between the caret and its anchor, in document order: empty when nothing is selected.
    [[nodiscard]] std::optional<Range> selection() const;
    // Every selection of the view last used, each {anchor, caret} (backwards ones too), the main one last.
    [[nodiscard]] std::vector<Range> selections() const;
    // More carets in the view last used: what is typed then goes to all of them. Escape leaves one.
    void add_carets(AddCaret where);
    void set_selections(const std::vector<Range>& all);   // as selections() gives them, in the view last used
    // Puts a snippet (text/snippet.hpp: `for ${1:x} in ${2:xs}:\n\t$0`) in place of the selection, at each caret of the
    // view last used: Tab and Shift+Tab then go from stop to stop, until Escape or the last one. Its other lines take the
    // margin of the caret's, its tabs the document's indent. Nothing without a view.
    void insert_snippet(std::string_view source);
    void set_caret(Position at, bool extend = false);
    // Goes to a place the user asked for (a definition, a search hit, an error): every view showing
    // the document selects `target`, its caret at the start, brings the line to the middle unless it
    // is near it already, and lights it for a moment. Waits for a view as set_caret does.
    void jump_to(Range target);
    core::SenderHub<const Position&>& on_caret() { return caret_moved_; }
    // What the view last used selects, as the user drags, clicks or presses a key, also on a page to read: none when
    // nothing is selected any more. Fired only when it is another.
    core::SenderHub<const std::optional<Range>&>& on_selection() { return selection_changed_; }
    // What on_selection told last: the selection of the view last used, a page's too.
    [[nodiscard]] const std::optional<Range>& selected() const { return selected_; }
    void report_selection(std::optional<Range> r) {   // a view's: what it selects now
        selected_ = r;
        selection_changed_.emit(selected_);
    }
    // Fires when the keyboard comes to an editor or a page of this document, whether a click, Tab or focus() brought it.
    core::SenderHub<>& on_focus() { return focused_; }

    // The find bar of the view showing this document that was last used (typed in, clicked), else
    // the first. open_find as Editor::open_find; step_find opens the bar when it is closed, then
    // goes to the next (+1) or previous (-1) match. Nothing without a view.
    void open_find(std::optional<std::string> query = std::nullopt, bool replace = false);
    void step_find(int direction);
    // The application is done with this document's views (it closed the file): the bars close, and
    // a view shown later starts without one. The query and toggles stay for the next open_find. A
    // view built again while the document stays shown (a dock move) keeps its bar: it is not this.
    void close_find();
    // What a menu's "Toggle Comment" or "Move Line Up" does: edits the lines selected in the view last used.
    void edit_lines(LineEdit what);
    // From the bracket at the caret of the view last used to the one that goes with it, or to the one open around the caret;
    // `select`: all from one to the other, both too.
    void go_to_bracket(bool select = false);
    // Gives the keyboard to the view last used, so that typing goes to the text: for a file just opened, or a
    // place gone to. Waits for a view as set_caret does.
    void focus();
    // The ask that waits for a view, 0 without one; and the last one made.
    [[nodiscard]] ui::FocusAsk take_focus_wanted() { return std::exchange(focus_wanted_, 0); }
    [[nodiscard]] ui::FocusAsk focus_ask() const { return focus_ask_; }
    // Fires after focus, open_find or step_find reached a view, with its editor: its node draws again and
    // takes the keyboard.
    core::SenderHub<const CaretHost*>& on_focus_request() { return focus_requested_; }
    void note_active(CaretHost* host) { active_host_ = host; }
    // The find bar an editor had when it went, kept when no other editor shows the document: a view
    // built again (the tabs of a list, a section opened again) makes a new editor, which takes it.
    struct FindMemory {
        std::shared_ptr<FindBar> bar;
        bool open = false;
    };
    void keep_find(FindMemory memory) {
        if (caret_hosts_.size() <= 1) find_memory_ = std::move(memory);
    }
    [[nodiscard]] FindMemory take_find() { return std::exchange(find_memory_, {}); }

    // What an editor of this document offers and shows: the completions at a position, the hover
    // text there, and the marks every view draws. Document state, like the language. The refresh
    // signals ask an open list or the hover again, for a source answering from a cache.
    void set_completer(Completer source);
    [[nodiscard]] const Completer& completer() const { return completer_; }
    void refresh_completion();
    // Once one of these is typed the list opens by itself, as it does after a word's letter: ".", "->" and "::" for members.
    void set_completes_after(std::vector<std::string> endings) { completes_after_ = std::move(endings); }
    [[nodiscard]] const std::vector<std::string>& completes_after() const { return completes_after_; }
    // Opens the completions at the caret of the view last used: as a letter typed does, or `asked`, as Ctrl+Space.
    void complete(bool asked = false);
    core::SenderHub<>& on_completion_refresh() { return completion_refresh_; }
    // Shown beside the list for the one picked, as `format` makes it (none: as it is). refresh_completion_about() asks
    // again, for a source that answers later.
    void set_completion_about(CompletionAbout source, HoverFormat format = {});
    [[nodiscard]] const CompletionAbout& completion_about() const { return completion_about_; }
    [[nodiscard]] const HoverFormat& completion_about_format() const { return completion_about_format_; }
    void refresh_completion_about() { completion_about_refresh_.emit(); }
    core::SenderHub<>& on_completion_about_refresh() { return completion_about_refresh_; }
    // One of the list was taken, and will be written next. What an observer changes now undoes with it: the import that the
    // name needs. The text is still the one the source was asked about, as is what a language server knows of it.
    core::SenderHub<const Completion&>& on_completing() { return completing_; }

    // A text proposed for what comes next at `at`, drawn greyed in the view that has the caret there, its other lines under
    // that one: Tab writes it, Ctrl+Right (Option+Right) its next word. Typing its letters keeps the rest of it; any other
    // edit, a caret that goes elsewhere and Escape drop it. An empty text: none.
    void suggest(Position at, std::string text);
    struct Suggestion {
        Position at;
        std::string text;
        bool operator==(const Suggestion&) const = default;
    };
    [[nodiscard]] const std::optional<Suggestion>& suggestion() const { return suggestion_; }

    void set_hover(HoverSource source);
    [[nodiscard]] const HoverSource& hover() const { return hover_; }
    void set_gutter_hover(GutterHoverSource source) { gutter_hover_ = std::move(source); }
    [[nodiscard]] const GutterHoverSource& gutter_hover() const { return gutter_hover_; }
    void set_gutter_hover_format(HoverFormat format) { gutter_hover_format_ = std::move(format); }
    [[nodiscard]] const HoverFormat& gutter_hover_format() const { return gutter_hover_format_; }
    void refresh_hover();
    core::SenderHub<>& on_hover_refresh() { return hover_refresh_; }
    void set_hover_format(HoverFormat format) { hover_format_ = std::move(format); }
    [[nodiscard]] const HoverFormat& hover_format() const { return hover_format_; }

    // Ctrl+click (Cmd+click) on a position in an editor: the app follows the symbol there (goes
    // to its definition). The caret has moved there first.
    core::SenderHub<const Position&>& on_follow() { return follow_; }

    void set_gutter_click(GutterClick fn) { gutter_click_ = std::move(fn); }
    [[nodiscard]] const GutterClick& gutter_click() const { return gutter_click_; }
    void set_phantom_click(PhantomClick fn) { phantom_click_ = std::move(fn); }
    [[nodiscard]] const PhantomClick& phantom_click() const { return phantom_click_; }
    void set_link_click(LinkClick fn) { link_click_ = std::move(fn); }
    [[nodiscard]] const LinkClick& link_click() const { return link_click_; }
    // Breakpoint dots, moved by edits like the marks; and the line a debugger is paused on: shaded
    // across, an arrow in the gutter, and every view scrolls it into view when it is set.
    void set_gutter_marks(std::vector<GutterMark> marks);
    [[nodiscard]] const std::vector<GutterMark>& gutter_marks() const { return gutter_marks_; }
    void set_paused_line(std::optional<std::size_t> block);
    [[nodiscard]] std::optional<std::size_t> paused_line() const { return paused_line_; }
    // The column of texts left of the line numbers, as wide as the longest text and `limit` characters at most: a longer
    // one ends with an ellipsis. None: no column. They follow edits as breakpoints do; a new line has none. Where two
    // overlap, the one that begins later goes on.
    void set_margin_texts(std::vector<MarginText> texts, int limit = 30);
    [[nodiscard]] const std::vector<MarginText>& margin_texts() const { return margin_texts_; }   // by block, apart
    [[nodiscard]] const MarginText* margin_text_at(std::size_t block) const;
    [[nodiscard]] int margin_columns() const { return margin_texts_.empty() ? 0 : margin_columns_; }   // its width in characters
    // A press on a block's margin text; it moves no caret. The press never reaches the gutter click.
    void set_margin_click(GutterClick fn) { margin_click_ = std::move(fn); }
    [[nodiscard]] const GutterClick& margin_click() const { return margin_click_; }
    // Fires when an edit moved or dropped a breakpoint (not for set_gutter_marks), with the marks now.
    core::SenderHub<const std::vector<GutterMark>&>& on_gutter_marks_edited() { return gutter_marks_edited_; }
    core::SenderHub<std::size_t>& on_paused_reveal() { return paused_reveal_; }
    // Notes drawn after the end of their lines (the last row of a wrapped line), muted, outside
    // the text: no selection, no copy, no layout. Replaced on each set; they do not follow edits
    // (the app sets them again, or clears them, when it edits or resumes).
    void set_line_notes(std::vector<LineNote> notes);
    [[nodiscard]] const std::vector<LineNote>& line_notes() const { return line_notes_; }
    // Texts shown within the lines, several at one place in the order given; replaced on each set. They take room in their
    // line, a long one wraps with it, and nothing else knows of them: the caret, a selection, a copy and the find go by the
    // text alone. Edits move them to the byte, and take those within what is erased. Write the spaces around it in `text`.
    void set_inlay_hints(std::vector<InlayHint> hints);
    [[nodiscard]] const std::vector<InlayHint>& inlay_hints() const { return inlay_hints_; }   // by position
    [[nodiscard]] std::span<const InlayHint> inlay_hints_on(std::size_t block) const;
    // Colours laid over the language's, which they win over where they are; where two overlap, the one that begins later wins.
    // Replaced on each set. `highlighted_spans`, folding, brackets and the find do not know of them. Edits move them to the
    // byte, and take those whose text they change. Style::hint and Style::image colour nothing: such spans are left out.
    void set_semantic_spans(std::vector<SemanticSpan> spans);
    [[nodiscard]] const std::vector<SemanticSpan>& semantic_spans() const { return semantic_spans_; }   // by position
    [[nodiscard]] std::span<const SemanticSpan> semantic_spans_on(std::size_t block) const;
    // Of what is shown within a line and not in its text, 0 without any: new at each set, for a layout cache.
    [[nodiscard]] std::uint64_t overlay_version(std::size_t block) const;
    // Phantom rows above their blocks, several on one block in the order given. Unlike notes they
    // follow edits as breakpoints do; one whose block an edit removed goes to the block that took its place.
    void set_phantom_lines(std::vector<PhantomLine> phantoms);
    [[nodiscard]] const std::vector<PhantomLine>& phantom_lines() const { return phantom_lines_; }

    // Hidden blocks, replacing those before; ranges that meet become one. Edits move them, and one
    // inside a fold opens it. Opening one here or in the view fires on_folds_change.
    void set_folds(std::vector<Fold> folds);
    [[nodiscard]] const std::vector<Fold>& folds() const { return folds_; }
    [[nodiscard]] const Fold* fold_at(std::size_t block) const;   // the one hiding it
    void open_fold(std::size_t block);
    // The shown block after or before this one; none at the end.
    [[nodiscard]] std::optional<std::size_t> shown_after(std::size_t block) const;
    [[nodiscard]] std::optional<std::size_t> shown_before(std::size_t block) const;
    core::SenderHub<>& on_folds_change() { return folds_changed_; }

    // The sections, replacing those before; one closed before stays closed. Edits move them, and one
    // edited inside opens. What the closed ones hide is among folds().
    void set_sections(std::vector<Section> sections);
    [[nodiscard]] const std::vector<Section>& sections() const { return sections_; }   // by head
    [[nodiscard]] const Section* section_at(std::size_t head) const;
    // Code: a section under each line whose next one is further in, or that leaves a brace open, kept so as the text changes.
    // simplify: an edit that adds a line or changes an indent reads every line's; upgrade: the lines around the edit only, for
    // files over 100 000 lines.
    void set_sections_by_indent(bool on);
    // Of the open sections the first shown line is in, the first lines of up to `most` stay at the top, the outermost first,
    // over the text that scrolls under them: which function one reads. 0: none do. Of a section by indent, the line that names
    // it: over a brace alone on its line, and the first of a declaration written over several.
    void set_kept_heads(std::size_t most);
    [[nodiscard]] std::size_t kept_heads() const { return kept_heads_; }
    [[nodiscard]] std::vector<std::size_t> heads_over(std::size_t block) const;   // of the open sections it is in, outermost first
    void toggle_section(std::size_t head);
    // The innermost open section that `block` heads or is in. False when there is none.
    bool close_section(std::size_t block);
    bool open_section(std::size_t block);    // the closed one it heads, or that hides it
    void close_sections();                   // all of them
    void open_sections();

    // What changed within lines, each range in one block: shown stronger than set_line_changes's tint.
    void set_changed_words(std::vector<Range> words);
    [[nodiscard]] const std::vector<Range>& changed_words() const { return changed_words_; }

    // Lines the app points at (those an assembly line comes from, a match shown beside): shaded across in a colour of
    // their own. They follow edits.
    void set_lit_lines(std::vector<std::size_t> blocks);
    [[nodiscard]] const std::vector<std::size_t>& lit_lines() const { return lit_lines_; }   // in order

    // The other uses of the name under the caret, each in one block: a wash behind them, gone at the next edit.
    void set_uses(std::vector<Range> uses);
    [[nodiscard]] const std::vector<Range>& uses() const { return uses_; }

    // Shown in the editor that has the keyboard until it is taken away; Escape does too.
    void set_call_hint(std::optional<CallHint> hint);
    [[nodiscard]] const std::optional<CallHint>& call_hint() const { return call_hint_; }

    void set_marks(std::vector<Mark> marks);
    [[nodiscard]] const std::vector<Mark>& marks() const { return marks_; }
    // Changed lines, drawn as bars in a gutter; views repaint through on_marks_change.
    // With tint, added and modified blocks also get a pale full-width background in their bar's colour.
    void set_line_changes(std::vector<LineChange> changes, bool tint = false);
    [[nodiscard]] bool line_changes_tinted() const { return line_changes_tinted_; }
    [[nodiscard]] const std::vector<LineChange>& line_changes() const { return line_changes_; }
    // Which lines tests ran, for the gutter; lines not given (blanks, comments) stay plain. Edits
    // move them, and an edited line loses its own: nobody ran what it says now.
    void set_line_coverage(std::vector<LineCoverage> lines);
    [[nodiscard]] const std::vector<LineCoverage>& line_coverage() const { return line_coverage_; }   // by block
    core::SenderHub<>& on_marks_change() { return marks_changed_; }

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
        std::size_t survivor = 0;   // splice's: replayed either way, whichever side has several blocks
        bool joined = false;        // undone with the step before it, redone with it
        std::vector<Range> undo_carets{}, redo_carets{};   // of edits made together: with the first step, the last
    };

    core::SumTree<Block, std::size_t, Bytes> blocks_;
    core::SenderHub<const Change&> changed_;
    core::SenderHub<const Replaced&> replaced_;
    std::optional<Replaced> told_;        // while changed_ tells it
    std::optional<Replaced> replacing_;   // what the insertion or erasure under way does, for its splice
    std::vector<InlayHint> inlay_hints_;
    std::optional<Suggestion> suggestion_;
    void follow_suggestion(const Replaced& edit);
    std::vector<SemanticSpan> semantic_spans_;
    std::uint64_t overlay_version_ = 0;
    std::string language_{};
    core::SenderHub<> language_changed_;
    Indent indent_;
    bool close_pairs_ = true;
    KeyHandler key_handler_{};
    PasteImageHandler paste_image_{};
    CaretShape caret_shape_ = CaretShape::bar;
    std::optional<bool> wrap_;
    bool indent_guides_ = false, spaces_shown_ = false;
    std::vector<CaretHost*> caret_hosts_;
    CaretHost* active_host_ = nullptr;
    [[nodiscard]] CaretHost* find_host() const;
    struct WaitingCaret {
        Position anchor, caret;
        bool jump = false;
        std::vector<Range> others{};   // the other carets, as selections() gives them
    };
    [[nodiscard]] static WaitingCaret waiting_for(std::vector<Range> all);   // not empty
    [[nodiscard]] static std::vector<Range> all_of(const WaitingCaret& waiting);
    std::optional<WaitingCaret> waiting_caret_;   // a selection too: go-to-definition selects the name
    core::SenderHub<const Position&> caret_moved_;
    core::SenderHub<const std::optional<Range>&> selection_changed_;
    std::optional<Range> selected_;
    core::SenderHub<> focused_;
    core::SenderHub<const CaretHost*> focus_requested_;
    void ask_focus(const CaretHost* host);
    const CaretHost* asked_host_ = nullptr;
    ui::FocusAsk focus_ask_ = 0, focus_wanted_ = 0;   // wanted: before any view
    FindMemory find_memory_;
    std::vector<Mark> marks_;
    std::vector<LineChange> line_changes_;
    bool line_changes_tinted_ = false;
    std::vector<LineCoverage> line_coverage_;
    std::vector<GutterMark> gutter_marks_;
    std::optional<std::size_t> paused_line_;
    std::vector<MarginText> margin_texts_;
    int margin_columns_ = 0;
    GutterClick margin_click_{};
    std::vector<LineNote> line_notes_;
    std::vector<PhantomLine> phantom_lines_;
    std::vector<Fold> folds_;   // by block, apart: those given and those of closed sections
    std::vector<Section> sections_;
    bool sections_by_indent_ = false;
    std::size_t kept_heads_ = 0;
    void sections_changed(std::vector<Section> sections);
    [[nodiscard]] std::vector<std::pair<std::string, bool>> closed_by_text() const;
    std::vector<Range> changed_words_;   // by position
    std::vector<std::size_t> lit_lines_;
    std::vector<Range> uses_;
    std::optional<CallHint> call_hint_;
    core::SenderHub<> folds_changed_;
    core::SenderHub<std::size_t> paused_reveal_;
    core::SenderHub<const std::vector<GutterMark>&> gutter_marks_edited_;
    GutterClick gutter_click_{};
    PhantomClick phantom_click_{};
    LinkClick link_click_{};
    core::SenderHub<> marks_changed_;
    Completer completer_{};
    std::vector<std::string> completes_after_{};
    core::SenderHub<> completion_refresh_;
    core::SenderHub<const Completion&> completing_;
    CompletionAbout completion_about_{};
    HoverFormat completion_about_format_{};
    core::SenderHub<> completion_about_refresh_;
    HoverSource hover_{};
    core::SenderHub<> hover_refresh_;
    HoverFormat hover_format_{};
    GutterHoverSource gutter_hover_{};
    HoverFormat gutter_hover_format_{};
    core::SenderHub<const Position&> follow_;
    std::vector<Step> undo_, redo_;
    bool grouping_ = false;
    struct Together {
        std::vector<Range> carets;
        bool recorded = false, breaks = false;
    };
    std::optional<Together> together_;
    std::vector<Range> replayed_carets_;
    Position replayed_at_{};
    Position undo_caret_{}, redo_caret_{};   // the edit under way, for the step it records
    std::uint64_t next_version_ = 1;
    Pictures pictures_;
    DarkImages dark_images_;
    History history_{};                     // where undo goes when someone else keeps it
    bool untracked_ = false;                // an edit under way that records no step and keeps the redo stack
    void drop_local_history() { if (!history_.undo) { undo_.clear(); redo_.clear(); } }
    void splice_untracked(std::size_t first, std::size_t removed, std::vector<Block> blocks);

    // The one edit every other is made of: blocks [first, first + removed) become `blocks`.
    // `survivor`: the offset of the block that carries the gutter mark and paused line across a
    // join (the removed block the joined one keeps them from) or a split (the inserted block that
    // holds the old line's first character). The first, unless the text of the first one moved.
    void splice(std::size_t first, std::size_t removed, std::vector<Block> blocks, std::size_t survivor = 0);
    void follow_edit_marks(std::size_t first, std::size_t removed, std::size_t inserted, std::size_t survivor = 0);
    void follow_text(std::size_t first, const std::vector<Block>& before, std::size_t after);
    void follow_edit_sections(std::size_t first, std::size_t removed, std::size_t inserted, bool same_indent);
    void rewrite(std::size_t first, std::vector<Block> blocks);
    std::vector<Block> take(std::size_t first, std::size_t count) const;
    void record(std::size_t first, std::vector<Block> before, std::size_t after, std::size_t survivor);
    bool replay(std::vector<Step>& from, std::vector<Step>& to, bool undoing);
    bool replay_joined(std::vector<Step>& from, std::vector<Step>& to, bool undoing);
    void carets(Position undo, Position redo) { undo_caret_ = undo; redo_caret_ = redo; }
};

} // namespace prism::text
