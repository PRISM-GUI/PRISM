#pragma once
#include <prism/core/connection.hpp>
#include <prism/core/field.hpp>
#include <prism/render/draw_list.hpp>
#include <prism/ui/widget_node.hpp>
#include <prism/widgets/page_text.hpp>

#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

// The pages of a document (a PDF, a scanned book), one under another. The view knows their sizes; it asks for the
// pictures of those in sight, and forgets the others. Placed with vb.canvas(view).
namespace prism::widgets {

struct PageView {
    using Picture = std::shared_ptr<const render::Image>;

    // How large a unit of a page is drawn. `fits`: the widest page takes the width there is, up to `largest_fit`.
    struct Zoom {
        float scale = 1.f;
        bool fits = true;
        bool operator==(const Zoom&) const = default;
    };
    struct Wanted {
        std::size_t page = 0;
        float scale = 1.f;   // pixels of the window per unit of the page
        bool operator==(const Wanted&) const = default;
    };
    struct Click {
        std::size_t page = 0;
        core::Point at{};   // in the page, in its units
        std::uint16_t mods = 0;
        std::uint8_t clicks = 1;
    };

    core::Field<Zoom> zoom{};
    core::Field<std::size_t> current{0};   // the page that is read: the one across the upper part of the view

    // The pages that lack a picture for how large they are drawn, those in sight first: each call takes the place of the
    // one before. It is told while the view is drawn: note them, and answer later with set_picture.
    core::SenderHub<const std::vector<Wanted>&> wanted{};
    core::SenderHub<const Click&> clicked{};

    // The size of each page, in any unit (a PDF's points). The place and the zoom are kept, and the old pictures are shown
    // until the new ones come: for a document written again. For another one, call go_to(0) too.
    void show(std::vector<core::Size> pages);
    // `scale`: the one it was asked for.
    void set_picture(std::size_t page, Picture picture, float scale);
    // The text of a page: a drag over it selects, two clicks take a word, three a line; Ctrl+C copies. Without it a drag moves the
    // pages, as it does beside the text. Give it with the picture: it is forgotten with it.
    void set_text(std::size_t page, std::vector<PageLetter> letters);
    std::string selected_text() const;
    void clear_selection();
    // Places lit on a page, in its units; none takes them away.
    void set_marks(std::size_t page, std::vector<core::Rect> marks);
    void clear_marks();

    void go_to(std::size_t page, float y = 0.f);   // `y` from the page's top, in its units
    void fit() { zoom.set({}); }
    void set_scale(float scale);   // what is in the middle stays there

    std::size_t count() const { return pages_.size(); }
    float scale_in(core::Rect bounds) const;
    core::Rect placed(std::size_t page, core::Rect bounds) const;

    auto watched_fields() { return std::tie(zoom, place_, drawn_, selected_); }
    void canvas(render::DrawList& dl, core::Rect bounds, const ui::WidgetNode& node);
    void handle_canvas_input(const input::InputEvent& ev, ui::WidgetNode& node, core::Rect bounds);

    static constexpr float smallest = 0.05f, largest = 16.f, largest_fit = 2.f;
    static constexpr float gap = 10.f;   // around each page, in its units

private:
    // What is at the view's left top, in the pages' units.
    struct Place {
        float x = 0.f, y = 0.f;
        bool operator==(const Place&) const = default;
    };
    struct Drawn {
        Picture picture{};
        float scale = 0.f;
    };
    struct Drag {
        core::Point from{};
        Place place{};
        bool bar = false, text = false, moved = false;
    };
    // A place in the text of a page.
    struct TextPlace {
        std::size_t page = 0, letter = 0;
        auto operator<=>(const TextPlace&) const = default;
    };
    // From where it began, which may be after its end.
    struct Selection {
        TextPlace from{}, to{};
        bool operator==(const Selection&) const = default;
    };

    float height() const { return tops_.empty() ? 0.f : tops_.back(); }
    Place shown_place(core::Rect bounds) const;   // kept within the pages; centred when they are narrower than the view
    void move_to(Place place, core::Rect bounds);
    void zoom_at(core::Point at, float scale, core::Rect bounds);
    void ask(core::Rect bounds, std::size_t first, std::size_t last);
    std::optional<Click> under(core::Point at, core::Rect bounds) const;
    Click nearest(core::Point at, core::Rect bounds) const;   // on the page there, else on the nearest
    bool is_on_text(core::Point at, core::Rect bounds) const;
    void select_at(core::Point at, std::uint8_t clicks, core::Rect bounds);
    void select_to(core::Point at, core::Rect bounds);
    void draw_places(render::DrawList& dl, core::Rect page, float scale, const std::vector<core::Rect>& places, core::Color color) const;
    bool is_selected(std::size_t page) const;
    std::pair<std::size_t, std::size_t> selected_in(std::size_t page, std::size_t letters) const;
    core::Rect bar(core::Rect bounds) const;

    std::vector<core::Size> pages_{};
    std::vector<float> tops_{};   // of each page, then the end of all
    float widest_ = 0.f;
    std::map<std::size_t, Drawn> pictures_{};
    std::map<std::size_t, PageText> texts_{};
    std::map<std::size_t, std::vector<core::Rect>> marks_{};
    std::vector<Wanted> asked_{};
    core::Rect seen_in_{};   // where it was drawn last
    core::Field<Place> place_{};
    core::Field<Selection> selected_{};
    core::Field<std::uint64_t> drawn_{0};   // counts the pictures, sizes and marks that came
    std::optional<Drag> drag_{};
};

} // namespace prism::widgets
