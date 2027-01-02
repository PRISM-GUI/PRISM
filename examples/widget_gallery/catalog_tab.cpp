#include "catalog_tab.hpp"

#include <prism/ui/icons.hpp>

#include <algorithm>

#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace gallery {

void Waves::canvas(prism::render::DrawList& dl, prism::core::Rect bounds, const prism::ui::WidgetNode& node) {
    const float middle = bounds.extent.h.raw() / 2.f;
    std::vector<prism::core::Point> line;
    for (float x = 0.f; x <= bounds.extent.w.raw(); x += 2.f)
        line.push_back({prism::core::X{x}, prism::core::Y{middle - 0.4f * middle * std::sin(x * 0.03f) * std::cos(x * 0.004f)}});
    dl.polyline(line, node.theme->accent, 2.f);
}

// Grey lines where a book has words.
static prism::widgets::PageView::Picture printed_page(unsigned number) {
    constexpr int width = 300, height = 420, margin = 30, line = 14;
    std::vector<std::uint8_t> pixels(4 * width * height, 255);
    for (int y = margin; y < height - margin; ++y)
        for (int x = margin; x < width - margin; ++x) {
            const unsigned row = static_cast<unsigned>((y - margin) / line);
            const int end = width - margin - ((row * 7 + number) % 9 == 0 ? 120 : 0);
            if ((y - margin) % line < 5 && x < end && row != 1)
                std::fill_n(pixels.begin() + 4 * (y * width + x), 3, static_cast<std::uint8_t>(row == 0 ? 60 : 170));
        }
    return *prism::render::Image::from_rgba(width, height, std::move(pixels));
}

Samples::Samples() : chore_tree{prism::ui::wrap_tree_storage(chores)} {
    for (auto s : {"Milk", "Eggs", "Flour", "Sugar"}) list.push_back(s);
    for (const auto& icon : prism::ui::icons::all()) icon_names.push_back(std::string{icon.glyph} + "  " + std::string{icon.name});
    for (auto f : {"main.cpp", "app.hpp", "README.md"}) {
        files.push_back(f);
        file_pages.emplace(f, prism::ui::Label<>{std::string("The page of ") + f});
    }
    for (std::size_t i = chore_tree.rows.size(); i-- > 0;)   // open the rooms
        if (chore_tree.rows[i].has_children) chore_tree.expand(chore_tree.rows[i].id);
    chore_tree.selected.set(std::nullopt);
    const auto start = calls.add({.title = "main", .subtitle = "app.cpp"});
    const auto parse = calls.add({.title = "parse", .subtitle = "parser.cpp"});
    calls.link(start, parse);
    calls.link(parse, calls.add({.title = "report", .subtitle = "errors.cpp"}));
    looked_at.show(picture_of("landscape.svg", 960));
    book.show(std::vector<prism::core::Size>(3, {prism::core::Width{300}, prism::core::Height{420}}));
    for (std::size_t page = 0; page < 3; ++page) book.set_picture(page, printed_page(static_cast<unsigned>(page)), 1.f);   // so few that none is forgotten
    std::vector<double> xs, ys;
    for (int i = 0; i < 200; ++i) {
        xs.push_back(i * 0.05);
        ys.push_back(std::sin(i * 0.05) * std::exp(-i * 0.005));
    }
    plot.add_series(prism::plot::XYData{std::move(xs), std::move(ys)},
                    prism::plot::SeriesStyle{prism::plot::default_series_colors(prism::ui::default_theme())[0], 2.f});
    wire.on(open_dialog, [this](const auto&) { show(dialog); });
    wire.on(open_popup, [this](const auto&) { show(popup); });
    wire.on(open_chooser, [this](const auto&) {
        std::vector<prism::widgets::Chooser::Row> rows;
        for (const auto& icon : prism::ui::icons::all())
            rows.push_back({std::string{icon.glyph} + "  " + std::string{icon.name}, [this, name = std::string{icon.name}] { chosen.set({"You chose " + name}); }});
        chooser.open(std::move(rows), "Which icon?");
    });
}

