#include <prism/ui/tree.hpp>

namespace prism::ui::tree_detail {

TreeRow make_row(const TreeSource& source, TreeNodeId id, int depth,
                 const std::set<TreeNodeId>& expanded, const std::set<TreeNodeId>& selected) {
    TreeRow row;
    row.id = id;
    row.label = source.label(id);
    if (source.note) row.note = source.note(id);
    if (source.tone) row.tone = source.tone(id);
    if (source.label_tone) row.label_tone = source.label_tone(id);
    row.bold = source.bold && source.bold(id);
    row.icon = source.icon ? source.icon(id) : std::nullopt;
    row.image = source.image ? source.image(id) : nullptr;
    row.depth = depth;
    row.has_children = source.has_children(id);
    row.expanded = expanded.contains(id);
    row.selected = selected.contains(id);
    row.checked = source.checked ? source.checked(id) : std::nullopt;
    row.partly_checked = row.checked == std::optional{false} && source.partly_checked && source.partly_checked(id);
    if (source.actions) row.actions = source.actions(id);
    return row;
}

void flatten_node(const TreeSource& source, TreeNodeId id, int depth,
                   const std::set<TreeNodeId>& expanded,
                   const std::set<TreeNodeId>& selected,
                   std::vector<TreeRow>& out) {
    out.push_back(make_row(source, id, depth, expanded, selected));
    if (out.back().has_children && out.back().expanded) {
        size_t n = source.child_count(id);
        for (size_t i = 0; i < n; ++i)
            flatten_node(source, source.child_at(id, i), depth + 1, expanded, selected, out);
    }
}

bool flatten_matching(const TreeSource& source, TreeNodeId id, int depth,
                      std::span<const std::string> words, const std::set<TreeNodeId>& expanded,
                      const std::set<TreeNodeId>& selected, bool fuzzy, std::vector<TreeRow>& out) {
    const size_t at = out.size();
    out.push_back(make_row(source, id, depth, expanded, selected));
    bool holds = false;
    if (out[at].has_children) {
        size_t n = source.child_count(id);
        for (size_t i = 0; i < n; ++i)
            holds = flatten_matching(source, source.child_at(id, i), depth + 1, words, expanded, selected, fuzzy, out) || holds;
    }
    if (holds) {
        out[at].expanded = true;
        return true;
    }
    out.resize(at + 1);
    if (!filter_match::holds_words(words_of(out[at]), words, fuzzy)) {
        out.pop_back();
        return false;
    }
    if (out[at].has_children && out[at].expanded) {
        size_t n = source.child_count(id);
        for (size_t i = 0; i < n; ++i)
            flatten_node(source, source.child_at(id, i), depth + 1, expanded, selected, out);
    }
    return true;
}

} // namespace prism::ui::tree_detail

