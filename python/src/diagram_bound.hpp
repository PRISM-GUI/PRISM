#pragma once
// prism.Diagram: the handle for nodes::Diagram, a read-only board of cards and links (vb.diagram).

#include "common.hpp"
#include <nanobind/stl/map.h>
#include <array>
#include <prism/nodes/diagram.hpp>
#include <prism/raster/diagram_picture.hpp>
#include <prism/render/png_encode.hpp>
#include <string_view>

namespace diagram_names {
using namespace prism::nodes;

template <typename E, std::size_t N>
E parse(const char* what, const std::pair<std::string_view, E> (&table)[N], const std::string& name) {
    for (const auto& [text, value] : table)
        if (text == name) return value;
    std::string allowed;
    for (const auto& [text, value] : table) allowed += (allowed.empty() ? "" : ", ") + std::string{text};
    throw nb::value_error((std::string{what} + ": unknown '" + name + "', expected one of " + allowed).c_str());
}

inline constexpr std::pair<std::string_view, Emphasis> emphases[] = {
    {"normal", Emphasis::normal}, {"flagged", Emphasis::flagged}, {"muted", Emphasis::muted}};
inline constexpr std::pair<std::string_view, LinkStyle> styles[] = {
    {"solid", LinkStyle::solid}, {"dashed", LinkStyle::dashed}, {"thick", LinkStyle::thick},
    {"hidden", LinkStyle::hidden}};
inline constexpr std::pair<std::string_view, LinkHead> heads[] = {
    {"arrow", LinkHead::arrow}, {"triangle", LinkHead::triangle}, {"diamond", LinkHead::diamond},
    {"open_diamond", LinkHead::open_diamond}, {"none", LinkHead::none}, {"open", LinkHead::open}, {"cross", LinkHead::cross}};
inline constexpr std::pair<std::string_view, TidyDirection> directions[] = {
    {"left_to_right", TidyDirection::left_to_right}, {"top_to_bottom", TidyDirection::top_to_bottom}};

inline constexpr std::pair<std::string_view, NoteSide> sides[] = {
    {"over", NoteSide::over}, {"left", NoteSide::left}, {"right", NoteSide::right}};

inline constexpr std::pair<std::string_view, CardShape> shapes[] = {
    {"card", CardShape::card}, {"decision", CardShape::decision}, {"store", CardShape::store}, {"terminal", CardShape::terminal}};

inline CardShape shape(const std::string& s) { return parse("shape", shapes, s); }
inline NoteSide side(const std::string& s) { return parse("side", sides, s); }
inline Emphasis emphasis(const std::string& s) { return parse("emphasis", emphases, s); }
inline LinkStyle style(const std::string& s) { return parse("style", styles, s); }
inline LinkHead head(const std::string& s) { return parse("head", heads, s); }
inline TidyDirection direction(const std::string& s) { return parse("direction", directions, s); }
} // namespace diagram_names

// What the board and the Python handle share. The callbacks live here, not on the handle, so they
// last as long as the board does; the Diagram's std::functions only point at this state.
struct DiagramState {
    prism::nodes::Diagram diagram;
    PyHolder on_click, on_activate, on_link_click;

    DiagramState() {
        diagram.on_click = [this](prism::nodes::CardId id) { call(on_click, id); };
        diagram.on_activate = [this](prism::nodes::CardId id) { call(on_activate, id); };
        diagram.on_link_click = [this](prism::nodes::LinkId id) { call(on_link_click, id); };
    }

    static void call(PyHolder& slot, std::uint32_t id) {   // id: a CardId or a LinkId
        if (!Py_IsInitialized()) return;
        nb::gil_scoped_acquire gil;
        const nb::object cb = slot.obj;   // a copy: the callback may set a new one
        if (!cb.is_valid() || cb.is_none()) return;
        try { cb(id); } catch (...) { report_python_callback_error(); }
    }
};

struct PyDiagram {
    std::shared_ptr<DiagramState> state = std::make_shared<DiagramState>();

    prism::nodes::Diagram& diagram() const { return state->diagram; }
    std::shared_ptr<prism::nodes::Diagram> shared_diagram() const {
        return std::shared_ptr<prism::nodes::Diagram>(state, &state->diagram);
    }

    template <typename Fn>
    void post(Fn fn) {
        auto d = &state->diagram;
        list_op_dispatch(state, [d, fn = std::move(fn)] { fn(*d); });
    }

    prism::nodes::CardId add(std::string title, std::string subtitle, std::string family, std::pair<float, float> at,
                             std::string tooltip, std::vector<std::string> lines, prism::nodes::GroupId group,
                             const std::string& emphasis, const std::string& shape) {
        auto d = &state->diagram;
        const auto e = diagram_names::emphasis(emphasis);
        const auto s = diagram_names::shape(shape);
        return dispatch_sync_read<prism::nodes::CardId>([=, lines = std::move(lines)] {
            return d->add({.title = title, .subtitle = subtitle, .family = family,
                           .at = prism::core::Point{X{at.first}, Y{at.second}}, .tooltip = tooltip,
                           .lines = lines, .emphasis = e, .group = group, .shape = s});
        });
    }

    prism::nodes::LinkId connect(prism::nodes::CardId from, prism::nodes::CardId to, std::string label,
                                 const std::string& style, const std::string& head, const std::string& emphasis, int span,
                                 bool both_ways, prism::nodes::GroupId from_group, prism::nodes::GroupId to_group) {
        auto d = &state->diagram;
        const prism::nodes::LinkOptions opt{.label = std::move(label), .style = diagram_names::style(style),
                                            .head = diagram_names::head(head), .span = span,
                                            .emphasis = diagram_names::emphasis(emphasis), .both_ways = both_ways,
                                            .from_group = from_group, .to_group = to_group};
        return dispatch_sync_read<prism::nodes::LinkId>([=] { return d->connect(from, to, opt); });
    }

