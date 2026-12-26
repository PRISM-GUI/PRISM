#include <prism/text/editor.hpp>
#include <prism/text/find.hpp>
#include <prism/text/markdown_typing.hpp>

#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// The carets an editor has beside its main one, and what is typed going to each.
namespace prism::text {

namespace keys = input::keys;
namespace mods = input::mods;

namespace {

// How far a place is from the document's end: an edit before it leaves that as it was.
struct FromEnd {
    std::size_t blocks, bytes;
};

FromEnd from_end(const Document& doc, Position p) { return {doc.size() - p.block, doc[p.block].text.size() - p.byte}; }

Position place(const Document& doc, FromEnd f) {
    const std::size_t block = doc.size() - std::min(f.blocks, doc.size());
    return {block, doc[block].text.size() - std::min(f.bytes, doc[block].text.size())};
}

std::vector<std::string_view> lines_of(std::string_view text) {
    if (text.ends_with('\n')) text.remove_suffix(1);
    std::vector<std::string_view> lines;
    for (std::size_t from = 0;;) {
        const std::size_t to = text.find('\n', from);
        lines.push_back(text.substr(from, to == std::string_view::npos ? to : to - from));
        if (to == std::string_view::npos) return lines;
        from = to + 1;
    }
}

} // namespace

void Editor::use(Cursor c) {
    caret_ = c.caret;
    anchor_ = c.anchor;
    column_x_ = c.column_x;
    own_closers_ = std::move(c.own_closers);
    own_closers_block_ = c.own_closers_block;
}

void Editor::one_caret() {
    others_.clear();
    whole_words_ = false;
}

std::vector<Range> Editor::selections() const {
    std::vector<Range> all;
    for (const Cursor& o : others_) all.push_back({o.anchor, o.caret});
    all.push_back({anchor_, caret_});
    return all;
}

std::string Editor::selected_text() const {
    std::vector<Range> all;
    for (const Range& r : selections())
        if (!r.empty()) all.push_back({std::min(r.begin, r.end), std::max(r.begin, r.end)});
    std::ranges::sort(all, {}, &Range::begin);
    std::string text;
    for (const Range& r : all) text += (text.empty() ? "" : "\n") + doc_.text(r);
    return text;
}

std::size_t Editor::cursors_in_order(std::vector<Cursor>& all) {
    all = std::exchange(others_, {});
    std::ranges::sort(all, {}, &Cursor::begin);
    const auto main = std::ranges::upper_bound(all, selection().begin, {}, &Cursor::begin);
    const auto index = static_cast<std::size_t>(main - all.begin());
    all.insert(main, main_cursor());
    return index;
}

void Editor::set_selections(const std::vector<Range>& all) {
    if (all.empty()) return;
    one_caret();
    for (const Range& r : all) {
        Cursor c{clamp(r.end), clamp(r.begin)};
        if (&r == &all.back()) use(std::move(c));
        else others_.push_back(std::move(c));
    }
    join_cursors();
    show();
}

void Editor::join_cursors() {
    if (others_.empty()) return;
    std::vector<Cursor> all;
    std::size_t main = cursors_in_order(all);
    std::vector<Cursor> kept;
    std::size_t main_kept = 0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Cursor& c = all[i];
        const bool meets = !kept.empty() && (c.begin() < kept.back().end() ||
            (c.begin() == kept.back().end() && (c.begin() == c.end() || kept.back().begin() == kept.back().end())));
        if (!meets) {
            kept.push_back(c);
        } else {
            Cursor& last = kept.back();
            const Position begin = last.begin(), end = std::max(last.end(), c.end());
            const bool backwards = last.caret < last.anchor || c.caret < c.anchor;
            last.caret = backwards ? begin : end;
            last.anchor = backwards ? end : begin;
        }
        if (i == main) main_kept = kept.size() - 1;
    }
    use(std::move(kept[main_kept]));
    kept.erase(kept.begin() + static_cast<std::ptrdiff_t>(main_kept));
    others_ = std::move(kept);
}