namespace prism::ui {

std::vector<TreeRow> visible_rows(const TreeSource& source,
                                   const std::set<TreeNodeId>& expanded,
                                   const std::set<TreeNodeId>& selected) {
    std::vector<TreeRow> rows;
    size_t n = source.root_count();
    for (size_t i = 0; i < n; ++i)
        tree_detail::flatten_node(source, source.root_at(i), 0, expanded, selected, rows);
    return rows;
}

std::vector<TreeRow> filtered_rows(const TreeSource& source, std::string_view filter,
                                   const std::set<TreeNodeId>& expanded,
                                   const std::set<TreeNodeId>& selected, bool fuzzy) {
    const auto words = filter_match::filter_words(filter);
    if (words.empty()) return visible_rows(source, expanded, selected);
    std::vector<TreeRow> rows;
    size_t n = source.root_count();
    for (size_t i = 0; i < n; ++i)
        tree_detail::flatten_matching(source, source.root_at(i), 0, words, expanded, selected, fuzzy, rows);
    return rows;
}

TreeDrop TreeController::drop_zone(const TreeRow& target, float y, float height) {
    if (target.has_children && y > height * 0.25f && y < height * 0.75f) return TreeDrop::Inside;
    return y < height / 2 ? TreeDrop::Before : TreeDrop::After;
}

bool TreeController::can_move(std::size_t from, std::size_t to) const {
    if (!on_move || from >= rows.size() || to >= rows.size() || from == to) return false;
    if (to < from) return true;
    for (std::size_t i = from + 1; i <= to; ++i)
        if (rows[i].depth <= rows[from].depth) return true;
    return false;
}

void TreeController::move_row(std::size_t from, std::size_t to, TreeDrop where) {
    if (!can_move(from, to)) return;
    on_move(rows[from].id, rows[to].id, where);
    refresh();
}

void TreeController::refresh() {
    auto sel = selection.get();
    auto fresh = filtered_rows(source_, filter.get().value, expanded_, std::set<TreeNodeId>(sel.begin(), sel.end()),
                              filter_fuzzy.get());
    if (rename_)
        for (auto& r : fresh)
            if (r.id == rename_->first) r.rename = rename_->second;
    rows.clear();
    for (auto& r : fresh) rows.push_back(r);
}

void TreeController::expand_all(std::span<const TreeNodeId> ids) {
    const auto roots = source_.parent ? root_ids() : std::set<TreeNodeId>{};
    for (const TreeNodeId id : ids) {
        auto path = source_.parent ? path_up(id, roots) : path_to(id);
        if (path.empty()) continue;
        if (!source_.has_children(id)) path.pop_back();
        expanded_.insert(path.begin(), path.end());
    }
    refresh();
}

void TreeController::reveal(TreeNodeId id) {
    auto path = path_to(id);
    if (path.empty()) return;
    path.pop_back();
    expanded_.insert(path.begin(), path.end());
    selection.set({id});
    selected.set(id);
    refresh();
    if (!row_of(id) && !filter.get().value.empty()) {
        auto box = filter.get();
        box.value.clear();
        filter.set(box);   // refreshes
    }
    revealed_ = id;
    if (auto row = row_of(id)) reveal_row.emit(*row);
}

std::optional<std::size_t> TreeController::take_revealed() {
    const auto id = std::exchange(revealed_, std::nullopt);
    return id ? row_of(*id) : std::nullopt;
}

void TreeController::collapse(TreeNodeId id) {
    if (expanded_.erase(id) > 0) refresh();
}

void TreeController::on_row_context(size_t index) {
    if (index >= rows.size() || std::ranges::contains(selection.get(), rows[index].id)) return;
    on_row_clicked(index, rows[index], 0);
}

bool TreeController::rename_mouse(size_t index, const InputEvent& ev, Width row_w, const TextMeasurer* m) {
    if (!rename_ || index >= rows.size() || rows[index].id != rename_->first) return false;
    if (auto* dropped = std::get_if<Paste>(&ev)) {   // what a TextDrop before it made room for
        on_text(text_detail::single_line(dropped->text));
        return true;
    }
    if (!std::holds_alternative<MouseButton>(ev) && !std::holds_alternative<MouseMove>(ev) && !std::holds_alternative<TextDrop>(ev))
        return false;
    const Rect box = Widget<TreeRow>::rename_box(rows[index], row_w);
    if (auto after = text_detail::line_editor_mouse(m, rename_->second.text, rename_->second.view, ev, box.origin.x.raw(),
                                                    box.extent.w.raw(), Widget<TreeRow>::font)) {
        rename_->second.text = *after;
        show_rename();
    }
    return true;
}

void TreeController::on_row_click(size_t index, const MouseButton& mb, Width row_w, const TextMeasurer* m, bool hovered) {
    if (index >= rows.size()) return;
    auto row = rows[index];
    if (rename_ && rename_->first == row.id) return;
    if (rename_ && !commit_rename()) cancel_rename();
    const bool buttons_shown = hovered || row.selected;   // a finger hovers nothing: its first tap selects
    if (auto action = Widget<TreeRow>::action_at(row, mb.position.x.raw(), row_w.raw(), m);
        action && buttons_shown && source_.run_action) {
        source_.run_action(row.id, *action);
        refresh();
        return;
    }
    if (Widget<TreeRow>::on_check(row, mb.position.x.raw())) return toggle_check(row.id);
    if (Widget<TreeRow>::on_marker(row, mb.position.x.raw())) {
        if (mb.clicks >= 2) return;
        flip_open(row);
        return on_row_clicked(index, row, mb.mods);
    }
    if (mb.clicks >= 2 && double_click_activates) {
        anchor_ = index;
        flip_open(row);
        select_row(row.id);
        activate(row.id);
        return;
    }
    if (mb.clicks >= 2 && source_.rename) {
        anchor_ = index;
        set_current(row.id);
        selection.set({row.id});
        return begin_rename(row.id);
    }
    if (mb.clicks >= 2) flip_open(row);
    on_row_clicked(index, row, mb.mods);
}

void TreeController::on_text(std::string_view text) {
    if (!rename_) return;
    rename_->second.text = text_edit::insert(rename_->second.text, text, 0);
    rename_->second.rejected = false;
    rename_->second.view.preedit.clear();
    show_rename();
}

void TreeController::on_composition(const Composition& composition) {
    if (!rename_) return;
    text_detail::keep_composition(rename_->second.view, composition);
    show_rename();
}

void TreeController::begin_rename(TreeNodeId id) {
    if (!source_.rename) return;
    rename_.emplace(id, TreeRename{text_edit::select_all(TextEdit{source_.label(id)})});
    refresh();
}

void TreeController::cancel_rename() {
    rename_.reset();
    refresh();
}

bool TreeController::commit_rename() {
    if (!rename_) return true;
    auto& [id, r] = *rename_;
    if (!source_.rename(id, r.text.text)) {
        r.rejected = true;
        show_rename();
        return false;
    }
    rename_.reset();
    refresh();
    return true;
}

void TreeController::toggle_check(TreeNodeId id) {
    if (!source_.checked || !source_.set_checked) return;
    if (auto on = source_.checked(id)) source_.set_checked(id, !*on);
    refresh();
}

void TreeController::on_row_clicked(size_t index, const TreeRow& row, std::uint16_t m) {
    if (mods::shortcut(m)) {
        toggle(row.id);
        anchor_ = index;
        set_current(row.id);
        refresh();
        return;
    }
    if (m & mods::shift) {
        select_range(index);
        refresh();
        return;
    }
    anchor_ = index;
    set_current(row.id);
    selection.set({row.id});
    populate_detail(row.id);
    refresh();
}

void TreeController::flip_open(const TreeRow& row) {
    if (!row.has_children) return;
    if (!expanded_.erase(row.id)) expanded_.insert(row.id);
}

std::optional<size_t> TreeController::on_key(const InputEvent& ev) {
    auto* kp = std::get_if<KeyPress>(&ev);
    if (!kp) return std::nullopt;
    if (rename_) {
        rename_key(*kp);
        return std::nullopt;
    }

    std::vector<TreeRow> snapshot;
    for (size_t i = 0; i < rows.size(); ++i) snapshot.push_back(rows[i]);
    if (snapshot.empty()) return std::nullopt;

    auto sel = selected.get();
    size_t cur = 0;
    bool has_cur = false;
    if (sel) {
        for (size_t i = 0; i < snapshot.size(); ++i)
            if (snapshot[i].id == *sel) { cur = i; has_cur = true; break; }
    }

    bool extend = (kp->mods & mods::shift) != 0;
    if (kp->key == keys::down || kp->key == keys::up) {
        bool down = kp->key == keys::down;
        if (!down && (!has_cur || cur == 0)) return std::nullopt;
        size_t next = down ? (has_cur ? cur + 1 : 0) : cur - 1;
        if (next >= snapshot.size()) return std::nullopt;
        if (extend && has_cur) {
            if (!anchor_) anchor_ = cur;
            select_range(next);
            refresh();
        } else {
            anchor_ = next;
            select_row(snapshot[next].id);
        }
        return next;
    }
    if (kp->key == keys::right) {
        if (!has_cur) return std::nullopt;
        auto& row = snapshot[cur];
        if (row.has_children && !row.expanded) {
            expanded_.insert(row.id);
            refresh();
            return cur;
        }
        if (row.expanded && cur + 1 < snapshot.size()) {
            select_row(snapshot[cur + 1].id);
            return cur + 1;
        }
        return std::nullopt;
    }
    if (kp->key == keys::left) {
        if (!has_cur) return std::nullopt;
        auto& row = snapshot[cur];
        if (row.expanded) {
            expanded_.erase(row.id);
            refresh();
            return cur;
        }
        for (size_t i = cur; i-- > 0; ) {
            if (snapshot[i].depth < row.depth) {
                select_row(snapshot[i].id);
                return i;
            }
        }
        return std::nullopt;
    }
    if (kp->key == keys::f2) {
        if (!has_cur) return std::nullopt;
        begin_rename(snapshot[cur].id);
        return cur;
    }
    if (kp->key == keys::space && has_cur && snapshot[cur].checked) {
        toggle_check(snapshot[cur].id);
        return cur;
    }
    if (kp->key == keys::enter || kp->key == keys::space) {
        if (!has_cur) return std::nullopt;
        if (kp->key == keys::enter && double_click_activates) {
            select_row(snapshot[cur].id);
            activate(snapshot[cur].id);
        } else {
            flip_open(snapshot[cur]);
            on_row_clicked(cur, snapshot[cur]);
        }
        return cur;
    }
    return std::nullopt;
}

void TreeController::rename_key(const KeyPress& kp) {
    auto& e = rename_->second.text;
    if (kp.key == keys::enter) commit_rename();
    else if (kp.key == keys::escape) cancel_rename();
    else if (auto after = text_detail::common_edit_key(e, kp)) {
        e = *after;
        show_rename();
    }
}

void TreeController::show_rename() {
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].id != rename_->first) continue;
        auto r = rows[i];
        r.rename = rename_->second;
        rows.set(i, r);
    }
}