std::vector<Entry> catalog_entries(Samples& s) {
    using E = Entry;
    auto one = [](auto& field) { return [&field](Vb& vb) { vb.widget(field); }; };
    return {
        E{"Controls", "", "What the user clicks, ticks, drags, types or picks, and what shows a value back.", "", nullptr},
        E{"TextField", "Controls", "One line of text: selection, clipboard, undo, input methods, right-to-left text.",
          "core::Field<ui::TextField<>> name{{.placeholder = \"Name\"}};", one(s.text)},
        E{"Password", "Controls", "A text field that shows dots and never copies its text.",
          "core::Field<ui::Password<>> secret{{.placeholder = \"Password\"}};", one(s.password)},
        E{"TextArea", "Controls", "Several lines with word wrap and a scrollbar. .read_only shows text that can be copied, .font picks prose or code.",
          "core::Field<ui::TextArea<>> notes{{.rows = 6}};", one(s.area)},
        E{"ComboBox", "Controls", "Free text with suggestions: type, or pick one with the arrows and Enter.",
          "core::Field<ui::ComboBox> fruit{{.options = {\"Apple\", \"Banana\"}}};", one(s.combo)},
        E{"SpinBox", "Controls", "A number with steppers: arrows, the wheel, or type it. Integers or decimals.",
          "core::Field<ui::SpinBox<int>> copies{{.value = 1, .min = 1, .max = 99}};", one(s.spin)},
        E{"Slider", "Controls", "A value in a range: drag, click, or the arrows. A label shows the value.",
          "core::Field<ui::Slider<>> volume{{.value = 30, .max = 100, .step = 1, .label = \"Volume\", .unit = \"%\"}};",
          one(s.slider)},
        E{"Checkbox", "Controls", "On or off, with a label. A plain Field<bool> is a checkbox too.",
          "core::Field<ui::Checkbox> remember{{.label = \"Remember me\"}};", one(s.check)},
        E{"Radio", "Controls", "One choice among an enum's values, all visible. RadioGroup takes strings instead.",
          "core::Field<ui::Radio<Shape>> shape{{Shape::Square}};", one(s.radio)},
        E{"Dropdown", "Controls", "Any enum field: one choice, shown when opened.",
          "core::Field<Shape> shape{Shape::Triangle};", one(s.dropdown)},
        E{"Choice", "Controls", "One of a list known only at run time (ports, recent files); nothing else, unlike a ComboBox.",
          "core::Field<ui::Choice> port{{.options = ports(), .placeholder = \"Pick a port\"}};", one(s.port)},
        E{"Color", "Controls", "A swatch and its hex code. A click opens a saturation/brightness square and a hue bar; the arrows nudge it.",
          "core::Field<core::Color> ink{core::Color::rgba(0x33, 0x66, 0xCC)};", one(s.ink)},
        E{"Date", "Controls", "A date. A click opens a month calendar; the arrows move by day and week, Page Up/Down by month.",
          "core::Field<std::chrono::year_month_day> day{2026y / November / 14};", one(s.day)},
        E{"Time", "Controls", "A time of day. Click the hour or the minutes, then Up/Down, the wheel or digits; Left/Right switch.",
          "core::Field<ui::TimeOfDay> alarm{{7, 30}};", one(s.alarm)},
        E{"Label", "Controls", "Read-only text. .heading makes a title; .wrap breaks it into lines.",
          "core::Field<ui::Label<>> status{{\"Ready\"}};", [&s](Vb& vb) { vb.vstack(s.heading, s.label, s.wrapped); }},
        E{"Link", "Controls", "Text that opens its URL in the browser; .value counts the clicks either way.",
          "core::Field<ui::Link> docs{{.text = \"Docs\", .url = \"https://...\"}};", one(s.link)},
        E{"Chip", "Controls", "A small rounded label with a close button: an attachment. .thumbnail goes before the text; its x counts in .close_count.",
          "core::Field<ui::Chip> report{{.text = \"report.pdf\"}};",
          [&s](Vb& vb) { vb.hstack(s.chip_file, s.chip_picture, s.chip_pinned); }},
        E{"CommandLink", "Controls", "A line to click, for a page of things to do: what it does, a note, its key. .icon draws an image.",
          "core::Field<ui::CommandLink> open{{.text = \"Open a File\", .note = \"text, pictures\", .keys = \"Ctrl+O\"}};",
          [&s](Vb& vb) { vb.vstack(s.open_file, s.find_in_files); }},
        E{"Picture", "Controls", "An image on its own, at its size or fitted into .size with its proportions kept.",
          "core::Field<ui::Picture> logo{{.image = *render::load_image(\"logo.png\")}};", one(s.picture)},
        E{"Icons", "Controls", "The icons of PRISM's own font are text, each with a name: in a button, a label, a tab, a tree. icons::for_file gives a file's.",
          "#include <prism/ui/icons.hpp>\ncore::Field<ui::Button> run{{.text = std::string{ui::icons::play} + \" Run\"}};",
          [&s](Vb& vb) { vb.list(s.icon_names); }},
        E{"ProgressBar", "Controls", "How far along work is; .busy for work of unknown length.",
          "core::Field<ui::ProgressBar> done{{.value = 0.7}};", [&s](Vb& vb) { vb.vstack(s.progress, s.busy); }},
        E{"Button", "Controls", "An action: .value counts clicks, on_change() runs on each. .icon draws an image, .primary = false is quieter, .shortcut presses it from anywhere, and .checked makes a toggle.",
          "core::Field<ui::Button> save{{.text = \"Save\", .icon = icon}};",
          [&s](Vb& vb) { vb.hstack([&] { vb.widget(s.button); vb.gap(8.f); vb.widget(s.quiet); vb.gap(8.f); vb.widget(s.toggle); vb.spacer(); }); }},
        E{"Layout", "", "Containers with a look of their own.", "", nullptr},
        E{"Rows and columns", "Layout", "vb.hstack places side by side, vb.vstack one under the other. A spacer takes the room left, a gap is fixed, a handle between two lets the user share the room.",
          "vb.hstack([&] { vb.widget(yes); vb.gap(8.f); vb.widget(no); vb.spacer(); });",
          [&s](Vb& vb) { vb.hstack([&] { vb.widget(s.row_yes); vb.gap(8.f); vb.widget(s.row_no); vb.spacer(); }); }},
        E{"Form", "Layout", "A column of rows, each a name and a field: the names take the widest one's width.",
          "vb.form([&] { vb.form_row(\"Name\", name); vb.form_row(\"Copies\", copies); });",
          [&s](Vb& vb) { vb.form([&] { vb.form_row("Name", s.form_name); vb.form_row("Copies", s.form_copies); }); }},
        E{"Flow", "Layout", "Side by side, onto a new line when the next does not fit, as tall as its lines; with a height, up to it, then it scrolls.",
          "vb.flow(core::Height{80}, [&] { for (auto& t : tags) vb.widget(t); });",
          [&s](Vb& vb) { vb.flow(prism::core::Height{80}, [&] { for (auto& t : s.tags) vb.widget(t); }); }},
        E{"Scroll area", "Layout", "What it holds is as tall as it needs to be. ScrollBarPolicy::Always keeps a strip free for the bar.",
          "vb.scroll([&] { vb.widget(long_text); });",
          [&s](Vb& vb) { vb.scroll([&] { vb.widget(s.long_text); }); }},
        E{"Toolbar", "Layout", "A row of tools across the window, on its chrome colour; toggles stay pressed.",
          "vb.toolbar([&] { vb.widget(open); vb.widget(bold); });",
          [&s](Vb& vb) { vb.toolbar([&] { vb.widget(s.tool_open); vb.widget(s.tool_bold); vb.spacer(); }); }},
        E{"StatusBar", "Layout", "A row of short status texts, usually last in the window.",
          "vb.status_bar([&] { vb.widget(status); });",
          [&s](Vb& vb) { vb.status_bar([&] { vb.widget(s.status); vb.spacer(); }); }},
        E{"Card", "Layout", "A raised surface, for what lies over other widgets.",
          "vb.card([&] { vb.widget(note); });",
          [&s](Vb& vb) { vb.card([&] { vb.widget(s.on_card); }); }},
        E{"Group", "Layout", "Widgets that belong together, outlined under a title.",
          "vb.group(\"Options\", [&] { vb.widget(wrap); });",
          [&s](Vb& vb) { vb.group("Options", [&] { vb.widget(s.grouped); }); }},
        E{"Section", "Layout", "A titled part the user folds and unfolds; its content exists only while open.",
          "vb.section(advanced, [&](auto& inner) { inner.widget(verbose); });",
          [&s](Vb& vb) { vb.section(s.advanced, [&s](Vb& inner) { inner.widget(s.verbose); }); }},
        E{"Floating bar", "Layout", "Tools over what they act on, which the user drags out of the way.",
          "vb.with_bar(bar, [&] { vb.widget(script); }, [&] { vb.widget(play); vb.widget(stop); });",
          [&s](Vb& vb) {
              vb.with_bar(s.floating_bar, [&] { vb.gap(60.f); vb.widget(s.under_bar); vb.gap(60.f); }, [&] { vb.widget(s.bar_play); vb.widget(s.bar_stop); });
          }},
        E{"Part", "Layout", "One of the parts of a page among which the user chooses: .chosen() marks it, .note() writes in its margin, .on_press() hears of each press in it. vb.with_corner puts small tools over its corner.",
          "vb.with_corner(\n    [&] { vb.part([&] { vb.widget(step); }).chosen(chosen).note(number); },\n    [&] { vb.card([&] { vb.hstack(up, down); }); });",
          [&s](Vb& vb) {
              vb.with_corner(
                  [&] {
                      vb.part([&] { vb.widget(s.part_step); vb.gap(30.f); })
                          .chosen(s.part_chosen)
                          .note(s.part_note)
                          .on_press([&s](int) { s.part_chosen.set(!s.part_chosen.get()); });
                  },
                  [&] { vb.card([&] { vb.hstack(s.part_up, s.part_down); }); });
          }},
        E{"Tabs", "Layout", "One page shown at a time. Over a core::List<T>, one tab per item: .closable() puts a close button on them (a middle click works too), .reorderable() lets them be dragged along the bar; both change the list.",
          "vb.tabs(shown, files, title, page).closable().reorderable();",
          [&s](Vb& vb) {
              vb.tabs(s.shown_file, s.files, [](const std::string& f) { return f; },
                      [&s](Vb& p, const std::string& f) { p.widget(s.file_pages.at(f)); })
                  .closable()
                  .reorderable();
          }},
        E{"Popups", "", "Things drawn above the window: menus, dialogs, popovers, tooltips.", "", nullptr},
        E{"Menu", "Popups", "A menu title; several side by side are a menu bar. \"&File\" makes Alt+F open it. An item can have an icon, a shortcut (Ctrl+S works from anywhere), a check mark, or be greyed out; {.separator = true} draws a line, and .items opens a submenu.",
          "core::Field<ui::Menu> file{{.title = \"&File\", .items = {\n    {.text = \"&Save\", .shortcut = {keys::s, mods::ctrl}},\n    {.separator = true},\n    {.text = \"&Word wrap\", .checked = true}}}};",
          [&s](Vb& vb) { vb.hstack([&] { vb.widget(s.menu); vb.spacer(); }); }},
        E{"Dialog", "Popups", "A modal question with buttons; it can hold a form too (vb.dialog(d, content)).",
          "core::Field<ui::Dialog> ask{{.title = \"Keep?\", .buttons = {\"Keep\", \"Discard\"}}};",
          [&s](Vb& vb) { vb.hstack([&] { vb.widget(s.open_dialog); vb.spacer(); }); vb.dialog(s.dialog); }},
        E{"Popup", "Popups", "Widgets in a popover, opened by the app; a click outside closes it.",
          "core::Field<ui::Popup> options{{.modal = false}};",
          [&s](Vb& vb) {
              vb.hstack([&] {
                  vb.widget(s.open_popup);
                  vb.popup(s.popup, [&](Vb& p) { p.widget(s.in_popup); });
                  vb.spacer();
              });
          }},
        E{"Chooser", "Popups", "One thing among many, found by typing: a file to open, a command to run. The arrows and Enter take one.",
          "widgets::Chooser chooser;   // vb.block(chooser)\nchooser.open({{\"Build\", [&] { build(); }},\n              {\"Run tests\", [&] { test(); }}}, \"What to do\");",
          [&s](Vb& vb) { vb.hstack([&] { vb.widget(s.open_chooser); vb.spacer(); }); vb.widget(s.chosen); vb.block(s.chooser); }},
        E{"ContextMenu", "Popups", "A menu on right-click anywhere in the container it is declared in.",
          "core::Field<ui::ContextMenu> actions{{.items = {{\"Copy\"}}}};",
          [&s](Vb& vb) { vb.vstack([&] { vb.widget(s.right_click); vb.context_menu(s.context); }); }},
        E{"Tooltip", "Popups", "A hint shown when the pointer rests on a widget.",
          "vb.widget(save).tooltip(\"Write the file to disk\");",
          [&s](Vb& vb) { vb.hstack([&] { vb.widget(s.hover_me).tooltip("This is a tooltip"); vb.spacer(); }); }},
        E{"Data", "", "Views over collections. Only the visible rows cost anything.", "", nullptr},
        E{"List", "Data", "One row per item of a core::List<T>; it follows push_back and erase. .selection(field) keeps the selected row; a click or the arrow keys move it.",
          "core::List<std::string> items; ... vb.list(items).selection(selected);",
          [&s](Vb& vb) { vb.list(s.list).selection(s.list_selected); }},
        E{"Tree", "Data", "Nodes from your source. Ctrl/Shift-click select several; checked() adds boxes, rename() lets F2 rename, actions() adds buttons on the hovered row.",
          "ui::TreeController tree{ui::wrap_tree_storage(chores)}; ... vb.tree(tree, false);",
          [&s](Vb& vb) { vb.tree(s.chore_tree, /*detail=*/false); }},
        E{"Table", "Data", "Rows and columns from your own storage, or a List of structs. Sorting, filters and cells to edit are in the Data tab.",
          "Readings readings; ... vb.table(readings);",
          [&s](Vb& vb) { vb.table(s.readings); }},
        E{"Diagram", "Data", "Cards and the links between them, placed by themselves: a call graph, a map of files. Nothing is edited in it.",
          "nodes::Diagram calls; ... calls.link(main, parse); vb.diagram(calls);",
          [&s](Vb& vb) { vb.diagram(s.calls); }},
        E{"Text", "", "Documents of any length: only the lines in sight cost anything. The Code and Document tabs show more.", "", nullptr},
        E{"Text view", "Text", "A document to read: select, copy, find (Ctrl+F), follow its links. The prism-markdown library makes one from Markdown.",
          "text::Document page; ... vb.text_view(page);",
          [&s](Vb& vb) { vb.text_view(s.page); }},
        E{"Code editor", "Text", "Line numbers, colours, folding, several carets, completion.",
          "text::Document code; ... vb.code_editor(code, \"cpp\");",
          [&s](Vb& vb) { vb.code_editor(s.source, "cpp"); }},
        E{"Log view", "Text", "What a program prints, with its colours; it follows the end while the end is in sight.",
          "text::Document log; ... vb.log_view(log);",
          [&s](Vb& vb) { vb.log_view(s.log); }},
        E{"Graphics", "", "Plots, pictures to look at closely, and what you draw yourself.", "", nullptr},
        E{"Plot", "Graphics", "A chart: drag to pan, the wheel to zoom, right-click to fit.",
          "plot::PlotModel plot; ... vb.canvas(plot);",
          [&s](Vb& vb) { vb.canvas(s.plot); }},
        E{"Image view", "Graphics", "A picture to look at closely: the wheel zooms, a drag moves it, a double click shows its real size.",
          "widgets::ImageView picture; ... vb.canvas(picture);",
          [&s](Vb& vb) { vb.canvas(s.looked_at); }},
        E{"Page view", "Graphics", "The pages of a document: it asks for those in sight, so a long one costs no more. Ctrl+wheel zooms.",
          "widgets::PageView book; ... book.show(sizes); ... vb.canvas(book);",
          [&s](Vb& vb) { vb.canvas(s.book); }},
        E{"Canvas", "Graphics", "A struct that draws itself: a canvas() method, placed with vb.canvas.",
          "void canvas(render::DrawList& dl, core::Rect bounds, const ui::WidgetNode&) { ... }",
          [&s](Vb& vb) { vb.canvas(s.waves); }},
        E{"Interaction", "", "What the user does to widgets beyond clicking them.", "", nullptr},
        E{"Drag and drop", "Interaction",
          "Drag a chip onto the zone below. A drag carries a value of any type; a target takes one type.",
          "vb.widget(chip).drag_source(value); vb.widget(zone).drop_target(on_drop);",
          [&s](Vb& vb) {
              vb.vstack([&] {
                  vb.hstack([&] {
                      vb.widget(s.chip_a).drag_source([] { return std::string("Alpha"); });
                      vb.widget(s.chip_b).drag_source([] { return std::string("Beta"); });
                      vb.widget(s.chip_c).drag_source([] { return std::string("Gamma"); });
                      vb.spacer();
                  });
                  vb.widget(s.drop_zone).drop_target([&s](const std::string& v, prism::ui::DropPlace) {
                      s.drop_zone.set({v});
                  });
              });
          }},
    };
}