// Runs `act` with each caret in turn as the editor's own, from the last one up: an edit leaves those still to come
// where they were, and those done as far from the document's end as they were. `act` gets the caret's rank.
void Editor::at_each(const std::function<void(std::size_t)>& act) {
    if (others_.empty()) return act(0);
    const std::vector<Range> before = selections();
    std::vector<Cursor> all;
    const std::size_t main = cursors_in_order(all);
    for (Cursor& c : all) {   // closers by their place, which edits further on leave alone
        if (c.own_closers_block != c.caret.block) c.own_closers.clear();
        for (std::size_t& d : c.own_closers) d = doc_[c.caret.block].text.size() - std::min(d, doc_[c.caret.block].text.size());
    }
    at_each_ = true;
    whole_words_ = false;
    doc_.together(before, [&] {
        struct Done { FromEnd caret, anchor; };
        std::vector<Done> done(all.size());
        Position limit = doc_.end();   // what the caret after this one erased up to
        for (std::size_t i = all.size(); i-- > 0;) {
            Cursor c = std::move(all[i]);
            c.caret = clamp(std::min(c.caret, limit));
            c.anchor = clamp(std::min(c.anchor, limit));
            const std::size_t size = doc_[c.caret.block].text.size();
            std::erase_if(c.own_closers, [&](std::size_t at) { return at > size; });
            for (std::size_t& at : c.own_closers) at = size - at;
            use(std::move(c));
            edited_ = false;
            act(i);
            others_.clear();
            if (edited_) limit = selection().begin;
            done[i] = {from_end(doc_, caret_), from_end(doc_, anchor_)};
            all[i] = main_cursor();
            if (own_closers_block_ != caret_.block) all[i].own_closers.clear();
        }
        for (std::size_t i = 0; i < all.size(); ++i) {
            all[i].caret = place(doc_, done[i].caret);
            all[i].anchor = place(doc_, done[i].anchor);
            all[i].own_closers_block = all[i].caret.block;
        }
        use(std::move(all[main]));
        all.erase(all.begin() + static_cast<std::ptrdiff_t>(main));
        others_ = std::move(all);
        join_cursors();
        return selections();
    });
    at_each_ = false;
    show();
}

void Editor::replayed() {
    if (doc_.replayed_carets().empty()) return set_caret(doc_.replayed_at());
    set_selections(std::vector<Range>(doc_.replayed_carets()));   // a copy: a caret that moves tells the application
}

void Editor::type_at_each(std::string_view text) {
    at_each([&](std::size_t) {
        if (!type_pair(text)) type(text);
    });
}

// As many lines as carets: one for each, which is what copying with as many carets gave.
void Editor::paste(std::string_view text) {
    const auto lines = lines_of(text);
    const bool shared = !others_.empty() && lines.size() == others_.size() + 1;
    at_each([&](std::size_t i) {
        const std::string_view one = shared ? lines[i] : text;
        const std::string link = is_markdown(doc_.language()) && !in_fenced_code(doc_, caret_.block) ? markdown_link(selected_text(), one) : "";
        type(link.empty() ? one : link);
    });
}

bool Editor::key_at_each(const input::KeyPress& pressed, const ui::Clipboard* clipboard) {
    if (others_.empty()) return key(pressed, clipboard);
    const input::KeyPress k = input::editing_key(pressed);
    if (k.key == keys::escape) {
        one_caret();
        show();
        return true;
    }
    const auto of_all = {keys::a, keys::c, keys::x, keys::y, keys::z};   // they deal with every caret themselves
    const bool once = k.key == keys::tab || (mods::shortcut(k.mods) && std::ranges::find(of_all, k.key) != of_all.end());
    if (once) return key(pressed, clipboard);
    bool changed = false;
    at_each([&](std::size_t) { changed = key(pressed, clipboard) || changed; });
    return changed;
}

void Editor::add_cursor(Cursor c) {
    others_.push_back(main_cursor());
    use(std::move(c));
    join_cursors();
}