void TreeController::select_row(TreeNodeId id) {
    set_current(id);
    selection.set({id});
    populate_detail(id);
    refresh();
}

std::optional<std::size_t> TreeController::row_of(TreeNodeId id) const {
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (rows[i].id == id) return i;
    return std::nullopt;
}

std::vector<TreeNodeId> TreeController::path_to(TreeNodeId id) const {
    if (source_.parent) return path_up(id, root_ids());
    std::set<TreeNodeId> seen;
    size_t budget = expand_search_budget;
    for (size_t i = 0; i < source_.root_count() && budget > 0; ++i)
        if (auto p = path_below(source_.root_at(i), id, seen, budget); !p.empty()) return p;
    return {};
}

std::set<TreeNodeId> TreeController::root_ids() const {
    std::set<TreeNodeId> ids;
    for (size_t i = 0, n = source_.root_count(); i < n; ++i) ids.insert(source_.root_at(i));
    return ids;
}

std::vector<TreeNodeId> TreeController::path_up(TreeNodeId id, const std::set<TreeNodeId>& roots) const {
    std::vector<TreeNodeId> path{id};
    std::set<TreeNodeId> seen{id};
    for (auto up = source_.parent(id); up; up = source_.parent(*up)) {
        if (!seen.insert(*up).second) return {};
        path.push_back(*up);
    }
    std::ranges::reverse(path);
    return roots.contains(path.front()) ? path : std::vector<TreeNodeId>{};
}

