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
        .def_prop_ro("size", &BoundImageView::size, "(width, height) of the picture in its own pixels, or None.")
        .def_prop_rw("zoom", &BoundImageView::zoom, &BoundImageView::set_zoom, nb::for_setter(nb::arg("scale").none()),
                     "How large a pixel of the picture is drawn, or None while all of it is shown, as large as the room there "
                     "is but no larger than it is. Any thread; writes are posted.");
}
