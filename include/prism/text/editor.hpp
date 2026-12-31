#pragma once

#include <prism/core/connection.hpp>
#include <prism/input/input_event.hpp>
#include <prism/text/complete.hpp>
#include <prism/text/document.hpp>
#include <prism/text/find_bar.hpp>
#include <prism/text/snippet.hpp>
#include <prism/text/view.hpp>
#include <prism/ui/clipboard.hpp>
#include <prism/ui/cursor.hpp>
#include <prism/ui/text_metrics.hpp>
#include <prism/ui/url_opener.hpp>

#include <chrono>
#include <functional>
#include <utility>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A document edited: a caret and a selection, moved and changed by keys, typed text, pastes and
// the mouse (doc/design/text-stack.md). The view draws them; this keeps them and edits the
// document. What `vb.text_editor(doc)` shows.
//
// Several carets: Alt+click adds one (or takes it away), Alt+Shift+drag puts one on each line of a box, and
// Document::add_carets gives a menu the others. What is typed, erased, pasted or moved goes to each; Escape or a
// plain click leaves one. The main caret is the newest: what the view follows and an app reads.
//
// Keys: arrows (Ctrl: by word), Home/End (the visual line; Ctrl: the document), Page Up/Down,
// Shift to select, Backspace/Delete (Ctrl: a word), Enter, Ctrl+A/C/X/Z/Y, Ctrl+Shift+Z; Tab and
// Shift+Tab indent when tab_inserts. Mouse: click, Shift+click, drag, double click (a word), triple
// click (a line). While a snippet is filled (Document::insert_snippet), Tab and Shift+Tab go to its next and
// previous stop, the same one at several places typed at all of them; Escape ends that.
// A right press moves the caret there, unless it is on the selection. With a completer: typing a word, or Ctrl+Space, opens a list of completions
// under the caret (text/complete.hpp); Up/Down pick, Enter or Tab take, Escape closes it.
// Find: Ctrl+F opens a find bar (Ctrl+H adds the replace row, editable only), F3 / Shift+F3 step,
// Escape closes it (an open completion list first). A document with no other editor keeps the bar
// of the one that goes, for the next one: a view built again does not lose it. While it has the focus, typing goes to its boxes: Enter / Shift+Enter step,
// Tab switches box, Alt+C / Alt+W / Alt+Z toggle case, whole word and fuzzy, Ctrl+Alt+Enter
// replaces all, Ctrl+Shift+1 replaces one. The current match is the selection; every match is
// highlighted. The editor keeps the bar's state; drawing it is the node's job.
namespace prism::text {

struct EditorOptions {
    ViewOptions view{};
    bool read_only = false;       // selectable and copyable, not changed
    // A page to read, read_only too (vb.text_view): no caret shows, the arrows only extend a selection, and the
    // document takes it for none of its editors: Document::caret, jump_to and the find calls are not about it.
    bool page = false;
    // Code: Tab types an indent (Document::set_indent) instead of moving the focus on, and with
    // several lines selected indents them; Shift+Tab takes one off; Backspace in a margin goes back one.
    bool tab_inserts = false;
    // Code: Enter keeps the line's margin, one step deeper after a bracket or, in code, a colon; a bracket
    // closed on a new line goes under the line that opened it; Home goes to the first word first.
    bool auto_indent = false;
    // Code: a bracket or a quote typed brings the one that closes it, which typing it steps over and Backspace
    // right after takes away again; typed over a selection it goes around it. Document::set_close_pairs turns it off.
    bool close_pairs = false;
    bool match_brackets = false;  // the bracket at the caret and its match highlighted (code)
    // Rich text: Ctrl+B, Ctrl+I and Ctrl+E make the selection (or the word at the caret) strong,
    // emphasis or code, and again take it off; "# ", "- ", "1. " or "> " typed at a paragraph's
    // start make it a heading, a list item or a quote; Enter goes on with a list, and leaves it
    // on an empty item; Backspace at a block's start makes it a paragraph again.
    bool rich = false;
    Completer complete{};         // what could go at the caret; empty: no completion
};

class Editor : public CaretHost {
public:
    explicit Editor(Document& doc, EditorOptions options = {});
    ~Editor() override;
    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;

    View view;

    // One input event; true if the editor changed what it shows (redraw). Web addresses open with `opener`: a
    // read-only text's links on a click, any address in any text on Ctrl+click.
    bool handle(const input::InputEvent& ev, const ui::Clipboard* clipboard, const ui::UrlOpener* opener = nullptr);