std::vector<TreeNodeId> TreeController::path_below(TreeNodeId node, TreeNodeId id, std::set<TreeNodeId>& seen,
                                                   size_t& budget) const {
    if (node == id) return {node};
    if (budget == 0 || !seen.insert(node).second) return {};
    --budget;
    if (!source_.has_children(node)) return {};
    for (size_t i = 0; i < source_.child_count(node) && budget > 0; ++i)
        if (auto p = path_below(source_.child_at(node, i), id, seen, budget); !p.empty()) {
            p.insert(p.begin(), node);
            return p;
        }
    return {};
}

void TreeController::set_current(TreeNodeId id) {
    setting_current_ = true;
    selected.set(id);
    setting_current_ = false;
}

void TreeController::toggle(TreeNodeId id) {
    auto s = selection.get();
    if (std::erase(s, id) == 0) s.push_back(id);
    selection.set(in_row_order(std::move(s)));
}

void TreeController::select_range(size_t to) {
    if (to >= rows.size()) return;
    size_t from = anchor_.value_or(to);
    if (from >= rows.size()) from = to;
    std::vector<TreeNodeId> s;
    for (size_t i = std::min(from, to); i <= std::max(from, to); ++i) s.push_back(rows[i].id);
    selection.set(std::move(s));
    set_current(rows[to].id);
}

