#pragma once
// prism.page_view(): the pages of a document one under another, placed with vb.canvas(handle).

#include "bound_handles.hpp"
#include <nanobind/stl/array.h>
#include <prism/widgets/page_view.hpp>

struct SlotPageView : SlotBase {
    prism::widgets::PageView view;
    void build(ViewBuilder& vb) override { vb.canvas(view); }
};

struct BoundPageView {
    using View = prism::widgets::PageView;
    using Box = std::array<float, 4>;   // x, y, width, height
    using Letter = std::tuple<float, float, float, float, std::string>;

    std::shared_ptr<void> owner;
    View* view = nullptr;

    void show(const std::vector<std::pair<float, float>>& sizes) const {
        std::vector<Size> pages;
        for (const auto& [width, height] : sizes) {
            if (!(width > 0.f) || !(height > 0.f)) throw nb::value_error("show(): a page has a width and a height above 0");
            pages.push_back({Width{width}, Height{height}});
        }
        list_op_dispatch(owner, [v = view, pages] { v->show(pages); });
    }
    void set_picture(std::size_t page, const nb::bytes& rgba, int width, int height, float scale) const {
        const auto* first = reinterpret_cast<const std::uint8_t*>(rgba.c_str());
        if (width <= 0 || height <= 0 || rgba.size() != 4 * static_cast<std::size_t>(width) * static_cast<std::size_t>(height))
            throw nb::value_error("set_picture(): rgba holds four bytes for each of width x height pixels");
        const auto made = prism::render::Image::from_rgba(width, height, std::vector<std::uint8_t>(first, first + rgba.size()));
        if (!made) throw nb::value_error(made.error().c_str());
        list_op_dispatch(owner, [v = view, page, picture = *made, scale] { v->set_picture(page, picture, scale); });
    }
    void set_marks(std::size_t page, const std::vector<Box>& boxes) const {
        std::vector<Rect> marks;
        for (const auto& [x, y, w, h] : boxes) marks.push_back({Point{X{x}, Y{y}}, Size{Width{w}, Height{h}}});
        list_op_dispatch(owner, [v = view, page, marks] { v->set_marks(page, marks); });
    }
    void clear_marks() const {
        list_op_dispatch(owner, [v = view] { v->clear_marks(); });
    }
    void set_text(std::size_t page, const std::vector<Letter>& letters) const {
        std::vector<prism::widgets::PageLetter> placed;
        placed.reserve(letters.size());
        for (const auto& [x, y, w, h, text] : letters) placed.push_back({{Point{X{x}, Y{y}}, Size{Width{w}, Height{h}}}, text});
        list_op_dispatch(owner, [v = view, page, placed] { v->set_text(page, placed); });
    }
    std::string selection() const {
        return dispatch_sync_read<std::string>([v = view] { return v->selected_text(); });
    }
    void clear_selection() const {
        list_op_dispatch(owner, [v = view] { v->clear_selection(); });
    }
    void go_to(std::size_t page, float y) const {
        list_op_dispatch(owner, [v = view, page, y] { v->go_to(page, y); });
    }
    std::size_t page() const {
        return dispatch_sync_read<std::size_t>([v = view] { return v->current.get(); });
    }
    std::optional<float> zoom() const {
        return dispatch_sync_read<std::optional<float>>([v = view] {
            const auto z = v->zoom.get();
            return z.fits ? std::nullopt : std::optional{z.scale};
        });
    }
    void set_zoom(std::optional<float> scale) const {
        if (scale && !(*scale > 0.f)) throw nb::value_error("zoom: must be above 0, or None");
        list_op_dispatch(owner, [v = view, scale] {
            if (scale) v->set_scale(*scale);
            else v->fit();
        });
    }
};

inline nb::object keep_connection(nb::object self, Connection conn, nb::callable cb);   // py_model.hpp, which needs the handle above

template <typename Connect>
nb::object observe_pages(nb::object self, nb::callable cb, Connect connect) {
    auto& h = nb::cast<BoundPageView&>(self);
    auto connection = connect(*h.view, WeakCallback(cb));
    connection.keep_alive(h.owner);
    return keep_connection(self, std::move(connection), cb);
}