void Editor::toggle_cursor(Position at) {
    doc_.break_undo_group();
    const auto here = std::ranges::find_if(others_, [&](const Cursor& o) { return o.begin() <= at && at <= o.end(); });
    if (here != others_.end()) {
        others_.erase(here);
    } else if (selection().begin <= at && at <= selection().end) {
        if (others_.empty()) return;
        use(std::move(others_.back()));
        others_.pop_back();
    } else {
        add_cursor({at, at});
    }
    show();
}

void Editor::add_carets(AddCaret where) {
    doc_.break_undo_group();
    completing_.reset();
    switch (where) {
    case AddCaret::above: add_caret_beside(-1); break;
    case AddCaret::below: add_caret_beside(1); break;
    case AddCaret::next_match: add_next_match(); break;
    case AddCaret::all_matches: add_every_match(); break;
    }
    show();
}

void Editor::add_caret_beside(int direction) {
    std::vector<Cursor> all = others_;
    all.push_back(main_cursor());
    const auto [first, last] = std::ranges::minmax_element(all, {}, &Cursor::caret);
    const Cursor& from = direction < 0 ? *first : *last;
    const float x = from.column_x >= 0.f ? from.column_x : view.caret_x(from.caret);
    const Position at = view.step_lines(from.caret, direction, x);
    if (view.visual_line(at).begin == view.visual_line(from.caret).begin) return;   // the document's end
    add_cursor({at, at, x});
}

// With nothing selected, the word at each caret is, and that is all; whether it was so.
bool Editor::pick_words() {
    if (caret_ != anchor_) return false;
    at_each([&](std::size_t) {
        if (caret_ != anchor_) return;
        const Range word = word_at(caret_);
        anchor_ = word.begin;
        caret_ = word.end;
    });
    whole_words_ = true;
    return true;
}

void Editor::add_next_match() {
    if (pick_words()) return;
    const std::string needle = doc_.text(selection());
    const std::vector<Range> held = selections();
    const auto is_held = [&](const Range& r) {
        return std::ranges::any_of(held, [&](const Range& h) { return std::min(h.begin, h.end) < r.end && r.begin < std::max(h.begin, h.end); });
    };
    Position from = selection().end;
    for (std::size_t tries = 0; tries <= held.size(); ++tries) {   // past those selected already, round to the top
        const auto match = find_next(doc_, needle, from, {.whole_word = whole_words_});
        if (!match) return;
        if (!is_held(*match)) return add_cursor({match->end, match->begin});
        from = match->end;
    }
}

void Editor::add_every_match() {
    pick_words();
    if (caret_ == anchor_) return;
    const bool words = whole_words_;
    const Range here = selection();
    std::vector<Range> all = find_all(doc_, doc_.text(here), {.whole_word = words}, find_limit);
    std::erase(all, here);
    all.push_back(here);
    set_selections(all);
    whole_words_ = words;
}

// One caret on each line between the corner the box started at and the pointer, selecting what lies in the box;
// a line that ends before the box has none.
void Editor::select_box(core::Point to) {
    const Position corner = clamp(*box_from_), end = view.hit(to);
    const float from_x = view.caret_x(corner), left = std::min(from_x, to.x.raw());
    const std::size_t first = std::min(corner.block, end.block), last = std::max(corner.block, end.block);
    std::vector<Range> all;
    for (std::optional<std::size_t> i = first; i && *i <= last; i = doc_.shown_after(*i)) {
        const Position line_end{*i, doc_[*i].text.size()};
        const core::Rect row = view.caret_rect({*i, 0});
        const core::Y y{row.origin.y.raw() + row.extent.h.raw() / 2.f};
        const bool corner_line = *i == corner.block || *i == end.block;
        if (!corner_line && view.caret_x(line_end) < left) continue;
        all.push_back({view.hit({core::X{from_x}, y}), view.hit({to.x, y})});
    }
    if (end.block < corner.block) std::ranges::reverse(all);   // the main caret: the pointer's
    doc_.break_undo_group();
    set_selections(all);
}

} // namespace prism::text