std::vector<TreeNodeId> TreeController::in_row_order(std::vector<TreeNodeId> ids) const {
    auto pos = [&](TreeNodeId id) {
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].id == id) return i;
        return rows.size();
    };
    std::ranges::stable_sort(ids, {}, pos);
    return ids;
}

void TreeController::populate_detail(TreeNodeId id) {
    TreeDetail d;
    d.label = source_.label(id);
    d.attributes = source_.attributes ? source_.attributes(id)
                                       : std::vector<std::pair<std::string, std::string>>{};
    detail.set(d);
}

} // namespace prism::ui

namespace prism::ui {

Button fuzzy_toggle(bool on) { return Button{.text = "Fuzzy", .primary = false, .checked = on}; }

void Widget<std::optional<TreeDetail>>::record(DrawList& dl,
                                               const Field<std::optional<TreeDetail>>& field, WidgetNode& node) {
    auto& t = node_theme(node);
    auto w = delegate_detail::widget_w(node);
    auto allocated_h = node_allocated(node).h;
    auto h = allocated_h.raw() > 0.f ? allocated_h : panel_h;
    dl.filled_rect(delegate_detail::make_rect(X{0}, Y{0}, w, h), t.surface);

    auto& value = field.get();
    if (!value) {
        dl.text("No selection", delegate_detail::make_point(X{8.f}, Y{8.f}), 13, t.text);
        return;
    }
    Y y{8.f};
    dl.text(value->label, delegate_detail::make_point(X{8.f}, y), 13, t.text);
    y = y + DY{18.f};
    for (auto& [k, v] : value->attributes) {
        dl.text(k + ": " + v, delegate_detail::make_point(X{8.f}, y), 13, t.text);
        y = y + DY{18.f};
    }
}

TreeController::TreeController(TreeSource source) : source_(std::move(source)) {
    // The app setting `selected` selects that node alone (the controller's own moves go
    // through set_current and keep the selection they make).
    follow_ = selected.on_change().connect([this](const std::optional<TreeNodeId>& s) {
        if (setting_current_) return;
        selection.set(s ? std::vector<TreeNodeId>{*s} : std::vector<TreeNodeId>{});
        refresh();
    });
    follow_filter_ = filter.on_change().connect([this](const TextField<>&) {
        show_fuzzy_button();
        refresh();
    });
    follow_fuzzy_ = filter_fuzzy.on_change().connect([this](bool on) {
        if (fuzzy_button.get().checked != std::optional{on}) fuzzy_button.set(fuzzy_toggle(on));
        show_fuzzy_button();
        refresh();
    });
    follow_fuzzy_button_ = fuzzy_button.on_change().connect([this](const Button& b) {
        if (b.checked && *b.checked != filter_fuzzy.get()) filter_fuzzy.set(*b.checked);
    });
    refresh();
}

} // namespace prism::ui