    [[nodiscard]] Position caret() const override { return caret_; }
    [[nodiscard]] Position anchor() const override { return anchor_; }
    [[nodiscard]] Range selection() const { return Range::spanning(caret_, anchor_); }
    // With several carets, each one's text on a line of its own, in the document's order.
    [[nodiscard]] std::string selected_text() const;
    [[nodiscard]] std::vector<Range> selections() const override;
    void add_carets(AddCaret where) override;
    void set_selections(const std::vector<Range>& all) override;
    void insert_snippet(std::string_view source) override;
    [[nodiscard]] bool in_snippet() const;   // the caret is in the stop being filled: Tab goes to the next
    void complete(bool asked) override;   // the list for the word at the caret (asked: even for none)
    [[nodiscard]] std::pair<std::size_t, std::size_t> visible_lines() const override { return view.visible_lines(); }
    void scroll_to(std::size_t block, LinePlace place) override { view.place_line(block, place); }
    // Whether the document's key handler took it (Document::set_key_handler); before handle.
    bool taken_by_application(const input::InputEvent& ev);
    [[nodiscard]] const EditorOptions& options() const { return options_; }
    void set_caret(Position p, bool extend = false) override;
    void jump_to(Range target) override;
    void select_all();
    // Publishes {anchor, caret} to a field whenever either moves: what a peer's presence reads.
    // Read as it is, so a backwards selection keeps its direction.
    void publish_caret(core::Field<Range>& caret);
    // Where the caret is, once after each move: for the scroll areas around an editor taller than they are.
    std::optional<core::Rect> caret_to_reveal();

    // The completions open under the caret, best first, and the one picked.
    struct Completing {
        std::vector<Completion> items;
        std::size_t selected = 0;
        std::optional<std::pair<float, float>> widths{};   // of the longest label and detail, once drawn
    };
    [[nodiscard]] const std::optional<Completing>& completing() const { return completing_; }
    [[nodiscard]] core::Rect completion_rect() const { return list_; }   // where the list was drawn
    void set_completer(Completer source) { options_.complete = std::move(source); }
    // A source set on the document completes every editor of it; one set here wins.
    [[nodiscard]] bool has_completer() const;
    void close_completion() { completing_.reset(); completion_wanted_.reset(); }
    // The open list, in the view's coordinates: under the word's line, or above it when `room`, the window in
    // these coordinates, ends before. A click on a row takes it. What the document says about the one picked is beside it.
    void draw_completions(render::DrawList& dl, core::Rect room, const ui::Theme& theme);
    [[nodiscard]] core::Rect completion_about_rect() const { return about_rect_; }   // where that was drawn; empty: nowhere
    [[nodiscard]] bool completions_scroll() const;   // the open list, or what is beside it, has more than it shows
    // The document's CallHint, above its line, in a view as large as `window`: it may reach above the view.
    void draw_call_hint(render::DrawList& dl, core::Size window, const ui::Theme& theme);
    [[nodiscard]] bool has_call_hint() const { return doc_.call_hint().has_value(); }
    [[nodiscard]] core::Rect call_hint_rect() const { return call_hint_; }   // where it was drawn; empty when it was not
    [[nodiscard]] float completion_row_height() const { return 1.5f * options_.view.size; }

    // The find bar, open or not (empty: closed). No query: the selection when within one line, else
    // the last query. The toggles and the replacement come back as they were; the replace row only with `replace`. `replace` is ignored in a read-only editor.
    void open_find(std::optional<std::string> query = std::nullopt, bool replace = false) override;
    void step_find(int direction) override;   // opens the bar when closed
    // The toggles the bar starts with (and has now, when open).
    void set_find_options(FindOptions options);
    void close_find() override;
    void edit_lines(LineEdit what) override;
    void go_to_bracket(bool select) override;
    // The document's suggestion, when it is drawn here (`focused`), and whether one is.
    void show_suggestion(bool focused);
    [[nodiscard]] bool suggesting() const { return view.marks && !view.marks->suggestion.empty(); }
    [[nodiscard]] const std::optional<FindBar>& find_bar() const { return find_; }
    void focus_find(FindBar::Focus focus);   // which box (or the text) gets the keys while the bar is open

