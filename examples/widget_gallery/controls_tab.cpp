#include "controls_tab.hpp"

#include <fmt/format.h>

#include <string>

namespace gallery {

ControlsTab::ControlsTab(prism::core::Field<Theme>& theme_pref) : theme(theme_pref) {
    wire.on_any([this] { update(); }, name, fruit, copies, scale, notify, quality, theme);
    wire.on(volume, [this](const prism::ui::Slider<>& v) {
        progress.update([&](auto& p) { p.value = v.value; p.label = fmt::format("{:.0f}%", v.value * 100); });
        update();
    });
    wire.on(busy, [this](const prism::ui::Checkbox& b) { progress.update([&](auto& p) { p.busy = b.checked; }); });
    wire.on(reset, [this](const auto&) { clear(); });
    wire.on(trash, [this](const auto&) { set_value(name, ""); });
    update();
}

void ControlsTab::view(prism::app::ViewBuilder& vb) {
    vb.hstack([&] {
        vb.group("A form", [&] { form(vb); });
        vb.group("Settings", [&] {
            vb.widget(lock).tooltip("Greys out the settings below");
            vb.enabled_if(unlocked, [&] { settings(vb); });
        });
    });
    vb.widget(progress).tooltip("Follows the Volume slider");
    vb.widget(busy).tooltip("For work whose length is unknown");
    vb.widget(summary);
}

void ControlsTab::form(prism::app::ViewBuilder& vb) {
    vb.form([&] {
        vb.form_row("Name", name).tooltip("A text field: selection, clipboard, undo, input methods");
        vb.form_row("Password", secret).tooltip("A password field: shows dots, never copies");
        vb.form_row("Fruit", fruit).tooltip("A combo box: type freely, or pick a suggestion with the arrows");
        vb.form_row("Port", port).tooltip("A choice among options known at run time, nothing else");
    });
    vb.hstack([&] {
        vb.widget(save).enabled(has_name).tooltip("Enabled once the name is filled in");
        vb.widget(reset).tooltip("A quieter button: clears the form");
        vb.widget(trash).tooltip("An icon-only button needs a tooltip as its name");
        vb.spacer();
    });
}

void ControlsTab::settings(prism::app::ViewBuilder& vb) {
    vb.hstack([&] {
        vb.widget(copies).tooltip("Whole numbers: arrows, the wheel, or type a value");
        vb.widget(scale).tooltip("Steps of 0.25");
        vb.widget(theme).tooltip("An enum field is a dropdown. This one switches the theme, and is remembered");
        vb.spacer();
    });
    vb.widget(volume).tooltip("Drag, click, or use the arrow keys");
    vb.hstack([&] {
        vb.widget(quality).tooltip("An enum shown as radio buttons");
        vb.gap(24.f);
        vb.widget(notify).tooltip("A checkbox");
        vb.spacer();
    });
}

void ControlsTab::update() {
    summary.set({fmt::format("{} · {} · {} × {:.2f} · {} · notifications {}",
                             value(name).empty() ? "nobody" : value(name),
                             value(fruit).empty() ? "no fruit" : value(fruit),
                             value(copies), value(scale),
                             value(quality) == Quality::Draft  ? "draft"
                             : value(quality) == Quality::Best ? "best" : "normal",
                             value(notify) ? "on" : "off")});
}

void ControlsTab::clear() {
    set_value(name, "");
    set_value(fruit, "");
    set_value(copies, 2);
    set_value(volume, 0.6);
    set_value(notify, true);
}

} // namespace gallery