    std::vector<prism::nodes::LinkId> links_between(prism::nodes::CardId from, prism::nodes::CardId to) const {
        auto d = &state->diagram;
        return dispatch_sync_read<std::vector<prism::nodes::LinkId>>([=] { return d->links_between(from, to); });
    }

    prism::nodes::GroupId add_group(std::string title, prism::nodes::GroupId parent, const std::optional<std::string>& direction) {
        auto d = &state->diagram;
        const auto way = direction ? std::optional{diagram_names::direction(*direction)} : std::nullopt;
        return dispatch_sync_read<prism::nodes::GroupId>([=, title = std::move(title)] { return d->add_group(title, parent, way); });
    }

    void note(std::string text, prism::nodes::CardId from, std::optional<prism::nodes::CardId> to, const std::string& side) {
        post([text = std::move(text), from, to = to.value_or(from), s = diagram_names::side(side)](prism::nodes::Diagram& g) { g.add_note(text, from, to, s); });
    }

    std::optional<prism::nodes::CardId> selected_card() const {
        auto d = &state->diagram;
        return dispatch_sync_read<std::optional<prism::nodes::CardId>>([d] { return d->selected_card(); });
    }

    void select(prism::nodes::CardId id) {
        post([id](prism::nodes::Diagram& g) { g.select(id); });
    }

    std::optional<prism::nodes::LinkId> selected_link() const {
        auto d = &state->diagram;
        return dispatch_sync_read<std::optional<prism::nodes::LinkId>>([d] { return d->selected_link(); });
    }

    void set_card_emphasis(prism::nodes::CardId id, const std::string& emphasis) {
        post([id, e = diagram_names::emphasis(emphasis)](prism::nodes::Diagram& g) { g.set_card_emphasis(id, e); });
    }
    void set_link_emphasis(prism::nodes::LinkId id, const std::string& emphasis) {
        post([id, e = diagram_names::emphasis(emphasis)](prism::nodes::Diagram& g) { g.set_link_emphasis(id, e); });
    }
    void set_dependencies(bool on) {
        post([on](prism::nodes::Diagram& g) { g.set_dependencies(on); });
    }
    using Texts = std::vector<std::pair<std::string, std::string>>;
    void set_legend(const Texts& links, Texts families) {
        prism::nodes::Legend legend{.families = std::move(families)};
        for (const auto& [emphasis, text] : links) legend.links.emplace_back(diagram_names::emphasis(emphasis), text);
        post([legend = std::move(legend)](prism::nodes::Diagram& g) { g.set_legend(legend); });
    }
    void set_direction(const std::string& direction) {
        post([dir = diagram_names::direction(direction)](prism::nodes::Diagram& g) { g.set_direction(dir); });
    }

    nb::bytes png(int max_side) {
        if (max_side < 1 || max_side > 8192) throw nb::value_error("Diagram.png: max_side must be from 1 to 8192");
        auto d = &state->diagram;
        const auto file = dispatch_sync_read<std::vector<std::uint8_t>>([d, max_side] {
            const auto picture = prism::raster::draw_diagram(*d, max_side);
            return prism::render::encode_png(picture.width, picture.height, picture.rgba);
        });
        return nb::bytes(file.data(), file.size());
    }

    std::string svg(bool light) const {
        auto d = &state->diagram;
        return dispatch_sync_read<std::string>([d, light] {
            return prism::raster::diagram_svg(*d, light ? prism::ui::light_theme() : prism::ui::dark_theme());
        });
    }

    std::vector<prism::nodes::CardId> cards() const {
        auto d = &state->diagram;
        return dispatch_sync_read<std::vector<prism::nodes::CardId>>([d] { return d->cards(); });
    }

    std::pair<float, float> position(prism::nodes::CardId id) const {
        auto d = &state->diagram;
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

    int weight(prism::nodes::CardId from, prism::nodes::CardId to) const {
        auto d = &state->diagram;
        return dispatch_sync_read<int>([d, from, to] { return d->weight(from, to); });
    }

    // Under the GIL, which is also what the board's calls take: no posting needed.
    void on_click(nb::callable cb) { state->on_click.obj = std::move(cb); }
    void on_activate(nb::callable cb) { state->on_activate.obj = std::move(cb); }
    void on_link_click(nb::callable cb) { state->on_link_click.obj = std::move(cb); }

    // simplify: a callback's references are visited and dropped here only; one closing over its own
    // board (not its handle) stays until the board goes.
    static int traverse(PyObject* self, visitproc visit, void* arg) {
        Py_VISIT(Py_TYPE(self));
        if (!nb::inst_ready(self)) return 0;
        auto& st = *nb::inst_ptr<PyDiagram>(self)->state;
        Py_VISIT(st.on_click.obj.ptr());
        Py_VISIT(st.on_activate.obj.ptr());
        Py_VISIT(st.on_link_click.obj.ptr());
        return 0;
    }
    static int clear(PyObject* self) {
        if (!nb::inst_ready(self)) return 0;
        auto& st = *nb::inst_ptr<PyDiagram>(self)->state;
        st.on_click.obj.reset();
        st.on_activate.obj.reset();
        st.on_link_click.obj.reset();
        return 0;
    }
};

inline PyType_Slot py_diagram_type_slots[] = {
    {Py_tp_traverse, (void*)PyDiagram::traverse},
    {Py_tp_clear, (void*)PyDiagram::clear},
    {0, nullptr},
};
