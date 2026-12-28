#pragma once
// What every file of the Python bindings shares. Each header uses what the ones above it define, so the
// include order matters. Their globals are `inline`: one of each for the whole extension.
#include "common.hpp"
#include "runtime.hpp"
#include "tree_table.hpp"
#include "bound_handles.hpp"
#include "image_view_bound.hpp"
#include "page_view_bound.hpp"
#include "text_bound.hpp"
#include "terminal_bound.hpp"
#include "fuzzy_bound.hpp"
#include "diagram_bound.hpp"
#include "chooser_bound.hpp"
#include "plot_handles.hpp"
#include "py_view.hpp"
#include "py_model.hpp"
#include "plot_bound.hpp"

#include <prism/app/event_routing.hpp>
#include <prism/app/headless_clipboard.hpp>
#include <prism/backends/system_fonts.hpp>
#include <prism/input/hit_test.hpp>
#include <prism/io/file_watcher.hpp>
#include <prism/text/syntax.hpp>
#include <prism/ui/text_input_hooks.hpp>

#include <optional>
#include <vector>

// Each adds its part of the module; prism_ext.cpp calls them.
void bind_handles(nb::module_& m);
void bind_plot(nb::module_& m);
void bind_tree_table(nb::module_& m);
void bind_diagram(nb::module_& m);
void bind_chooser(nb::module_& m);
void bind_family_color(nb::module_& m);
void bind_view(nb::module_& m);
void bind_model(nb::module_& m);
