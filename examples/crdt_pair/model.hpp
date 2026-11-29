// The crdt_pair model, shared by its three ways of meeting: two windows wired in-process, a desktop
// window whose Doc a hub serves, and a browser page that joins that hub. Only who carries the bytes
// differs (doc/integrations/crdt.md).
#pragma once

#include <functional>
#include <prism/prism.hpp>
#include <prism/crdt/bind.hpp>

#include <cstddef>
#include <cstdio>
#include <span>
#include <string>

namespace crdt_pair {

using namespace prism;

namespace model = prism::crdt;   // the whole swap: prism::core would be the local version

enum class Mode { idle, run, hold };

// One row of the shared marker list. An item is a value whose crdt::Field members are what travel,
// one key per field: a row added on one peer and moved on the other keeps both edits.
struct Marker {
    model::Field<std::string> name{};
    model::Field<double> position{0.0};

    // A list row is a value: the view builds a Field<Marker> per row and writes it back with
    // List::set, and neither a field nor a vector<Connection> can be copied. So a marker copies by
    // value, while what the Doc shares stays its per-field keys.
    Marker() = default;
    Marker(const Marker& other) : name(other.name.get()), position(other.position.get()) {}
    Marker& operator=(const Marker& other) {
        if (this != &other) {
            name.set(other.name.get());
            position.set(other.position.get());
        }
        return *this;
    }

    // The fields that travel, named by hand: what a build without reflection (the browser) needs.
    void share(auto&& field) {
        field("name", name);
        field("position", position);
    }
};

// What a row says: its name, its position, and the control that removes it.
inline std::string marker_row_text(const Marker& marker) {
    char position[16];
    std::snprintf(position, sizeof position, "%.2f", marker.position.get());
    return marker.name.get() + "  @ " + position + "   \xc3\x97";
}

} // namespace crdt_pair

namespace prism::ui {

// A list row is a leaf painted by its value, so how a marker looks is a Widget<T> specialization
// and nothing else: no widget to build, no per-row children.
template <>
struct Widget<crdt_pair::Marker> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;
    static constexpr Height widget_h{22.f};

    static void record(DrawList& dl, const Field<crdt_pair::Marker>& field, WidgetNode& node) {
        // Filling the whole row is what makes the whole row clickable (its hit rect is what it draws).
        delegate_detail::fill_widget_bg(dl, node, widget_h);
        dl.text(crdt_pair::marker_row_text(field.get()),
                delegate_detail::make_point(X{8.f}, Y{(widget_h.raw() - 13.5f) * 0.5f}),
                13.5f, node_theme(node).text);
    }

    static void handle_input(Field<crdt_pair::Marker>&, const InputEvent&, WidgetNode&) {}
};

} // namespace prism::ui

namespace crdt_pair {

// A mixer laid out for a touch screen. Every widget shares its `.value`; the ranges, captions and
// option names stay local, so each replica can size its own controls.
struct Mixer {
    model::Field<ui::Slider<double>> gain{
        {.value = 0.5, .min = 0.0, .max = 1.0, .step = 0.01, .label = "Gain"}};

    // Four channel faders. A vertical slider draws no caption, hence the fixed labels below them.
    model::Field<ui::Slider<int, ui::Orientation::Vertical>> ch1{
        {.value = 70, .min = 0, .max = 100, .step = 1}};
    model::Field<ui::Slider<int, ui::Orientation::Vertical>> ch2{
        {.value = 55, .min = 0, .max = 100, .step = 1}};
    model::Field<ui::Slider<int, ui::Orientation::Vertical>> ch3{
        {.value = 40, .min = 0, .max = 100, .step = 1}};
    model::Field<ui::Slider<int, ui::Orientation::Vertical>> ch4{
        {.value = 85, .min = 0, .max = 100, .step = 1}};

    model::Field<ui::Dropdown<Mode>> mode{{.value = Mode::idle}};
    model::Field<bool> armed{false};

    // Shared, shown read-only: the Clap button bumps it on this replica.
    model::Field<int> claps{0};

    // Shared, one row at a time: a marker's name and position are fields of their own, so they
    // merge separately. The rows themselves are shared too, in a shared order.
    model::List<Marker> markers{};

