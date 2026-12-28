#pragma once

#include <prism/core/connection.hpp>
#include <prism/core/field.hpp>
#include <prism/core/list.hpp>
#include <prism/ui/delegate.hpp>

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::app { class ViewBuilder; }

// A popup to choose one thing by typing a part of its name: a file to open, a command to run. The arrows and the page
// keys move among the rows, Enter or a click takes one, Escape none. Placed anywhere with vb.block(chooser).
namespace prism::widgets {

class Chooser {
public:
    struct Row {
        std::string text;
        std::function<void()> choose;   // called once the popup is closed
    };
    using Find = std::function<std::vector<Row>(std::string_view typed)>;

    Chooser();
    Chooser(const Chooser&) = delete;
    Chooser& operator=(const Chooser&) = delete;

    // Asks among `rows`, in their order until something is typed, then those that have its letters in order, best first.
    // `title`: what is asked, over the rows. What the rows hold is let go once it closes.
    void open(std::vector<Row> rows, std::string title = "");
    // Asks among the rows `find` gives, called on each change of the text: it chooses them and their order.
    void open(Find find, std::string title = "");
    void close();
    [[nodiscard]] bool is_open() const { return popup_.get().open; }

    void view(app::ViewBuilder& vb);

private:
    void refresh();
    void forget();
    void take(std::size_t row);
    bool move_by(std::string_view key);

    core::Field<ui::Popup> popup_{{.min_width = core::Width{480.f}, .min_height = core::Height{360.f}, .near_top = true}};
    core::Field<ui::TextField<>> typed_{{}};
    core::Field<ui::Label<>> title_{{}};
    core::Field<bool> has_title_{false};
    core::List<std::string> shown_;
    core::Field<std::optional<std::size_t>> selected_{std::nullopt};
    std::shared_ptr<const Find> find_;   // none while it is closed
    std::vector<Row> rows_;   // those shown
    std::array<core::Connection, 4> links_;
};

// `rows` whose text has the letters of `typed` in order, best first; all of them, as they are, when nothing is typed.
[[nodiscard]] std::vector<Chooser::Row> matching(const std::vector<Chooser::Row>& rows, std::string_view typed);

} // namespace prism::widgets
