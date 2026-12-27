#pragma once
// prism.image_view(): a picture that is zoomed and moved, placed with vb.canvas(handle).

#include "bound_handles.hpp"
#include <prism/widgets/image_view.hpp>

struct SlotImageView : SlotBase {
    prism::widgets::ImageView view;
    void build(ViewBuilder& vb) override { vb.canvas(view); }
};

struct BoundImageView {
    using View = prism::widgets::ImageView;

    std::shared_ptr<void> owner;
    View* view = nullptr;

    void set_image(const std::optional<nb::bytes>& data) const {
        list_op_dispatch(owner, [v = view, picture = data ? image_of_bytes(*data, "set_image()") : nullptr,
                                 moving = data ? frames_of_bytes(*data) : nullptr] { v->show(picture, moving); });
    }
    using PySpot = std::tuple<float, float, float, float, std::string>;   // x, y, width, height, tip
    void set_spots(const std::vector<PySpot>& given) const {
        std::vector<View::Spot> spots;
        spots.reserve(given.size());
        for (const auto& [x, y, width, height, tip] : given)
            spots.push_back({prism::core::Rect{prism::core::Point{X{x}, Y{y}}, prism::core::Size{Width{width}, Height{height}}}, tip});
        list_op_dispatch(owner, [v = view, spots = std::move(spots)] { v->set_spots(spots); });
    }
    void show_spot(std::optional<std::size_t> spot) const { list_op_dispatch(owner, [v = view, spot] { v->show_spot(spot); }); }
    Connection observe_spot_click(nb::callable cb) const {
        auto c = view->spot_clicked.connect(WeakCallback(cb));
        c.keep_alive(owner);
        return c;
    }
    std::optional<std::pair<int, int>> size() const {
        return dispatch_sync_read<std::optional<std::pair<int, int>>>([v = view]() -> std::optional<std::pair<int, int>> {
            const auto& picture = v->image.get();
            return picture ? std::optional{std::pair{picture->width(), picture->height()}} : std::nullopt;
        });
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

inline void bind_image_view(nb::module_& m) {
    nb::class_<BoundImageView>(m, "BoundImageView", nb::dynamic_attr(), nb::is_weak_referenceable(),
                               "Bound handle for a Model's image view (prism.image_view()): the wheel zooms where the pointer "
                               "is, a drag moves the picture, a double click goes from all of it to its real size and back.")
        .def("set_image", &BoundImageView::set_image, nb::arg("data").none(),
             "Shows this image file (its bytes); None shows nothing. A GIF plays. Another picture of the same size keeps the zoom and "
             "the place. ValueError for a file that cannot be read. Any thread.")
        .def("set_spots", &BoundImageView::set_spots, nb::arg("spots"),
             "Places in the picture that one can click, each (x, y, width, height, tip) in its pixels: outlined under the pointer, "
             "where the tip is said. Where two lie over each other the last one is meant. Another picture has none until it is "
             "given its own. Any thread.")
        .def("show_spot", &BoundImageView::show_spot, nb::arg("index").none(),
             "Outlines one of these places until another is given, or None, and brings it to the middle when the picture is larger "
             "than the view. Any thread.")
        .def("observe_spot_click", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundImageView&>(self).observe_spot_click(cb), cb);
        }, nb::arg("callback"),
           "cb(index) when one of the places set_spots() gave is clicked, by its place in that list. Subscribe before the app "
           "runs. The subscription lives as long as this handle (or its Model) does.")
        .def_prop_ro("size", &BoundImageView::size, "(width, height) of the picture in its own pixels, or None.")
        .def_prop_rw("zoom", &BoundImageView::zoom, &BoundImageView::set_zoom, nb::for_setter(nb::arg("scale").none()),
                     "How large a pixel of the picture is drawn, or None while all of it is shown, as large as the room there "
                     "is but no larger than it is. Any thread; writes are posted.");
}