    // The bar's parts, as drawn last by draw_find_bar (view coordinates). A press on a box focuses
    // it, a press on a button does what the button says; a press anywhere in the bar stays in it.
    enum class FindPart { query, replacement, case_sensitive, whole_word, fuzzy, count, previous, next, close,
                          replace_one, replace_all };
    // Top right of the view, 8 px from the top and the right edge (left of the minimap): one row,
    // two with the replace row. Nothing while the bar is closed.
    void draw_find_bar(render::DrawList& dl, core::Size view_size, const ui::Theme& theme);
    [[nodiscard]] core::Rect find_bar_rect() const { return find_ ? find_rect_ : core::Rect{}; }
    [[nodiscard]] core::Rect find_part_rect(FindPart part) const;   // empty when not shown
    // Alt+C, Alt+W, Alt+Z in a box of the bar: the option toggles, though a Mac types a character too.
    [[nodiscard]] bool runs_find_command(const input::KeyPress& k) const;
    // True once after the bar's drawing scrolled the view to uncover the match: draw again.
    [[nodiscard]] bool take_view_moved() { return std::exchange(view_moved_, false); }

    // The pointer's shape at the last mouse move: a hand over what a click acts on (a link, with Ctrl held a web address
    // too, a triangle, a hidden part, a line kept at the top, a margin text, the numbers when a click there is heard), the
    // arrow over the minimap, the rest of the gutter and the find bar, the text beam over the text.
    [[nodiscard]] ui::CursorShape cursor() const { return over_bar_ && find_ ? ui::CursorShape::Default : cursor_; }

