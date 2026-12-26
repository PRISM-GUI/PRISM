#include <prism/text/editor.hpp>

#include <prism/core/utf8.hpp>
#include <prism/delegates/text_delegates.hpp>
#include <prism/text/fuzzy.hpp>
#include <prism/text/line_edits.hpp>
#include <prism/text/pairs.hpp>
#include <prism/text/web_address.hpp>
#include <prism/ui/layout.hpp>
#include <prism/ui/shortcut.hpp>
#include <prism/ui/text_metrics.hpp>
#include <prism/ui/tooltip.hpp>
#include <prism/ui/text_segmentation.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <span>
#include <string>
#include <variant>

namespace prism::text {

namespace keys = input::keys;
namespace mods = input::mods;

constexpr float sideways_step = 40.f;   // px per wheel step sideways

namespace {
bool is_blank(std::string_view s) {
    return std::ranges::all_of(s, [](char c) { return c == ' ' || c == '\t' || c == '\n'; });
}
std::string_view leading_space(std::string_view s) {
    return s.substr(0, s.find_first_not_of(" \t") == std::string_view::npos ? s.size() : s.find_first_not_of(" \t"));
}
// Where the run of word characters (or of the others) starting at byte i ends, going on.
std::size_t skip_forward(std::string_view t, std::size_t i, bool word) {
    while (i < t.size() && is_word_at(t, i) == word) i = core::utf8::next(t, i);
    return i;
}
// The same going back from byte i.
std::size_t skip_back(std::string_view t, std::size_t i, bool word) {
    while (i > 0 && is_word_before(t, i) == word) i = core::utf8::prev(t, i);
    return i;
}
// How long the pointer stays still before the hover source is asked.
constexpr auto hover_delay = std::chrono::milliseconds(500);
constexpr float hover_wheel_step = 60.f;   // pixels a wheel notch scrolls its card
constexpr float list_wheel_rows = 3.f;     // a wheel notch scrolls them by
constexpr float list_most_width = 44.f;    // in heights of a letter

std::optional<std::string_view> typed_or_pasted(const input::InputEvent& ev) {
    if (const auto* t = std::get_if<input::TextInput>(&ev)) return t->text;
    if (const auto* p = std::get_if<input::Paste>(&ev)) return p->text;
    return std::nullopt;
}
} // namespace

Editor::Editor(Document& doc, EditorOptions options) : view(doc, options.view), doc_(doc), options_(std::move(options)) {
    // An edit made elsewhere (a reload, an assign, a peer's edit) may leave the caret past the end,
    // or above the blocks it added or removed: a caret at or after them moves with their count.
    follow_ = doc_.on_change().connect([this](const Change& c) {
        caret_ = clamp_after(caret_, c);
        anchor_ = clamp_after(anchor_, c);
        edited_ = true;
        if (!at_each_) {
            for (Cursor& o : others_) {
                o.caret = clamp_after(o.caret, c);
                o.anchor = clamp_after(o.anchor, c);
            }
            join_cursors();
        }
        completing_.reset();   // the editor's own typing opens it again, for the new word
        completion_wanted_.reset();
        if (find_) refresh_keep(*find_, doc_, c);
        if (!at_each_) view.marks = marks();
    });
    completion_refresh_ = doc_.on_completion_refresh().connect([this] {
        if (completing_) follow_source();
        else if (completion_wanted_ && completion_wanted_->at == caret_) complete(completion_wanted_->asked);
    });
    about_refresh_ = doc_.on_completion_about_refresh().connect([this] { about_of_.reset(); });
    hover_refresh_ = doc_.on_hover_refresh().connect([this] {
        if (!hover_at_) return;
        hover_asked_.reset();
        hover_due_ = std::chrono::steady_clock::now();
    });
    folds_ = doc_.on_folds_change().connect([this] { leave_closed_section(); });
    if (options_.page) {
        view.marks = marks();
        return;
    }
    auto kept = doc_.take_find();
    if (kept.bar) closed_find_ = *kept.bar;
    if (kept.bar && kept.open) find_ = closed_find_;
    view.marks = marks();
    tell_caret();   // not show(): a caret nobody placed opens no fold
    doc_.add_caret_host(this);   // last: a caret waiting for this editor moves a finished one
    if (find_) {
        refresh(*find_, doc_, selection().begin);
        view.marks = marks();
    }
}

// The caret goes to the end of the section's first line: typing there is seen.
void Editor::leave_closed_section() {
    std::erase_if(others_, [&](const Cursor& o) { return doc_.fold_at(o.caret.block) != nullptr; });
    const Fold* f = doc_.fold_at(caret_.block);
    if (!f || !f->of_section) return;
    caret_ = anchor_ = {f->first - 1, doc_[f->first - 1].text.size()};
    view.marks = marks();
    tell_caret();
}

Editor::~Editor() {
    if (options_.page) return;
    const bool open = find_.has_value();
    FindBar kept = open ? std::move(*find_) : closed_find_;
    kept.matches.clear();
    kept.more = false;
    kept.current.reset();
    doc_.keep_find({std::make_shared<FindBar>(std::move(kept)), open});
    doc_.remove_caret_host(this);
}

// Whole lines put where the caret is push it down; another text, it stays before.
// simplify: a caret inside the text that went keeps its byte; upgrade: ycpp sticky positions, which move with the text itself.
Position Editor::clamp_after(Position p, const Change& c) const {
    if (const auto& e = doc_.edit_told(); e && (p <= e->begin || p >= e->old_end))
        return clamp(moved_by(*e, p, e->new_end.byte == 0 && e->new_end.block > e->begin.block));
    const bool dropped = c.inserted == 0 && p.block >= c.first && p.block < c.first + c.removed;
    if (dropped) return clamp({c.first, 0});
    if (p.block >= c.first + c.removed) {
        if (c.inserted >= c.removed) p.block += c.inserted - c.removed;
        else p.block -= c.removed - c.inserted;
    }
    return clamp(p);
}

Position Editor::clamp(Position p) const {
    if (p.block >= doc_.size()) return doc_.end();
    return {p.block, std::min(p.byte, doc_[p.block].text.size())};
}

Position Editor::next_char(Position p) const {
    const auto& t = doc_[p.block].text;
    if (p.byte < t.size()) return {p.block, ui::next_grapheme(t, p.byte)};
    const auto next = doc_.shown_after(p.block);
    return next ? Position{*next, 0} : p;
}

Position Editor::prev_char(Position p) const {
    if (p.byte > 0) return {p.block, ui::prev_grapheme(doc_[p.block].text, p.byte)};
    const auto before = doc_.shown_before(p.block);
    return before ? Position{*before, doc_[*before].text.size()} : p;
}

// The end of the next word: spaces skipped, then the word.
Position Editor::next_word(Position p) const {
    const auto& t = doc_[p.block].text;
    if (p.byte >= t.size()) return next_char(p);
    return {p.block, skip_forward(t, skip_forward(t, p.byte, false), true)};
}

// The start of the previous word: spaces skipped back, then the word.
Position Editor::prev_word(Position p) const {
    if (p.byte == 0) return prev_char(p);
    const auto& t = doc_[p.block].text;
    return {p.block, skip_back(t, skip_back(t, p.byte, false), true)};
}

Range Editor::word_at(Position p) const {
    const auto& t = doc_[p.block].text;
    return {{p.block, skip_back(t, p.byte, true)}, {p.block, skip_forward(t, p.byte, true)}};
}

View::Marks Editor::marks() {
    auto brackets = options_.match_brackets ? bracket_pair() : std::vector<Range>{};
    std::ranges::sort(brackets, {}, &Range::begin);
    const std::span<const Range> hits = find_ ? std::span<const Range>{find_->matches} : std::span<const Range>{};
    std::vector<Range> highlights;
    highlights.reserve(brackets.size() + hits.size());
    std::vector<Range> others;
    for (const Cursor& o : others_) others.push_back({o.anchor, o.caret});
    std::ranges::merge(brackets, hits, std::back_inserter(highlights), {}, &Range::begin, &Range::begin);
    return {caret_, anchor_, std::move(highlights), in_find_box() ? std::string{} : preedit_, preedit_caret_, std::move(others), !options_.page};
}

void Editor::show() {
    if (at_each_) return;
    view.marks = marks();
    view.reveal(caret_);
    tell_caret();
}

void Editor::tell_caret() {
    if (options_.page) return;
    if (caret_field_) caret_field_->set(Range{anchor_, caret_});
    if (reported_caret_ != caret_ || reported_others_ != others_.size()) {
        reported_caret_ = caret_;
        reported_others_ = others_.size();
        doc_.on_caret().emit(caret_);   // what an app follows: a language server's definition, a status bar
    }
}

// The bracket at the caret (else just before it) and its match, counting nesting across blocks.
// Those in comments and strings pair among themselves, within one comment or string that goes on over the lines.
// simplify: gives up after a fixed number of blocks and of bytes, as editors do on huge files.
std::vector<Range> Editor::bracket_pair() {
    constexpr std::string_view open = "([{", close = ")]}";
    constexpr std::size_t max_blocks = 5000, max_bytes = 200'000;
    for (const Position p : {caret_, prev_char(caret_)}) {
        const auto& t = doc_[p.block].text;
        if (p.byte >= t.size()) continue;
        const char c = t[p.byte];
        const auto o = open.find(c), cl = close.find(c);
        if (o == std::string_view::npos && cl == std::string_view::npos) continue;
        const bool forward = o != std::string_view::npos;
        const char mine = c, other = forward ? close[o] : open[cl];
        const bool quoted = view.in_comment_or_string(p);
        int depth = 0;
        Position q = p;
        for (std::size_t blocks = 0, bytes = 0; blocks < max_blocks && bytes < max_bytes; ++bytes) {
            const auto& s = doc_[q.block].text;
            if (q.byte < s.size() && (s[q.byte] == mine || s[q.byte] == other) && view.in_comment_or_string(q) == quoted) {
                if (s[q.byte] == mine) ++depth;
                else if (--depth == 0)
                    return {{p, {p.block, p.byte + 1}}, {q, {q.block, q.byte + 1}}};
            }
            if (forward) {
                if (q.byte + 1 < s.size()) ++q.byte;
                else if (q.block + 1 < doc_.size() && (!quoted || view.continues(q.block + 1))) { q = {q.block + 1, 0}; ++blocks; }
                else break;
            } else {
                if (q.byte > 0) --q.byte;
                else if (q.block > 0 && (!quoted || view.continues(q.block))) { --q.block; q.byte = doc_[q.block].text.empty() ? 0 : doc_[q.block].text.size() - 1; ++blocks; }
                else break;
            }
        }
        // no match for this one: the bracket before the caret may have one
    }
    return {};
}

void Editor::set_caret(Position p, bool extend) {
    one_caret();
    caret_ = clamp(p);
    if (!extend) anchor_ = caret_;
    column_x_ = -1.f;
    show();
}

void Editor::jump_to(Range target) {
    set_caret(target.end);
    set_caret(target.begin, true);   // the name shows selected, the caret at its start
    view.show_jump(caret_);
}

void Editor::publish_caret(core::Field<Range>& caret) {
    caret_field_ = &caret;
    caret.set(Range{anchor_, caret_});
}

void Editor::move(Position to, bool extend) {
    doc_.break_undo_group();
    set_caret(to, extend);
}

void Editor::select_all() {
    one_caret();
    anchor_ = {0, 0};
    caret_ = doc_.end();
    view.marks = marks();   // not show(): the view stays where the user reads
    tell_caret();
}

void Editor::type(std::string_view text) {
    if (options_.read_only || text.empty()) return;
    const Range sel = selection();
    caret_ = anchor_ = doc_.replace(sel, text);
    column_x_ = -1.f;
    if (is_blank(text)) doc_.break_undo_group();   // a word typed is one undo step
    if (options_.rich && text == " ") markdown_shortcut();
    if (options_.auto_indent && text.size() == 1) align_closer();
    show();
}

// The Markdown that starts a paragraph, typed: the block becomes what it says, the markup goes.
void Editor::markdown_shortcut() {
    const std::size_t i = caret_.block;
    if (doc_[i].kind != BlockKind::paragraph) return;
    const std::string_view head = std::string_view(doc_[i].text).substr(0, caret_.byte);
    BlockKind kind = BlockKind::paragraph;
    int level = 0;
    std::string info;
    const std::size_t hashes = head.find_first_not_of('#');
    const std::size_t digits = head.find_first_not_of("0123456789");
    if (hashes >= 1 && hashes <= 6 && head.substr(hashes) == " ") { kind = BlockKind::heading; level = static_cast<int>(hashes); }
    else if (head == "- " || head == "* ") { kind = BlockKind::bullet; info = "\xE2\x80\xA2"; }
    else if (digits >= 1 && head.substr(digits) == ". ") { kind = BlockKind::ordered; info = std::string(head.substr(0, digits + 1)); }
    else if (head == "> ") kind = BlockKind::quote;
    else return;
    doc_.break_undo_group();
    doc_.erase({{i, 0}, {i, head.size()}});
    doc_.set_kind(i, kind, level, info);
    caret_ = anchor_ = {i, 0};
}

// After Enter split a block: the new line under a heading is a paragraph, a numbered item counts
// on. Enter at a heading's start pushed it down instead: the empty line left above is a paragraph.
void Editor::continue_block(bool at_start) {
    const std::size_t i = caret_.block;
    if (i == 0) return;
    const Block& before = doc_[i - 1];
    if (at_start && before.kind == BlockKind::heading) doc_.set_kind(i - 1, BlockKind::paragraph);
    else if (before.kind == BlockKind::heading) doc_.set_kind(i, BlockKind::paragraph);
    else if (before.kind == BlockKind::ordered)
        doc_.set_kind(i, BlockKind::ordered, before.level, std::to_string(std::atoi(before.info.c_str()) + 1) + ".");
}

bool Editor::leave_block() {
    const Block& b = doc_[caret_.block];
    if (b.kind == BlockKind::paragraph || b.kind == BlockKind::code || caret_ != anchor_ || caret_.byte != 0) return false;
    doc_.break_undo_group();
    doc_.set_kind(caret_.block, BlockKind::paragraph);
    show();
    return true;
}

// The selection, or the word at the caret, gets style s; if all of it has s already, loses it.
void Editor::toggle(Style s) {
    if (options_.read_only) return;
    const Range r = caret_ != anchor_ ? selection() : word_at(caret_);
    if (r.empty()) return;
    bool all = true;
    for (std::size_t i = r.begin.block; i <= r.end.block; ++i) {
        const std::size_t a = i == r.begin.block ? r.begin.byte : 0;
        const std::size_t z = i == r.end.block ? r.end.byte : doc_[i].text.size();
        if (a >= z) continue;
        const auto& spans = doc_[i].spans;
        all = all && std::ranges::any_of(spans, [&](const Span& sp) { return sp.style == s && sp.begin <= a && sp.end >= z; });
    }
    doc_.break_undo_group();
    if (all) doc_.unstyle(r, s);
    else doc_.style(r, s);
    doc_.break_undo_group();
    show();
}

void Editor::erase(Range r) {
    if (options_.read_only || r.empty()) return;
    doc_.erase(r);
    caret_ = anchor_ = r.begin;
    column_x_ = -1.f;
    show();
}

// Backspace and Delete against a fold open it: what goes must have been seen.
void Editor::erase_beside(Range r) {
    if (r.end.block > r.begin.block + 1) return doc_.open_fold(r.begin.block + 1);
    erase(r);
}

void Editor::enter() {
    if (options_.rich && (doc_[caret_.block].kind == BlockKind::bullet || doc_[caret_.block].kind == BlockKind::ordered) &&
        doc_[caret_.block].text.empty()) {
        doc_.break_undo_group();
        doc_.set_kind(caret_.block, BlockKind::paragraph);   // Enter on an empty item leaves the list
        return show();
    }
    const bool at_start = caret_.byte == 0 && caret_ == anchor_;
    doc_.break_undo_group();
    if (options_.auto_indent) return new_line();
    type("\n");
    if (options_.rich) continue_block(at_start);
}

void Editor::new_line() {
    const Range sel = selection();
    const std::string_view line = doc_[sel.begin.block].text;
    const std::string margin(leading_space(line.substr(0, sel.begin.byte)));
    const std::size_t last = line.substr(0, sel.begin.byte).find_last_not_of(" \t");
    const char before = last == std::string_view::npos ? '\0' : line[last];
    // A colon ends a sentence too: only where the language is code, which has comments to the line's end.
    const bool opens = closer_of(before) != '\0' || (before == ':' && view.highlighter() && !view.highlighter()->comment_marks().line.empty());
    if (sel.empty() && margin.size() == line.size()) anchor_ = {sel.begin.block, 0};   // no spaces left on an empty line
    if (!opens || view.in_comment_or_string({sel.begin.block, last})) return type("\n" + margin);
    const std::string deeper = "\n" + margin + (doc_.indent().tabs ? "\t" : std::string(static_cast<std::size_t>(doc_.indent().width), ' '));
    const std::string_view after = std::string_view(doc_[sel.end.block].text).substr(sel.end.byte);
    const std::size_t next = after.find_first_not_of(" \t");
    const bool closes = next != std::string_view::npos && closer_of(before) == after[next];
    if (!closes) return type(deeper);
    type(deeper + "\n" + margin);   // the closing bracket on its own line, the caret between
    const std::size_t inside = caret_.block - 1;
    set_caret({inside, doc_[inside].text.size()});
}

void Editor::align_closer() {
    const std::string_view line = doc_[caret_.block].text;
    if (caret_.byte == 0 || leading_space(line).size() != caret_.byte - 1 || !std::string_view(")]}").contains(line[caret_.byte - 1])) return;
    const auto pair = bracket_pair();
    if (pair.size() != 2 || pair[1].begin.block >= caret_.block || pair[0].begin != Position{caret_.block, caret_.byte - 1}) return;
    const std::string margin(leading_space(doc_[pair[1].begin.block].text));
    if (margin.size() >= caret_.byte - 1) return;   // written so on purpose, or right already
    doc_.replace({{caret_.block, 0}, {caret_.block, caret_.byte - 1}}, margin);
    caret_ = anchor_ = {caret_.block, margin.size() + 1};
    show();
}

void Editor::edit_lines(LineEdit what) {
    if (options_.read_only) return;
    const CommentMarks marks = view.highlighter() ? view.highlighter()->comment_marks() : CommentMarks{};
    const std::vector<Range> before = selections();
    std::vector<Range> after;
    at_each_ = true;
    doc_.break_undo_group();
    doc_.together(before, [&] {
        std::vector<Selection> all;
        for (const Range& r : before) all.push_back({r.begin, r.end});
        for (const Selection& s : text::edit_lines_each(doc_, std::move(all), what, marks)) after.push_back({s.anchor, s.caret});
        return after;
    });
    doc_.break_undo_group();
    at_each_ = false;
    set_selections(after);
}

void Editor::indent(bool more) {
    if (options_.read_only) return;
    if (!more) return edit_lines(LineEdit::unindent);
    const bool lines = std::ranges::any_of(selections(), [&](const Range& r) {
        const Position begin = std::min(r.begin, r.end), end = std::max(r.begin, r.end);
        return begin.block != end.block || (begin != end && begin.byte == 0 && end.byte == doc_[end.block].text.size());
    });
    if (lines) return edit_lines(LineEdit::indent);
    at_each([&](std::size_t) { type(indent_at(doc_, selection().begin)); });
}

bool Editor::erase_step() {
    const std::string_view margin = std::string_view(doc_[caret_.block].text).substr(0, caret_.byte);
    if (!options_.tab_inserts || doc_.indent().tabs || margin.empty() || margin.find_first_not_of(' ') != std::string_view::npos) return false;
    const auto width = static_cast<std::size_t>(doc_.indent().width);
    erase({{caret_.block, (caret_.byte - 1) / width * width}, caret_});
    return true;
}

// Home: the first word, or the line's very start when the caret is there already.
Position Editor::line_start() {
    const Position start = view.visual_line(caret_).begin;
    const Position word{caret_.block, leading_space(doc_[caret_.block].text).size()};
    return options_.auto_indent && start.byte == 0 && caret_ != word ? word : start;
}

bool Editor::copy(const ui::Clipboard* clipboard) const {
    if (const std::string text = selected_text(); clipboard && !text.empty()) clipboard->set_text(text);
    return false;
}

bool Editor::key(const input::KeyPress& pressed, const ui::Clipboard* clipboard) {
    const input::KeyPress k = input::editing_key(pressed);
    const bool shift = (k.mods & mods::shift) != 0;
    const bool word = (k.mods & mods::ctrl) != 0;
    const bool has_selection = caret_ != anchor_;
    if (mods::shortcut(k.mods)) {
        switch (k.key) {
        case keys::a: select_all(); return true;
        case keys::b: if (!options_.rich) break; toggle(Style::strong); return true;
        case keys::i: if (!options_.rich) break; toggle(Style::emphasis); return true;
        case keys::e: if (!options_.rich) break; toggle(Style::code); return true;
        case keys::c: return copy(clipboard);
        case keys::x: copy(clipboard); at_each([&](std::size_t) { erase(selection()); }); return true;
        case keys::z:
            if (options_.read_only) return false;
            if (shift ? doc_.redo() : doc_.undo()) replayed();
            return true;
        case keys::y:
            if (!options_.read_only && doc_.redo()) replayed();
            return true;
        default: break;
        }
    }
    switch (k.key) {
    case keys::left:
        if (has_selection && !shift) move(selection().begin, false);
        else move(word ? prev_word(caret_) : prev_char(caret_), shift);
        return true;
    case keys::right:
        if (has_selection && !shift) move(selection().end, false);
        else move(word ? next_word(caret_) : next_char(caret_), shift);
        return true;
    case keys::up:
    case keys::down:
    case keys::page_up:
    case keys::page_down: {
        const float x = column_x_ >= 0.f ? column_x_ : view.caret_x(caret_);
        const int page = std::max(1, static_cast<int>(view.viewport_h.raw() / (1.4f * options_.view.size)));
        const int lines = k.key == keys::up ? -1 : k.key == keys::down ? 1 : k.key == keys::page_up ? -page : page;
        move(view.step_lines(caret_, lines, x), shift);
        column_x_ = x;
        return true;
    }
    case keys::home: move(word ? Position{0, 0} : line_start(), shift); return true;
    case keys::end: move(word ? doc_.end() : view.visual_line(caret_).end, shift); return true;
    case keys::backspace:
        if (options_.rich && !options_.read_only && leave_block()) return true;
        if (has_selection) erase(selection());
        else if (!word && (k.mods & mods::gui) == 0 && (erase_pair() || erase_step())) return true;
        else if ((k.mods & mods::gui) != 0 && caret_.byte > 0) erase_beside({{caret_.block, 0}, caret_});   // Cmd: to the line's start
        else erase_beside({word ? prev_word(caret_) : prev_char(caret_), caret_});
        return true;
    case keys::delete_:
        if (has_selection) erase(selection());
        else erase_beside({caret_, word ? next_word(caret_) : next_char(caret_)});
        return true;
    case keys::enter: if (options_.read_only) return false; enter(); return true;
    case keys::tab: if (!options_.tab_inserts) return false; indent(!shift); return true;
    case keys::escape: if (!has_selection) return false; move(caret_, false); return true;
    default: return false;
    }
}

// simplify: a fixed slop in logical pixels, not the platform's own setting; add that when a
// backend reports it.
constexpr float link_click_slop = 4.f;

constexpr std::uint16_t modifier_keys = input::mods::shift | input::mods::ctrl | input::mods::alt | input::mods::gui;

namespace {
bool within_slop(core::Point a, core::Point b) {
    return std::abs(a.x.raw() - b.x.raw()) <= link_click_slop && std::abs(a.y.raw() - b.y.raw()) <= link_click_slop;
}
} // namespace

std::optional<std::string> Editor::link_at(core::Point p) {
    if (view.in_gutter(p) || view.below_text(p)) return std::nullopt;
    const Span* link = link_span(view.hit(p));
    const bool followed = link && (doc_.link_click() || (options_.read_only && is_web_address(link->target)));
    return followed ? std::optional{link->target} : std::nullopt;
}

const Span* Editor::link_span(Position at) const {
    const auto& spans = doc_[at.block].spans;
    const auto link = std::ranges::find_if(spans, [&](const Span& s) { return s.style == Style::link && s.begin <= at.byte && at.byte < s.end; });
    return link == spans.end() ? nullptr : &*link;
}

std::optional<Editor::Link> Editor::address_at(core::Point p) {
    if (view.in_gutter(p) || view.below_text(p)) return std::nullopt;
    const Position at = view.hit(p);
    if (const Span* link = link_span(at); link && (doc_.link_click() || is_web_address(link->target)))
        return Link{link->target, {{at.block, link->begin}, {at.block, link->end}}};
    const auto& text = doc_[at.block].text;
    const auto found = web_address_at(text, at.byte);
    if (!found) return std::nullopt;
    return Link{text.substr(found->first, found->second - found->first), {{at.block, found->first}, {at.block, found->second}}, true};
}

void Editor::follow_link(const std::string& target) {
    if (const LinkClick click = doc_.link_click()) return click(doc_, target);   // a copy: the callback may replace itself
    open_address(target);
}

void Editor::open_address(const std::string& target) const {
    if (opener_ && is_web_address(target)) opener_->open(target);
}

bool Editor::underline_address(const input::MouseMove& m) {
    const auto address = mods::shortcut(m.mods) ? address_at(m.position) : std::nullopt;
    const auto range = address ? std::optional{address->range} : std::nullopt;
    if (range) over_link_ = true;
    return std::exchange(view.underlined, range) != range;
}

bool Editor::release_link(core::Point at) {
    if (!link_press_) return false;
    const auto press = std::exchange(link_press_, std::nullopt);
    if (!within_slop(press->at, at)) {
        move(view.hit(press->at), false);
        caret_ = view.hit(at);
        show();
        return true;
    }
    follow_link(press->target);
    return true;
}

bool Editor::drag_link(core::Point at) {
    if (!link_press_) return false;
    if (within_slop(link_press_->at, at)) return true;
    move(view.hit(link_press_->at), false);
    link_press_.reset();
    dragging_ = true;
    return false;
}

// So that the context menu opening next acts on what is under the pointer; the selection stays for a menu that uses it.
bool Editor::right_press(core::Point at) {
    if (options_.page || view.in_minimap(at)) return false;
    const Position p = view.hit(at);
    const auto holds = [p](const Range& r) {
        return r.begin != r.end && std::min(r.begin, r.end) <= p && p <= std::max(r.begin, r.end);
    };
    if (std::ranges::any_of(selections(), holds)) return false;
    move(p, false);
    return true;
}

// The column of margin texts is no place for a caret or a breakpoint, whoever listens.
bool Editor::margin_press(const input::MouseButton& b) {
    if (!view.in_margin(b.position)) return false;
    const GutterClick click = doc_.margin_click();   // a copy: the callback may replace itself
    if (click && b.clicks <= 1 && view.margin_text_under(b.position)) click(doc_, view.hit(b.position).block);
    return true;
}

bool Editor::mouse_button(const input::MouseButton& b) {
    if (b.button == input::buttons::right && b.pressed) return right_press(b.position);
    if (b.button != input::buttons::left) return false;
    if (!b.pressed) {
        const bool several = (dragging_ || box_from_) && !others_.empty();
        dragging_ = dragging_map_ = false;
        box_from_.reset();
        if (several) {
            join_cursors();
            show();
        }
        return release_link(b.position) || several;
    }
    link_press_.reset();
    if (view.in_minimap(b.position)) {   // the minimap scrolls; the caret stays where it is
        view.minimap_press(b.position);
        dragging_map_ = true;
        return true;
    }
    if (const auto fold = view.fold_row_at(b.position)) {
        doc_.open_fold(*fold);
        return true;
    }
    if (const auto head = view.section_under(b.position); head && !link_at(b.position)) {
        doc_.toggle_section(*head);
        if (b.position.y.raw() < 0.f) view.reveal({*head, 0});   // pressed where it is kept at the top
        return true;
    }
    if (doc_.phantom_click())
        if (const auto hit = view.phantom_at(b.position)) {   // a header word: no caret, no selection
            if (b.clicks <= 1) {
                const PhantomClick click = doc_.phantom_click();   // a copy: the callback may replace itself
                click(hit->tag, hit->word, hit->text);
            }
            return true;
        }
    if (margin_press(b)) return true;
    if (doc_.gutter_click() && view.in_gutter(b.position)) {   // a debugger's toggle: no caret, no selection
        if (b.clicks <= 1 && !view.below_text(b.position)) {
            const GutterClick click = doc_.gutter_click();   // a copy: the callback may replace itself
            click(doc_, view.hit(b.position).block);
        }
        return true;
    }
    if (b.clicks <= 1 && !(b.mods & modifier_keys))
        if (auto target = link_at(b.position)) {   // a click follows it; a drag selects (drag_link)
            link_press_ = LinkPress{b.position, std::move(*target)};
            return true;
        }
    const Position at = view.hit(b.position);
    const bool alt = (b.mods & mods::alt) != 0 && !mods::shortcut(b.mods);
    if (alt && (b.mods & mods::shift) != 0) {
        box_from_ = anchor_;
        select_box(b.position);
        return true;
    }
    if (b.clicks >= 2 && !alt) one_caret();
    if (b.clicks == 2) {
        const Range w = word_at(at);
        anchor_ = w.begin;
        caret_ = w.end;
        show();
    } else if (b.clicks >= 3) {
        anchor_ = {at.block, 0};
        caret_ = {at.block, doc_[at.block].text.size()};
        show();
    } else if (mods::shortcut(b.mods)) {
        if (const auto address = address_at(b.position)) {
            address->plain ? open_address(address->target) : follow_link(address->target);
            return true;
        }
        move(at, false);
        doc_.on_follow().emit(at);
    } else if (alt) {
        toggle_cursor(at);
        dragging_ = true;
    } else {
        move(at, (b.mods & mods::shift) != 0);
        dragging_ = true;
    }
    return true;
}

namespace {
bool moves_in_list(std::int32_t key) {
    return key == keys::up || key == keys::down || key == keys::page_up || key == keys::page_down || key == keys::enter || key == keys::tab;
}
} // namespace

bool Editor::taken_by_application(const input::InputEvent& ev) {
    const KeyHandler handler = doc_.key_handler();   // a copy: it may set another
    if (!handler || in_find_box()) return false;
    const auto* k = std::get_if<input::KeyPress>(&ev);
    if (k ? ui::pressed_text(*k).empty() || (completing_ && moves_in_list(k->key)) : !typed_or_pasted(ev)) return false;
    doc_.note_active(this);
    if (!handler(ev)) return false;
    if (k && k->key == keys::escape) {
        close_completion();
        end_call_hint();
        end_snippets();
    }
    return true;
}

bool Editor::handle(const input::InputEvent& ev, const ui::Clipboard* clipboard, const ui::UrlOpener* opener) {
    opener_ = opener;
    if (!options_.page && (std::holds_alternative<input::KeyPress>(ev) || std::holds_alternative<input::TextInput>(ev)
        || std::holds_alternative<input::MouseButton>(ev)))
        doc_.note_active(this);
    if (auto* k = std::get_if<input::KeyPress>(&ev)) {
        if (find_text_key(*k)) return true;
        if (in_find_box()) return find_key(*k, clipboard);
        if (options_.page) return page_key(*k, clipboard);
        if (k->key == keys::space && (k->mods & mods::ctrl) && has_completer()) { complete(true); return true; }
        if (completing_ && completion_key(*k)) return true;
        if (k->key == keys::escape && end_call_hint()) return true;
        if (snippet_key(*k)) return true;
        const bool narrowing = completing_ && k->key == keys::backspace && !(k->mods & mods::ctrl);
        completing_.reset();
        completion_wanted_.reset();
        const bool changed = key_at_each(*k, clipboard);
        if (narrowing) complete(false);
        return changed || narrowing;
    }
    if (const auto text = typed_or_pasted(ev); text && in_find_box()) {
        find_type(*text);
        return true;
    }
    if (options_.page && typed_or_pasted(ev)) return false;
    if (auto* t = std::get_if<input::TextInput>(&ev)) {
        preedit_.clear();
        type_at_each(t->text);
        if (!t->text.empty() && is_word_before(t->text, t->text.size())) complete(false);
        else if (after_an_opening() && !view.in_comment_or_string({caret_.block, caret_.byte - 1})) complete(true);   // no end of a sentence
        show();
        return !options_.read_only;
    }
    if (auto* c = std::get_if<input::Composition>(&ev)) {
        if (options_.read_only && !in_find_box()) return false;
        // The input method's caret, used only when it lands between characters (platforms count
        // it in characters or in bytes); else after the composition, as TextArea does.
        preedit_ = core::utf8::sanitize(c->text);
        const auto start = static_cast<std::size_t>(c->start);
        preedit_caret_ = c->start >= 0 && start <= preedit_.size() && core::utf8::snap(preedit_, start) == start
                             ? start : preedit_.size();
        show();
        return true;
    }
    if (auto* p = std::get_if<input::Paste>(&ev)) {
        doc_.break_undo_group();
        paste(p->text);
        doc_.break_undo_group();
        return !options_.read_only;
    }
    if (auto* drop = std::get_if<input::TextDrop>(&ev)) {   // the text follows as a Paste
        if (options_.read_only || in_find_box()) return false;
        completing_.reset();
        preedit_.clear();
        move(view.hit(drop->position), false);
        return true;
    }
    if (auto* b = std::get_if<input::MouseButton>(&ev)) {
        hover_clear();   // a click is not a rest
        if (completion_click(*b)) return true;
        completing_.reset();
        if (find_click(*b)) return true;
        if (find_ && b->pressed) find_->focus = FindBar::Focus::text;
        input::MouseButton there = *b;
        if (b->pressed) there.position = view.on_its_line(b->position);
        return mouse_button(there);
    }
    if (auto* w = std::get_if<input::MouseScroll>(&ev); w && w->dy.raw() != 0.f && hover_scrolls())
        return hover_card_->turn(w->dy);
    if (auto* w = std::get_if<input::MouseScroll>(&ev); w && w->dy.raw() != 0.f && completing_ && about_ && about_rect_.contains(w->position))
        return about_->turn(w->dy);
    if (auto* w = std::get_if<input::MouseScroll>(&ev); w && w->dy.raw() != 0.f && list_scrolls()) {
        const float rows = static_cast<float>(list_first_) - w->dy.raw() * list_wheel_rows;
        list_first_ = static_cast<std::size_t>(std::clamp(rows, 0.f, static_cast<float>(completing_->items.size() - most_rows)));
        return true;
    }
    if (auto* w = std::get_if<input::MouseScroll>(&ev); w && w->dx.raw() != 0.f && !doc_.wrap().value_or(options_.view.wrap)) {
        view.scroll_sideways(w->dx.raw() * sideways_step);   // up and down: the tree scrolls the view
        return true;
    }
    if (auto* m = std::get_if<input::MouseMove>(&ev)) {
        input::MouseMove there = *m;
        if ((m->buttons & input::buttons::left_mask) == 0) there.position = view.on_its_line(m->position);
        return mouse_move(there);
    }
    return false;
}

bool Editor::page_key(const input::KeyPress& k, const ui::Clipboard* clipboard) {
    if (caret_ == anchor_ && !(mods::shortcut(k.mods) && k.key == keys::a)) return false;
    const bool extends = (k.mods & mods::shift) != 0 && k.key != keys::enter && k.key != keys::tab;
    const bool command = mods::shortcut(k.mods) && (k.key == keys::a || k.key == keys::c);
    return (extends || command || k.key == keys::escape) && key(k, clipboard);
}

// ---- The find bar ----

namespace {
std::optional<Range> one_line(Range r) {
    return r.begin != r.end && r.begin.block == r.end.block ? std::optional{r} : std::nullopt;
}
std::string_view first_line(std::string_view s) { return s.substr(0, s.find('\n')); }
bool alt_only(const input::KeyPress& k) { return (k.mods & mods::alt) && !(k.mods & mods::ctrl); }

std::optional<ui::TextEdit> box_edit(const ui::TextEdit& box, const input::KeyPress& k, const ui::Clipboard* clipboard) {
    if (k.key == keys::home || k.key == keys::end)
        return ui::text_edit::move_to(box, k.key == keys::home ? 0 : box.text.size(), (k.mods & mods::shift) != 0);
    if (auto copied_or_cut = ui::text_detail::clipboard_key(box, k, clipboard, true)) return copied_or_cut;
    return ui::text_detail::common_edit_key(box, k);
}
} // namespace

void Editor::open_find(std::optional<std::string> query, bool replace) {
    completing_.reset();
    preedit_.clear();
    const bool was_open = find_.has_value();
    if (!was_open) {
        find_ = closed_find_;
        find_->replacing = replace && !options_.read_only;
    } else {
        find_->replacing = find_->replacing || (replace && !options_.read_only);
    }
    auto& bar = *find_;
    bar.focus = FindBar::Focus::query;
    if (!query && was_open) {
        bar.query.anchor = 0;
        bar.query.cursor = bar.query.text.size();
        show();
        return;
    }
    if (!query) query = one_line(selection()) ? doc_.text(selection()) : bar.query.text;
    bar.query = {*query, query->size(), 0};
    find_search();
}

void Editor::step_find(int direction) {
    if (find_) return find_step(direction);
    const Range before = selection();
    open_find();
    const bool on_selection = find_->current && find_->matches[*find_->current] == before;
    if (direction < 0 || on_selection) find_step(direction);
}

void Editor::set_find_options(FindOptions options) {
    closed_find_.options = options;
    if (find_) find_->options = options;
}

void Editor::close_find() {
    if (!find_) return;
    closed_find_ = std::move(*find_);
    closed_find_.matches.clear();
    closed_find_.more = false;
    closed_find_.current.reset();
    find_.reset();
    show();
}

void Editor::focus_find(FindBar::Focus focus) {
    if (find_) find_->focus = focus;
}

ui::TextEdit* Editor::find_box() {
    return find_->focus == FindBar::Focus::replacement ? &find_->replacement : &find_->query;
}

void Editor::find_search() {
    refresh(*find_, doc_, selection().begin);
    select_match();
}

void Editor::select_match() {
    if (find_->current) {
        const Range m = find_->matches[*find_->current];
        one_caret();
        view.reveal_centred(m.end);
        anchor_ = m.begin;
        caret_ = m.end;
        column_x_ = -1.f;
        doc_.break_undo_group();
    }
    show();
    uncover_match_ = true;
    uncover_match();
}

bool Editor::uncover_match() {
    if (!find_ || find_rect_.extent.w.raw() <= 0.f || view.viewport_h.raw() <= 0.f) return false;
    uncover_match_ = false;
    const core::Rect from = view.caret_rect(anchor_), at = view.caret_rect(caret_);
    const float top = at.origin.y.raw(), bottom = top + at.extent.h.raw();
    const float bar_top = find_rect_.origin.y.raw(), bar_bottom = bar_top + find_rect_.extent.h.raw();
    const bool one_line = from.origin.y.raw() == top;
    const float left = one_line ? std::min(from.origin.x.raw(), at.origin.x.raw()) : at.origin.x.raw();
    const float right = one_line ? std::max(from.origin.x.raw(), at.origin.x.raw()) : at.origin.x.raw();
    const bool under = top < bar_bottom && bottom > bar_top && right >= find_rect_.origin.x.raw()
                       && left <= find_rect_.origin.x.raw() + find_rect_.extent.w.raw();
    if (!under) return false;
    const float scrolled = view.scroll.raw();
    view.scroll = core::DY{std::max(0.f, scrolled - (bar_bottom - top))};
    return view.scroll.raw() != scrolled;
}

void Editor::find_step(int direction) {
    step_from(*find_, doc_, selection(), direction);
    select_match();
}

void Editor::find_type(std::string_view text) {
    auto* box = find_box();
    preedit_.clear();
    *box = ui::text_edit::insert(*box, first_line(text), 0);
    if (find_->focus == FindBar::Focus::query) find_search();
}

bool Editor::find_text_key(const input::KeyPress& k) {
    if (mods::shortcut(k.mods) && (k.key == keys::f || k.key == keys::h)) {
        open_find(std::nullopt, k.key == keys::h);
        return true;
    }
    if (!find_) return false;
    if (k.key == keys::f3) { find_step((k.mods & mods::shift) ? -1 : 1); return true; }
    if (k.key == keys::escape && find_->focus == FindBar::Focus::text && !completing_) { close_find(); return true; }
    return false;
}

bool Editor::find_key(const input::KeyPress& k, const ui::Clipboard* clipboard) {
    return find_option_key(k) || find_replace_key(k) || find_box_key(k, clipboard);
}

bool Editor::runs_find_command(const input::KeyPress& k) const {
    const bool option = k.key == keys::c || k.key == keys::w || k.key == keys::z;
    return find_ && find_->focus != FindBar::Focus::text && alt_only(k) && option;
}

bool Editor::find_option_key(const input::KeyPress& k) {
    auto& o = find_->options;
    if (!alt_only(k)) return false;
    if (k.key == keys::c) o.case_sensitive = !o.case_sensitive;
    else if (k.key == keys::w) o.whole_word = !o.whole_word;
    else if (k.key == keys::z) o.fuzzy = !o.fuzzy;
    else return false;
    find_search();
    return true;
}

bool Editor::find_replace_key(const input::KeyPress& k) {
    const bool all = k.key == keys::enter && (k.mods & mods::ctrl) && (k.mods & mods::alt);
    const bool one = k.key == '1' && mods::shortcut(k.mods) && (k.mods & mods::shift);
    if (!all && !one) return false;
    if (find_->replacing) find_replace(all);
    return true;
}

void Editor::find_replace(bool all) {
    doc_.break_undo_group();
    if (all) replace_every(*find_, doc_);
    else replace_current(*find_, doc_);
    doc_.break_undo_group();
    select_match();
}

bool Editor::find_box_key(const input::KeyPress& k, const ui::Clipboard* clipboard) {
    auto& bar = *find_;
    const bool shift = (k.mods & mods::shift) != 0;
    if (k.key == keys::enter) { find_step(shift ? -1 : 1); return true; }
    if (k.key == keys::tab) {
        if (!bar.replacing) return false;
        bar.focus = bar.focus == FindBar::Focus::query ? FindBar::Focus::replacement : FindBar::Focus::query;
        return true;
    }
    if (k.key == keys::escape) {
        select_match();
        close_find();
        return true;
    }
    auto& box = *find_box();
    const auto after = box_edit(box, k, clipboard);
    if (!after) return false;
    const bool edited = after->text != box.text;
    box = *after;
    if (edited && bar.focus == FindBar::Focus::query) find_search();
    return true;
}

bool Editor::mouse_move(const input::MouseMove& m) {
    const bool held = (m.buttons & input::buttons::left_mask) != 0;
    const bool dragging = held && (dragging_ || dragging_map_ || link_press_);   // a drag goes on under the bar
    over_bar_ = find_ && !dragging && find_rect_.contains(m.position);
    if (over_bar_) return find_hover(m.position);
    over_link_ = link_at(m.position).has_value();
    over_margin_ = !dragging && doc_.margin_click() && view.margin_text_under(m.position);
    const bool underline_changed = underline_address(m);
    if (held && link_press_ && drag_link(m.position)) return false;
    if (held && dragging_map_) {
        view.minimap_drag(m.position);
        return true;
    }
    if (held && box_from_) {
        select_box(m.position);
        return true;
    }
    if (held && dragging_) {
        caret_ = view.hit(m.position);
        show();
        return true;
    }
    return hover_moved(m.position) || underline_changed;
}

// The pointer rests on a new position: its old hover goes, and the source is asked once it stays
// still. The same position again: nothing changes, so the rest goes on.
bool Editor::hover_moved(core::Point pointer) {
    const HoverPlace place = place_of(pointer);
    Position at = view.hit(pointer);
    if (place != HoverPlace::text) at.byte = 0;
    if (hover_at_ == at && hover_place_ == place) return false;
    hover_at_ = at;
    hover_place_ = place;
    hover_part_.reset();
    hover_rest(pointer);
    return true;
}

void Editor::hover_rest(core::Point pointer) {
    hover_pointer_ = pointer;
    hover_asked_.reset();
    hover_text_.clear();
    hover_card_.reset();
    hover_due_ = std::chrono::steady_clock::now() + hover_delay;
}

Position Editor::word_start() const {
    return {caret_.block, skip_back(doc_[caret_.block].text, caret_.byte, true)};
}

bool Editor::after_an_opening() const {
    const auto before = std::string_view(doc_[caret_.block].text).substr(0, caret_.byte);
    return std::ranges::any_of(doc_.completes_after(), [&](const std::string& ending) { return !ending.empty() && before.ends_with(ending); });
}

void Editor::complete(bool asked) {
    close_completion();
    const Completer& source = doc_.completer() ? doc_.completer() : options_.complete;
    if (!source || options_.read_only || caret_ != anchor_) return;
    const Position from = word_start();
    const std::string typed = doc_[caret_.block].text.substr(from.byte, caret_.byte - from.byte);
    if (typed.empty() && !asked) return;
    completion_wanted_ = CompletionAsk{caret_, asked};
    auto items = rank(source(doc_, caret_), typed);
    if (items.empty()) return;
    completing_ = Completing{std::move(items)};
    list_first_ = 0;
}

bool Editor::has_completer() const { return bool(options_.complete) || bool(doc_.completer()); }

std::string Editor::ask_text_hover() const {
    if (const HoverSource& source = doc_.hover()) return source(doc_, *hover_at_);
    const Span* link = hover_at_->block < doc_.size() ? link_span(*hover_at_) : nullptr;   // where a link leads, before the click
    const bool said = link && doc_[hover_at_->block].text.compare(link->begin, link->end - link->begin, link->target) == 0;
    return link && !said ? link->target : std::string{};
}

std::string Editor::ask_gutter_hover() const {
    const GutterHoverSource& source = doc_.gutter_hover();
    return source ? source(doc_, hover_at_->block) : std::string{};
}

Editor::HoverPlace Editor::place_of(core::Point p) const {
    return view.in_margin(p) ? HoverPlace::margin : view.in_gutter(p) ? HoverPlace::gutter : HoverPlace::text;
}

std::string Editor::ask_hover() const {
    switch (hover_place_) {
    case HoverPlace::margin: return view.margin_tip(hover_at_->block);
    case HoverPlace::gutter: return ask_gutter_hover();
    case HoverPlace::text: break;
    }
    return ask_text_hover();
}

void Editor::hover_tick(std::chrono::steady_clock::time_point now) {
    if (hover_part_) {
        if (hover_text_.empty() && now >= hover_due_) hover_text_ = find_tip(*hover_part_);
        return;
    }
    if (!hover_at_ || hover_asked_ == hover_at_ || now < hover_due_) return;
    hover_asked_ = hover_at_;
    hover_text_ = ask_hover();
    hover_card_.reset();
    const HoverFormat& format = hover_place_ == HoverPlace::gutter ? doc_.gutter_hover_format() : doc_.hover_format();
    if (format && !hover_text_.empty() && hover_place_ != HoverPlace::margin) hover_card_ = std::make_unique<HoverCard>(format, hover_text_);
}

Editor::HoverCard::HoverCard(const HoverFormat& format, std::string_view text)
    : doc(format ? format(text) : Document{text}), view(doc, {.size = ui::tooltip_metrics::font_size, .padding = 0.f}) {}

namespace {
// A docstring is wider than a one-line tooltip; taller than this, it scrolls.
constexpr float card_max_width = 520.f;
constexpr float card_max_height_share = 0.6f;

// The right edge of the text drawn, each run in its own font: a code block is monospace.
float drawn_width(const render::DrawList& dl, const ui::Theme& theme) {
    float right = 0.f;
    for (const auto& c : dl.commands)
        if (const auto* t = std::get_if<render::TextCmd>(&c))
            right = std::max(right, t->origin.x.raw() + ui::text_width(theme.measurer, t->text, t->size, t->font));
    return right;
}
} // namespace

bool Editor::HoverCard::turn(core::DY wheel) {
    view.scroll = core::DY{std::max(0.f, view.scroll.raw() - wheel.raw() * hover_wheel_step)};   // drawing it keeps it within the text
    return true;
}

bool Editor::HoverCard::scrolls() const {
    return view.viewport_h.raw() > 0.f && view.content_h.raw() > view.viewport_h.raw() + 0.5f;
}

// In `r`, its text `text` large.
void Editor::HoverCard::draw(render::DrawList& dl, core::Rect r, core::Size text, const ui::Theme& theme) {
    using namespace ui::tooltip_metrics;
    ui::draw_tooltip_card(dl, r, theme);
    dl.clip_push(core::Point{r.origin.x + core::DX{pad_x}, r.origin.y + core::DY{pad_y}}, text);
    view.draw(dl, text, theme);
    dl.clip_pop();
    if (scrolls())
        dl.filled_rect(ui::scrollbar::thumb(core::Rect{core::Point{r.origin.x, r.origin.y + core::DY{pad_y}}, core::Size{r.extent.w, text.h}},
                                            view.content_h, view.scroll),
                       theme.scrollbar_thumb);
}

namespace {
// How large a card's text is, at most `widest`: laid out as wide as allowed, then again as wide as what was
// drawn, since the height follows. Leaves the view scrolled as it was.
core::Size card_text_size(View& view, float widest, core::Size window, const ui::Theme& theme) {
    const core::DY scrolled = view.scroll;
    render::DrawList measuring;
    view.draw(measuring, core::Size{core::Width{widest}, window.h}, theme);
    const float w = std::clamp(std::ceil(drawn_width(measuring, theme)), 1.f, widest);
    measuring.clear();
    view.draw(measuring, core::Size{core::Width{w}, window.h}, theme);
    view.scroll = scrolled;
    return {core::Width{w}, view.content_h};
}

Document hint_page(const CallHint& hint) {
    std::vector<Block> blocks{{.text = hint.text, .spans = {{hint.lit_begin, hint.lit_end, Style::strong}}}};
    if (!hint.note.empty()) blocks.push_back({.text = hint.note, .spans = {{0, hint.note.size(), Style::dim}}});
    return Document{std::move(blocks)};
}
} // namespace

bool Editor::end_call_hint() {
    const bool there = doc_.call_hint().has_value();
    doc_.set_call_hint(std::nullopt);
    return there;
}

void Editor::draw_call_hint(render::DrawList& dl, core::Size window, const ui::Theme& theme) {
    call_hint_ = {};
    const auto& hint = doc_.call_hint();
    if (!hint || hint->text.empty() || hint->at.block >= doc_.size()) return;
    const core::Rect call = view.caret_rect(hint->at);
    if (call.origin.y.raw() < 0.f || call.origin.y.raw() > window.h.raw()) return;   // scrolled away
    using namespace ui::tooltip_metrics;
    Document page = hint_page(*hint);
    View text{page, {.size = font_size, .family = render::FontRole::Mono, .padding = 0.f}};
    const core::Size size = card_text_size(text, std::max(1.f, std::min(card_max_width, window.w.raw() - 2 * pad_x)), window, theme);
    const float w = size.w.raw() + 2 * pad_x, h = size.h.raw() + 2 * pad_y;
    const float x = std::clamp(call.origin.x.raw() - pad_x, 0.f, std::max(0.f, window.w.raw() - w));
    call_hint_ = core::Rect{core::Point{core::X{x}, core::Y{call.origin.y.raw() - h}}, core::Size{core::Width{w}, core::Height{h}}};
    ui::draw_tooltip_card(dl, call_hint_, theme);
    dl.clip_push(call_hint_.origin + core::Offset{core::DX{pad_x}, core::DY{pad_y}}, size);
    text.draw(dl, size, theme);
    dl.clip_pop();
}

void Editor::draw_hover(render::DrawList& dl, core::Size window, const ui::Theme& theme) {
    if (hover_text_.empty()) return;
    if (!hover_card_) {
        ui::draw_tooltip(dl, hover_text_, hover_pointer_, window, theme);
        return;
    }
    using namespace ui::tooltip_metrics;
    core::Size text = card_text_size(hover_card_->view, std::max(1.f, std::min(card_max_width, window.w.raw() - 2 * pad_x)), window, theme);
    text.h = core::Height{std::min(text.h.raw(), card_max_height_share * window.h.raw())};
    hover_card_->draw(dl, ui::tooltip_rect(hover_pointer_, text, window), text, theme);
}

std::optional<core::Rect> Editor::caret_to_reveal() {
    if (revealed_caret_ == caret_) return std::nullopt;
    revealed_caret_ = caret_;
    return view.caret_rect(caret_);
}

bool Editor::hover_scrolls() const {
    return hover_card_ && hover_card_->scrolls();
}

std::optional<std::chrono::steady_clock::time_point> Editor::hover_wake() const {
    if (hover_part_) return hover_text_.empty() ? std::optional{hover_due_} : std::nullopt;
    if (!hover_at_ || hover_asked_ == hover_at_) return std::nullopt;
    return hover_due_;
}

void Editor::hover_clear() {
    view.underlined.reset();
    hover_at_.reset();
    hover_part_.reset();
    hover_asked_.reset();
    hover_text_.clear();
    hover_card_.reset();
}

// Up and Down go round, Page Up/Down jump a list's height; Enter and Tab take, Escape closes.
bool Editor::completion_key(const input::KeyPress& k) {
    auto& c = *completing_;
    const std::size_t n = c.items.size();
    const auto pick = [&](std::size_t item) {
        c.selected = item;
        bring_pick_in_sight();
        return true;
    };
    switch (k.key) {
    case keys::down: return pick((c.selected + 1) % n);
    case keys::up: return pick((c.selected + n - 1) % n);
    case keys::page_down: return pick(std::min(n - 1, c.selected + most_rows));
    case keys::page_up: return pick(c.selected > most_rows ? c.selected - most_rows : 0);
    case keys::enter:
    case keys::tab: take(c.selected); return true;
    case keys::escape: close_completion(); return true;
    default: return false;
    }
}

// It has more: the open list follows, and what was picked in it stays picked.
void Editor::follow_source() {
    const auto pick = completing_->selected > 0 ? std::optional{completing_->items[completing_->selected]} : std::nullopt;
    complete(true);
    if (!pick || !completing_) return;
    const auto at = std::ranges::find(completing_->items, *pick);
    if (at == completing_->items.end()) return;
    completing_->selected = static_cast<std::size_t>(at - completing_->items.begin());
    bring_pick_in_sight();
}

void Editor::bring_pick_in_sight() {
    const std::size_t pick = completing_->selected;
    list_first_ = std::clamp(list_first_, pick + 1 > most_rows ? pick + 1 - most_rows : 0, pick);
}

bool Editor::completions_scroll() const { return list_scrolls() || (completing_ && about_ && about_->scrolls()); }

Range Editor::given_way_to(const Completion& c) const {
    if (!c.around) return {word_start(), caret_};
    const std::size_t after = doc_[caret_.block].text.size() - caret_.byte;
    return {{caret_.block, caret_.byte - std::min(c.around->before, caret_.byte)}, {caret_.block, caret_.byte + std::min(c.around->after, after)}};
}

// One undo step of its own.
void Editor::take(std::size_t item) {
    const Completion c = std::move(completing_->items[item]);
    completing_.reset();
    const std::string& text = c.insert.empty() ? c.label : c.insert;
    doc_.break_undo_group();
    doc_.together(selections(), [&] {
        doc_.on_completing().emit(c);
        if (c.snippet) insert_snippet(text, [&] { return given_way_to(c); });
        else at_each([&](std::size_t) {
            caret_ = anchor_ = doc_.replace(given_way_to(c), text);
            column_x_ = -1.f;
        });
        return selections();
    });
    doc_.break_undo_group();
    if (!c.snippet) show();
}

bool Editor::completion_click(const input::MouseButton& b) {
    if (completing_ && about_rect_.contains(b.position)) return true;
    if (!completing_ || !list_.contains(b.position)) return false;
    if (b.pressed && b.button == input::buttons::left) {
        const auto row = static_cast<std::size_t>((b.position.y.raw() - list_.origin.y.raw()) / completion_row_height());
        if (list_first_ + row < completing_->items.size()) take(list_first_ + row);
    }
    return true;
}

void Editor::ask_about() {
    const auto& picked = completing_->items[completing_->selected];
    if (about_of_ == picked) return;
    about_of_ = picked;
    const std::string text = doc_.completion_about()(picked);
    about_ = text.empty() ? nullptr : std::make_unique<HoverCard>(doc_.completion_about_format(), text);
}

// Beside the list, on its right unless the room is on its left.
void Editor::draw_about(render::DrawList& dl, core::Rect room, const ui::Theme& theme) {
    about_rect_ = {};
    if (!doc_.completion_about()) return;
    ask_about();
    if (!about_) return;
    using namespace ui::tooltip_metrics;
    constexpr float gap = 4.f, widest = 420.f, enough = 260.f, least = 120.f;
    const float list_right = list_.origin.x.raw() + list_.extent.w.raw(), room_bottom = room.origin.y.raw() + room.extent.h.raw();
    const float on_right = room.origin.x.raw() + room.extent.w.raw() - list_right - gap;
    const float on_left = list_.origin.x.raw() - room.origin.x.raw() - gap;
    const bool right = on_right >= enough || on_right >= on_left;
    const float side = std::min(widest, right ? on_right : on_left);
    if (side < least) return;
    core::Size text = card_text_size(about_->view, side - 2.f * pad_x, room.extent, theme);
    text.h = core::Height{std::min(text.h.raw(), card_max_height_share * room.extent.h.raw())};
    const float w = text.w.raw() + 2.f * pad_x, h = text.h.raw() + 2.f * pad_y;
    const float x = right ? list_right + gap : list_.origin.x.raw() - gap - w;
    const float y = std::max(room.origin.y.raw(), std::min(list_.origin.y.raw(), room_bottom - h));
    about_rect_ = core::Rect{core::Point{core::X{x}, core::Y{y}}, core::Size{core::Width{w}, core::Height{h}}};
    about_->draw(dl, about_rect_, text, theme);
}

// Within the room there is: a long detail ends in an ellipsis first, then a long label.
void Editor::draw_completions(render::DrawList& dl, core::Rect room, const ui::Theme& theme) {
    if (!completing_) return;
    auto& c = *completing_;
    const float size = options_.view.size, row = completion_row_height(), pad = 8.f;
    const render::FontStyle label_font{options_.view.family};
    const float detail_size = 0.85f * size;
    const std::size_t rows = std::min(most_rows, c.items.size());
    if (!c.widths) {
        c.widths.emplace(0.f, 0.f);
        for (const auto& item : c.items) {
            c.widths->first = std::max(c.widths->first, ui::text_width(theme.measurer, item.label, size, label_font));
            c.widths->second = std::max(c.widths->second, ui::text_width(theme.measurer, item.detail, detail_size, render::FontRole::Ui));
        }
    }
    const auto [label_w, detail_w] = *c.widths;
    const float wanted = std::max(120.f, label_w + (detail_w > 0.f ? detail_w + 3.f * pad : 0.f) + 2.f * pad);
    const float w = std::min({wanted, list_most_width * size, std::max(120.f, room.extent.w.raw())});
    const float h = row * static_cast<float>(rows);
    const core::Rect word = view.caret_rect(word_start());
    const float below = word.origin.y.raw() + word.extent.h.raw();
    const float room_left = room.origin.x.raw(), room_top = room.origin.y.raw();
    const bool above = below + h > room_top + room.extent.h.raw() && word.origin.y.raw() - h >= room_top;
    const float top = above ? word.origin.y.raw() - h : below;
    const core::X x{std::max(room_left, std::min(word.origin.x.raw(), room_left + room.extent.w.raw() - w))};
    list_ = core::Rect{core::Point{x, core::Y{top}}, core::Size{core::Width{w}, core::Height{h}}};

    dl.filled_rect(list_, theme.popup_bg);
    dl.rect_outline(list_, theme.popup_border, 1.f);
    const float text_dy = (row - ui::line_height(theme.measurer, size, label_font)) / 2.f;
    for (std::size_t i = 0; i < rows; ++i) {
        const auto& item = c.items[list_first_ + i];
        const bool picked = list_first_ + i == c.selected;
        const core::Y y{top + row * static_cast<float>(i)};
        if (picked) dl.filled_rect(core::Rect{core::Point{x, y}, core::Size{core::Width{w}, core::Height{row}}}, theme.popup_highlight);
        const std::string label = ui::fit_text(theme.measurer, item.label, w - 2.f * pad, size, label_font);
        dl.text(label, core::Point{x + core::DX{pad}, y + core::DY{text_dy}}, size,
                picked ? theme.text_on_primary : theme.text, 0.f, render::TextAnchor::TopLeft, label_font);
        const float left = w - 3.f * pad - ui::text_width(theme.measurer, label, size, label_font);
        const std::string detail = ui::fit_text(theme.measurer, item.detail, left - pad, detail_size);
        if (detail.empty()) continue;
        const float dw = ui::text_width(theme.measurer, detail, detail_size, render::FontRole::Ui);
        const float ddy = (row - ui::line_height(theme.measurer, detail_size, render::FontRole::Ui)) / 2.f;
        dl.text(detail, core::Point{x + core::DX{w - pad - dw}, y + core::DY{ddy}}, detail_size,
                picked ? theme.text_on_primary : theme.text_muted);
    }
    if (list_scrolls())
        dl.filled_rect(ui::scrollbar::thumb(list_, core::Height{row * static_cast<float>(c.items.size())}, core::DY{row * static_cast<float>(list_first_)}),
                       theme.scrollbar_thumb);
    draw_about(dl, room, theme);
}

} // namespace prism::text