    // What does not: a core::Field is never bound, so it lives in this window alone.
    core::Field<ui::Label<>> ch1_label{{.value = "1"}};
    core::Field<ui::Label<>> ch2_label{{.value = "2"}};
    core::Field<ui::Label<>> ch3_label{{.value = "3"}};
    core::Field<ui::Label<>> ch4_label{{.value = "4"}};
    core::Field<ui::Label<>> armed_label{{.value = "Armed"}};
    core::Field<ui::Button> clap{{.text = "Clap"}};
    core::Field<ui::Button> add_marker{{.text = "Add marker"}};
    core::Field<ui::Label<>> markers_hint{{.value = "Shared list -- click a row to remove it"}};

    model::Doc doc;   // this replica

    Mixer() {
        // simplify: a register, not a counter: two peers clapping at once count once.
        clap.observe([this](const ui::Button&) { ++claps; });
        add_marker.observe([this](const ui::Button&) { append_marker(); });
    }

    // The new row lands complete: its fields are set before it joins the list, so the other peer
    // receives one insert rather than an insert and then an edit.
    void append_marker() {
        const std::size_t n = markers.size();
        Marker marker;
        marker.name.set("Marker " + std::to_string(n + 1));
        marker.position.set(static_cast<double>(n));
        markers.push_back(std::move(marker));
    }

    // Every window's model gets this once, before its first frame: it ties each shared field to
    // its key in the Doc, so the replica is live before anything draws.
    void attach(app::AppContext&) {
#if __cpp_impl_reflection
        model::bind(doc, *this);   // every crdt::Field member, by its name
#else
        doc.bind("gain", gain);    // the manual tier: one line per field, no reflection needed
        doc.bind("ch1", ch1);
        doc.bind("ch2", ch2);
        doc.bind("ch3", ch3);
        doc.bind("ch4", ch4);
        doc.bind("mode", mode);
        doc.bind("armed", armed);
        doc.bind("claps", claps);
        doc.bind_list("markers", markers);   // its rows name their fields: Marker::share
#endif
    }

    void view(app::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.widget(gain);
            vb.hstack([&] {   // spacers spread the faders over the width, for fingers
                vb.spacer();
                vb.vstack([&] { vb.widget(ch1); vb.widget(ch1_label); });
                vb.spacer();
                vb.vstack([&] { vb.widget(ch2); vb.widget(ch2_label); });
                vb.spacer();
                vb.vstack([&] { vb.widget(ch3); vb.widget(ch3_label); });
                vb.spacer();
                vb.vstack([&] { vb.widget(ch4); vb.widget(ch4_label); });
                vb.spacer();
            });
            vb.hstack([&] {
                vb.widget(mode).tooltip("An enum travels by name");
                vb.gap(24.f);
                vb.widget(armed).tooltip("A bool is its own checkbox");
                vb.widget(armed_label);
                vb.spacer();
                vb.widget(clap).tooltip("A local button driving a shared count");
                vb.widget_readonly(claps);
            });
            vb.hstack([&] {
                vb.widget(add_marker).tooltip("Appends a shared row, complete on both replicas");
                vb.gap(12.f);
                vb.widget(markers_hint);
            });
            // A row click removes it: the row draws its own cross, and a list row is one leaf.
            // The view is built over core::List (that is the type its list() overload deduces);
            // the shared list is one, and an erase made through it travels like any other edit.
            core::List<Marker>& rows = markers;
            const std::function<void(std::size_t, const Marker&)> remove =
                [this](std::size_t index, const Marker&) { markers.erase(index); };
            vb.list(rows, remove).follow_tail();
        });
    }
};

// A Hub or a Client carries its peer's bytes in from another thread; they have to be drained where
// the Doc lives. Its waker posts that drain on the logic thread, and the deferred post covers
// whatever arrived before the waker existed.
template <typename Peer>
void drain_on_logic_thread(app::AppContext& ctx, Peer& peer) {
    const auto drain = [&peer] { peer.drain(); };
    peer.set_waker([poster = ctx.poster(), drain] { poster(drain); });
    ctx.post_deferred(drain);
}

} // namespace crdt_pair
