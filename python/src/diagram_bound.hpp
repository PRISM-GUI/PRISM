#pragma once
// prism.Diagram: the handle for nodes::Diagram, a read-only board of cards and links (vb.diagram).

#include "common.hpp"
#include <nanobind/stl/map.h>
#include <prism/nodes/diagram.hpp>

struct PyDiagram {
    std::shared_ptr<prism::nodes::Diagram> diagram = std::make_shared<prism::nodes::Diagram>();

    template <typename Fn>
    void post(Fn fn) {
        auto d = diagram.get();
        list_op_dispatch(diagram, [d, fn = std::move(fn)] { fn(*d); });
    }

    prism::nodes::CardId add(std::string title, std::string subtitle, std::string family, std::pair<float, float> at) {
        auto d = diagram.get();
        return dispatch_sync_read<prism::nodes::CardId>([=] {
            return d->add({.title = title, .subtitle = subtitle, .family = family,
                           .at = prism::core::Point{X{at.first}, Y{at.second}}});
        });
    }

    std::vector<prism::nodes::CardId> cards() const {
        auto d = diagram.get();
        return dispatch_sync_read<std::vector<prism::nodes::CardId>>([d] { return d->cards(); });
    }

    std::pair<float, float> position(prism::nodes::CardId id) const {
        auto d = diagram.get();
        auto at = dispatch_sync_read<std::optional<std::pair<float, float>>>([d, id]() -> std::optional<std::pair<float, float>> {
            try {
                auto p = d->position(id);
                return std::pair{p.x.raw(), p.y.raw()};
            } catch (const std::out_of_range&) {
                return std::nullopt;
            }
        });
        if (!at) throw nb::index_error("Diagram.position: no such card");
        return *at;
    }

    void set_callback(nb::object self, const char* name, nb::callable cb) {
        self.attr("__dict__")[name] = cb;
        auto weak = std::make_shared<WeakCallback>(cb);
        const bool click = std::string_view(name) == "_on_click";
        post([weak, click](prism::nodes::Diagram& d) {
            auto call = [weak](prism::nodes::CardId id) { (*weak)(id); };
            (click ? d.on_click : d.on_activate) = call;
        });
    }
};
