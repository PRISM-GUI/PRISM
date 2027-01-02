#include "popups_tab.hpp"

#include <fmt/format.h>

#include <string>
#include <utility>

namespace gallery {

PopupsTab::PopupsTab() {
    wire.on(ask, [this](const auto&) { show(confirm); });
    wire.on(rename, [this](const auto&) { show(rename_dialog); });
    wire.on(options, [this](const auto&) { show(options_popup); });
    wire.on(open_file, [this](const auto&) { choose(prism::app::FileDialogKind::Open); });
    wire.on(save_file, [this](const auto&) { choose(prism::app::FileDialogKind::Save); });
    wire.on(message, [this](const auto&) {
        if (ctx) ctx->show_message(prism::app::MessageKind::Info, "PRISM", "A message box from the platform.");
        say("Message box asked for");
    });
    wire.on(confirm, [this](const prism::ui::Dialog& d) {
        if (!d.open) say(d.chosen == 0 ? "Deleted (pretend)" : "Delete cancelled");
    });
    wire.on(rename_dialog, [this](const prism::ui::Dialog& d) {
        if (!d.open) say(d.chosen == 0 ? fmt::format("Renamed to {}{}", value(new_name),
                                                     value(backup) ? " (backup kept)" : "")
                                       : "Rename cancelled");
    });
    wire.on(edit_menu, [this](const prism::ui::ContextMenu& m) {
        if (m.chosen) say("Context menu: " + m.items[*m.chosen].text);
    });
}

void PopupsTab::choose(prism::app::FileDialogKind kind) {
    if (!ctx) return;
    ctx->choose_files({.kind = kind, .title = kind == prism::app::FileDialogKind::Save ? "Save as" : "Open",
                       .filters = {{"Text files", "txt;md"}, {"All files", "*"}}, .start = {}},
                      [this](prism::app::FileDialogResult r) {
                          say(!r.error.empty() ? "File dialog: " + r.error
                              : r.paths.empty() ? std::string("File dialog cancelled")
                                                : "Chose " + r.paths.front());
                      });
}

void PopupsTab::dropped(const prism::input::FileDrop& drop) {
    say(fmt::format("Dropped {} file(s): {}", drop.paths.size(), drop.paths.front()));
}

void PopupsTab::view(prism::app::ViewBuilder& vb) {
    const auto line = [&vb](auto& button, auto& says) {
        vb.hstack([&] {
            vb.widget(button);
            vb.gap(12.f);
            vb.widget(says);
            vb.spacer();
        });
    };
    vb.widget(hint);
    vb.hstack([&] {
        vb.group("In the window", [&] {
            line(ask, ask_says);
            line(rename, rename_says);
            line(options, options_says);
            // Declared here, it opens here: a non-modal popup is placed at its declaration.
            vb.popup(options_popup, [&](prism::app::ViewBuilder& p) { p.vstack(grid, snap); });
        });
        vb.group("From the system", [&] {
            line(open_file, open_says);
            line(save_file, save_says);
            line(message, message_says);
        });
    });
    vb.widget(result);
    vb.spacer();   // the page fills the tab, so a right-click anywhere on it is inside
    vb.context_menu(edit_menu);
    vb.dialog(confirm);
    vb.dialog(rename_dialog, [&](prism::app::ViewBuilder& d) {
        d.form([&] {
            d.form_row("Name", new_name).focus_on_open();
            d.form_row("Type", file_type).tooltip("A dropdown inside a dialog: its list opens over the dialog");
            d.form_row("Keep a backup", backup);
        });
    });
}

void PopupsTab::say(std::string text) { result.set({std::move(text)}); }

} // namespace gallery