CatalogTab::CatalogTab() : tree{prism::ui::wrap_tree_storage(storage)} {
    for (std::size_t i = 0; i < tree.rows.size(); ++i)   // open every category
        if (tree.rows[i].has_children) tree.expand(tree.rows[i].id);
    tree.on_row_clicked(1, tree.rows[1]);   // and show the first widget
    wire.on(tree.selected, [this](const auto& id) {
        if (id) page.set({.selected = static_cast<std::size_t>(*id)});
    });
    page.set({.selected = static_cast<std::size_t>(tree.selected.get().value_or(0))});
}

void CatalogTab::show(std::string_view name) {
    const auto found = std::ranges::find(entries, name, &Entry::name);
    if (found != entries.end()) tree.reveal(static_cast<prism::ui::TreeNodeId>(found - entries.begin()));
}

void CatalogTab::view(Vb& vb) {
    vb.hstack([&] {
        vb.remember_split(split);
        vb.tree(tree, /*detail=*/false, /*filter=*/true);
        vb.handle();
        vb.pages(page, [&] {
            for (std::size_t i = 0; i < entries.size(); ++i)
                vb.tab(entries[i].name, [this, i](Vb& p) { page_view(p, i); });
        });
    });
}

void CatalogTab::page_view(Vb& vb, std::size_t i) {
    vb.widget(text[i].name);
    vb.text_view(text[i].doc).grows();
    if (!entries[i].code.empty())   // as tall as the snippet, up to a few lines
        vb.code_view(text[i].code, "cpp").rows(static_cast<int>(std::min<std::size_t>(text[i].code.size(), 6)));
    if (!entries[i].sample) return;
    vb.gap(12.f);
    vb.widget(text[i].try_it);
    vb.gap(4.f);
    entries[i].sample(vb);
}

} // namespace gallery