inline void bind_page_view(nb::module_& m) {
    using View = BoundPageView::View;
    nb::class_<BoundPageView>(m, "BoundPageView", nb::dynamic_attr(), nb::is_weak_referenceable(),
                              "Bound handle for a Model's page view (prism.page_view()): the pages of a document one under another. "
                              "The wheel goes through them, Ctrl+wheel zooms, a drag moves them.")
        .def("show", &BoundPageView::show, nb::arg("sizes"),
             "The (width, height) of each page, in any unit (a PDF's points). The place and the zoom are kept, and the old "
             "pictures shown until the new ones come: for another document, call go_to(0) too. Any thread.")
        .def("on_wanted", [](nb::object self, nb::callable cb) {
                return observe_pages(self, cb, [](View& view, WeakCallback call) {
                    return view.wanted.connect([call](const std::vector<View::Wanted>& pages) {
                        std::vector<std::size_t> numbers;
                        for (const auto& each : pages) numbers.push_back(each.page);
                        (void)try_post_any_thread([call, numbers, scale = pages.empty() ? 1.f : pages.front().scale] { call(numbers, scale); });
                    });
                });
            }, nb::arg("callback"),
             "cb(pages, scale) with the numbers of the pages that lack a picture for how large they are drawn, those in sight first; each "
             "call takes the place of the one before. `scale`: pixels of the window per unit of the page. Answer with set_picture(), "
             "from any thread. Returns a Connection.")
        .def("set_picture", &BoundPageView::set_picture, nb::arg("page"), nb::arg("rgba"), nb::arg("width"), nb::arg("height"), nb::arg("scale"),
             "What a page looks like: four bytes a pixel, row by row. Any number of pixels: twice as many as `scale` asks for are sharp "
             "on a dense screen. `scale`: the one on_wanted told. Any thread.")
        .def("set_text", &BoundPageView::set_text, nb::arg("page"), nb::arg("letters"),
             "The text of a page, so that it can be selected and copied (Ctrl+C): (x, y, width, height, text) for each letter in the "
             "order one reads them, in the page's units; the text of a line's last one ends with \"\\n\". Give it with the picture: it "
             "is forgotten with it. Any thread.")
        .def_prop_ro("selection", &BoundPageView::selection, "The selected text.")
        .def("clear_selection", &BoundPageView::clear_selection, "Selects nothing. Any thread.")
        .def("on_click", [](nb::object self, nb::callable cb) {
                return observe_pages(self, cb, [](View& view, WeakCallback call) {
                    return view.clicked.connect([call](const View::Click& click) {
                        call(click.page, click.at.x.raw(), click.at.y.raw(), prism::input::mods::shortcut(click.mods));
                    });
                });
            }, nb::arg("callback"), "cb(page, x, y, ctrl) for a click on a page, in its units; ctrl: with Ctrl, or Cmd on a Mac. Returns a Connection.")
        .def("on_page", [](nb::object self, nb::callable cb) {
                return observe_pages(self, cb, [](View& view, WeakCallback call) { return view.current.on_change().connect(call); });
            }, nb::arg("callback"), "cb(page) when another page is the one read. Returns a Connection.")
        .def("set_marks", &BoundPageView::set_marks, nb::arg("page"), nb::arg("boxes"),
             "Lights (x, y, width, height) places of a page, in its units; none takes them away. Any thread.")
        .def("clear_marks", &BoundPageView::clear_marks, "Takes the marks of all pages away. Any thread.")
        .def("go_to", &BoundPageView::go_to, nb::arg("page"), nb::arg("y") = 0.f, "Shows a page, from `y` in its units. Any thread.")
        .def_prop_ro("page", &BoundPageView::page, "The number of the page that is read, from 0.")
        .def_prop_rw("zoom", &BoundPageView::zoom, &BoundPageView::set_zoom, nb::for_setter(nb::arg("scale").none()),
                     "How large a unit of the pages is drawn, or None while they take the width there is. Any thread; writes are posted.");
}
