#include <prism/widgets/chooser.hpp>

#include <prism/app/widget_tree.hpp>
#include <prism/text/fuzzy.hpp>
#include <prism/ui/text_input_hooks.hpp>

#include <algorithm>
#include <ranges>
#include <utility>

namespace prism::widgets {

namespace {

int steps_of(std::string_view key) {
    constexpr int page = 10;
    return key == "Up" ? -1 : key == "Down" ? 1 : key == "PageUp" ? -page : key == "PageDown" ? page : 0;
}

} // namespace

std::vector<Chooser::Row> matching(const std::vector<Chooser::Row>& rows, std::string_view typed) {
    if (typed.empty()) return rows;
    std::vector<std::pair<int, const Chooser::Row*>> found;
    for (const auto& row : rows)
        if (const auto score = text::fuzzy_score(typed, row.text)) found.emplace_back(*score, &row);
    std::ranges::stable_sort(found, std::greater{}, &std::pair<int, const Chooser::Row*>::first);
    return found | std::views::transform([](const auto& f) { return *f.second; }) | std::ranges::to<std::vector>();
}

Chooser::Chooser()
    : links_{typed_.on_change().connect([this](const auto&) { refresh(); }),
             ui::on_text_submit(&typed_, [this](std::string_view) { take(selected_.get().value_or(0)); }),
             ui::on_text_key(&typed_, [this](const input::KeyPress& key) { return move_by(ui::text_key_name(key)); }),
             popup_.on_change().connect([this](const ui::Popup& popup) { if (!popup.open) forget(); })} {}

void Chooser::open(std::vector<Row> rows, std::string title) {
    open([rows = std::move(rows)](std::string_view typed) { return matching(rows, typed); }, std::move(title));
}

void Chooser::open(Find find, std::string title) {
    find_ = nullptr;   // emptying the text asks nothing yet
    has_title_.set(!title.empty());
    title_.set({std::move(title)});
    typed_.set({});
    find_ = std::make_shared<const Find>(std::move(find));
    refresh();
    ui::show(popup_);
}

void Chooser::close() {
    popup_.update([](ui::Popup& p) { p.open = false; });
}

void Chooser::refresh() {
    if (!find_) return;
    const auto find = find_;
    auto rows = (*find)(typed_.get().value);
    if (find_ != find) return;   // it closed the chooser, or asked something else in it
    rows_ = std::move(rows);
    selected_.set(std::nullopt);
    shown_.replace_all(rows_ | std::views::transform(&Row::text) | std::ranges::to<std::vector>());
    if (!rows_.empty()) selected_.set(0);   // what Enter takes
}

void Chooser::forget() {
    find_ = nullptr;
    rows_.clear();
}

void Chooser::take(std::size_t row) {
    if (row >= rows_.size()) return;
    const auto choose = rows_[row].choose;
    close();
    if (choose) choose();
}

bool Chooser::move_by(std::string_view key) {
    const int steps = steps_of(key);
    if (steps == 0 || rows_.empty()) return steps != 0;
    const auto last = static_cast<std::ptrdiff_t>(rows_.size()) - 1;
    const auto now = static_cast<std::ptrdiff_t>(selected_.get().value_or(0));
    selected_.set(static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(now + steps, 0, last)));
    return true;
}

void Chooser::view(app::ViewBuilder& vb) {
    vb.popup(popup_, [this](app::ViewBuilder& p) {
        p.vstack([&] {
            p.widget(typed_);
            p.visible_if(has_title_, [&] { p.widget(title_); });
            p.list<std::string>(shown_, [this](std::size_t row, const std::string&) { take(row); }).selection(selected_);
            p.when_empty([this] { return std::string{typed_.get().value.empty() ? "Nothing here" : "Nothing matches"}; });
        });
    });
}

} // namespace prism::widgets