    // What the pointer rests on: the document's hover source, asked once the pointer has stayed
    // still for a moment. Empty: nothing to show.
    [[nodiscard]] const std::string& hover_text() const { return hover_text_; }
    [[nodiscard]] core::Point hover_pointer() const { return hover_pointer_; }
    void hover_tick(std::chrono::steady_clock::time_point now);
    // When the pointer's rest asks the source, so the frame loop can wake for it.
    [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> hover_wake() const;
    void hover_clear();
    // The tooltip, at the pointer: the text, or the document the hover format made of it.
    void draw_hover(render::DrawList& dl, core::Size window, const ui::Theme& theme);
    // The tooltip is up and longer than it shows: the wheel scrolls it, not the text.
    [[nodiscard]] bool hover_scrolls() const;

private:
    Document& doc_;
    EditorOptions options_;
    Position caret_{}, anchor_{};
    float column_x_ = -1.f;    // where up and down aim; -1: the caret's own x
    bool dragging_ = false;
    // A caret with what belongs to it; the main one lies in the members above while the others wait here.
    struct Cursor {
        Position caret{}, anchor{};
        float column_x = -1.f;
        std::vector<std::size_t> own_closers{};
        std::size_t own_closers_block = 0;
        [[nodiscard]] Position begin() const { return std::min(caret, anchor); }
        [[nodiscard]] Position end() const { return std::max(caret, anchor); }
    };
    std::vector<Cursor> others_;
    std::vector<SnippetStops> snippets_;   // those being filled, one put in another's stop after it
    core::Connection follow_snippets_;
    void insert_snippet(std::string_view source, const std::function<Range()>& over);
    void fill_snippet(SnippetStops stops);
    void select_stop();
    void end_snippets();
    bool snippet_key(const input::KeyPress& k);
    bool at_each_ = false;        // an edit goes from caret to caret: nothing is shown before its end
    bool edited_ = false;         // ... and changed the document
    bool whole_words_ = false;    // the word at the caret was picked: the next ones are whole words too
    std::optional<Position> box_from_;   // the corner of a box being dragged
    [[nodiscard]] Cursor main_cursor() const { return {caret_, anchor_, column_x_, own_closers_, own_closers_block_}; }
    void use(Cursor c);
    void one_caret();
    void add_cursor(Cursor c);           // it becomes the main one
    void toggle_cursor(Position at);
    void join_cursors();                 // those that met become one
    void at_each(const std::function<void(std::size_t)>& act);
    [[nodiscard]] std::size_t cursors_in_order(std::vector<Cursor>& all);   // all of them; which is the main one
    void add_caret_beside(int direction);
    bool pick_words();
    void add_next_match();
    void add_every_match();
    void select_box(core::Point to);
    void type_at_each(std::string_view text);
    void paste(std::string_view text);
    bool key_at_each(const input::KeyPress& k, const ui::Clipboard* clipboard);
    void replayed();
    ui::CursorShape cursor_ = ui::CursorShape::Text;
    bool over_bar_ = false;   // the pointer is over the find bar
    // A press on a link, kept until its release (a click) or a drag past the slop (a selection).
    struct LinkPress {
        core::Point at;
        std::string target;
    };
    std::optional<LinkPress> link_press_;
    bool dragging_map_ = false;    // a press in the minimap: moving scrolls, not selects
    const ui::UrlOpener* opener_ = nullptr;   // the last event's
    std::string preedit_;          // an input method's composition, shown at the caret
    std::size_t preedit_caret_ = 0;
    core::Field<Range>* caret_field_ = nullptr;   // where publish_caret() sends {anchor, caret}
    core::Connection follow_;
    core::Connection completion_refresh_;   // the document's source has new completions
    core::Connection about_refresh_;        // the document's source knows more of the completion picked
    core::Connection hover_refresh_;        // the document's source has the hover text
    core::Connection folds_;                // a section closed over the caret
    void leave_closed_section();
    std::optional<Position> revealed_caret_;
    std::optional<Position> reported_caret_;   // the last caret on_caret fired with
    std::optional<Range> reported_selection_;  // as last told the document: another view may have told it another since
    std::size_t reported_others_ = 0;          // ... and how many others there were
    std::optional<Completing> completing_;
    // Where a source that answers later (a language server) was last asked, and whether by Ctrl+Space:
    // its refresh opens the list only while the caret is still there.
    struct CompletionAsk { Position at; bool asked; };
    std::optional<CompletionAsk> completion_wanted_;
    std::vector<std::size_t> own_closers_;   // the closing characters it added around the caret, by their distance to the line's end
    std::size_t own_closers_block_ = 0;
    std::optional<FindBar> find_;
    core::Rect find_rect_{};
    bool uncover_match_ = false;   // a match was selected and the bar's place may not be known yet
    bool view_moved_ = false;
    std::vector<std::pair<FindPart, core::Rect>> find_parts_;
    bool find_short_ = false;   // "All" for "Replace all": a narrow view
    const ui::TextMeasurer* find_measurer_ = nullptr;   // what drew the bar: a click in a box lands by it
    FindBar closed_find_;   // the bar as it was last closed (no matches): reopening restores it
    core::Rect list_{};             // where the list was drawn
    std::size_t list_first_ = 0;    // its first row shown
    std::optional<Position> hover_at_;       // the position the pointer rests on
    enum class HoverPlace { text, gutter, margin };
    HoverPlace hover_place_ = HoverPlace::text;   // beside the text, hover_at_ is the line's start
    core::Point hover_pointer_{};            // where the pointer is, for the tooltip
    std::optional<FindPart> hover_part_;     // the bar's button the pointer rests on: its tip shows once the rest ends
    std::optional<Position> hover_asked_;    // the position last asked about
    bool hover_again_ = false;               // its answer has come: to be asked once more
    std::string hover_text_{};               // what the source answered
    std::chrono::steady_clock::time_point hover_due_{};   // when the rest ends and the source is asked
    // The formatted hover and the view drawing it: made once per answer.
    struct HoverCard {
        Document doc;
        View view;
        HoverCard(const HoverFormat& format, std::string_view text);
        bool turn(core::DY wheel);
        [[nodiscard]] bool scrolls() const;
        void draw(render::DrawList& dl, core::Rect r, core::Size text, const ui::Theme& theme);
    };
    std::unique_ptr<HoverCard> hover_card_;
    std::optional<Completion> about_of_{};   // the completion last asked about
    std::unique_ptr<HoverCard> about_;       // what was answered
    core::Rect about_rect_{};
    void ask_about();
    void draw_about(render::DrawList& dl, core::Rect room, const ui::Theme& theme);
    [[nodiscard]] bool list_scrolls() const { return completing_ && completing_->items.size() > most_rows; }
    static constexpr std::size_t most_rows = 8;   // of the completions shown at once
    core::Rect call_hint_{};
    bool end_call_hint();   // whether there was one

    bool key(const input::KeyPress& k, const ui::Clipboard* clipboard);
    bool mouse_button(const input::MouseButton& b);
    bool margin_press(const input::MouseButton& b);
    bool right_press(core::Point at);
    struct Link { std::string target; Range range; bool plain = false; };   // plain: an address in the text, no link of the document's
    [[nodiscard]] const Span* link_span(Position at) const;
    std::optional<std::string> link_at(core::Point p);   // the target of the link under p, if a click follows it
    std::optional<Link> address_at(core::Point p);       // what Ctrl+click opens: a link, or an address in the text
    void follow_link(const std::string& target);
    void open_address(const std::string& target) const;
    bool underline_address(const input::MouseMove& m);   // whether what is underlined changed
    bool page_key(const input::KeyPress& k, const ui::Clipboard* clipboard);
    bool release_link(core::Point at);                   // a click if it stayed within the slop
    [[nodiscard]] ui::CursorShape cursor_at(core::Point p);
    bool mouse_move(const input::MouseMove& m);
    bool drag_link(core::Point at);                      // past the slop the press becomes a selection
    void type(std::string_view text);
    void erase(Range r);
    void erase_beside(Range r);
    void enter();
    void new_line();             // Enter, with the margin code wants
    bool continue_list();        // Enter in a Markdown list or quote; false: it is in none
    [[nodiscard]] bool deepens_item() const;
    void indent(bool more);
    bool erase_step();           // Backspace in a margin of spaces
    bool type_pair(std::string_view text);   // whether it was a bracket or a quote, dealt with
    bool surround(char typed);
    bool erase_pair();
    bool before_own_closer();
    [[nodiscard]] std::size_t to_line_end() const;
    void align_closer();         // after a closing bracket was typed first on its line
    [[nodiscard]] Position line_start();
    bool copy(const ui::Clipboard* clipboard) const;

    Position clamp(Position p) const;
    Position clamp_after(Position p, const Change& c) const;   // a change elsewhere: shift, then clamp
    Position next_char(Position p) const;
    Position prev_char(Position p) const;
    Position next_word(Position p) const;
    Position prev_word(Position p) const;
    Range word_at(Position p) const;
    [[nodiscard]] std::string suggested() const;
    bool suggestion_key(const input::KeyPress& k);
    std::vector<Range> bracket_pair();
    std::optional<Position> open_bracket();
    std::optional<Position> bracket_ending(Position from, bool forward, std::string_view raises, std::string_view lowers, int depth, bool quoted);
    void toggle(Style s);
    void markdown_shortcut();
    bool leave_block();          // Backspace at the start of a heading, quote or list item
    void continue_block(bool at_start);   // after Enter: what the new block becomes
    void move(Position to, bool extend);   // a caret jump: the next typing starts a new undo step
    void show();
    void tell_caret();                           // the view's marks follow the caret, and it scrolls to it
    void tell_selection();                       // on_selection, when what is selected is another
    std::string ask_text_hover() const;
    std::string ask_gutter_hover() const;
    std::string ask_hover() const;
    [[nodiscard]] HoverPlace place_of(core::Point p) const;
    bool hover_holds(Position at) const;   // the same word as the one asked about
    bool hover_waits() const { return hover_at_ && (hover_again_ || hover_asked_ != hover_at_); }   // to be asked
    bool hover_moved(core::Point pointer); // the pointer rests on a new position (or not)
    void hover_rest(core::Point pointer);  // a new rest starts: the old answer goes, the source is asked after the delay
    View::Marks marks();
    Position word_start() const;          // where the word ending at the caret starts
    Range given_way_to(const Completion& c) const;   // the text around the caret that it replaces
    bool completion_key(const input::KeyPress& k);
    [[nodiscard]] bool after_an_opening() const;   // what the document completes after ends at the caret
    void bring_pick_in_sight();
    void follow_source();
    void take(std::size_t item);
    bool completion_click(const input::MouseButton& b);
    bool find_click(const input::MouseButton& b);
    [[nodiscard]] std::optional<FindPart> find_part_at(core::Point at) const;
    bool find_hover(core::Point at);   // the pointer moved over the bar; whether what is shown changed
    [[nodiscard]] static std::string find_tip(FindPart part);   // a button's name and key; empty for a box or the count
    [[nodiscard]] bool in_find_box() const { return find_ && find_->focus != FindBar::Focus::text; }
    void find_press(FindPart part, core::Point at);
    void find_replace(bool all);
    bool find_text_key(const input::KeyPress& k);   // the find shortcuts from the text
    bool find_key(const input::KeyPress& k, const ui::Clipboard* clipboard);   // a key while a box of the bar has the focus
    bool find_option_key(const input::KeyPress& k);
    bool find_replace_key(const input::KeyPress& k);
    bool find_box_key(const input::KeyPress& k, const ui::Clipboard* clipboard);
    void find_type(std::string_view text);
    void find_step(int direction);
    void find_search();       // matches found again for the query, the first from the selection on
    void select_match();      // the current match becomes the selection, in sight and clear of the bar
    bool uncover_match();     // scrolls the view when the bar is over the caret's line; whether it did
    ui::TextEdit* find_box();
};

} // namespace prism::text
