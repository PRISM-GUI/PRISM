# simplify: doctest 2.4.12 (latest on wrapdb) trips two clang-only warnings in every test TU:
# TEST_CASE expands __COUNTER__ (-Wc2y-extensions, renamed -Wcounter-extension in newer clang)
# and it always includes the removed <ciso646> header (-W#warnings). Upstream 2.5.x fixes the
# header; drop the -W#warnings silencing once wrapdb ships it. get_supported_arguments drops
# whichever flags the compiler doesn't know (all of them on GCC).
doctest_clang_args = ['-Wno-c2y-extensions', '-Wno-counter-extension', '-Wno-#warnings']
# Under emscripten the tests run in node: main() on a worker so it may block (join, wait),
# direct host filesystem for tests that touch files, and the process exits with main's code.
test_node_link_args = host_machine.system() == 'emscripten' ? ['-sPROXY_TO_PTHREAD', '-sEXIT_RUNTIME', '-sNODERAWFS'] : []
# Tests that open a real SDL window: node has no DOM/canvas, so under emscripten they are
# built (compile/link coverage) but not run.
can_open_window = host_machine.system() != 'emscripten'

# Real SDL rendering with no display: the offscreen video driver (enabled in the SDL wrap by
# subprojects/packagefiles/sdl3-headless-drivers.patch).
offscreen_env = environment({'SDL_VIDEODRIVER' : 'offscreen'})

# On a Mac, SDL's file dialog must be its own Cocoa one, not the unix one (portal or zenity),
# which can only fail there ("File dialog driver unsupported"). The wrapdb port built the unix
# one: subprojects/packagefiles/sdl3-cocoa-dialog.patch. A real dialog would wait for a click,
# so this checks which one went into the library.
if host_machine.system() == 'darwin' and sdl3_dep.type_name() == 'internal'
  test('sdl_mac_file_dialog', find_program('sh'),
    args : ['-c', 'nm "$1" > /dev/null && ! nm "$1" | grep -q SDL_Zenity_detect', 'sh',
            subproject('sdl3').get_variable('sdl_lib')])
endif

if host_machine.system() == 'darwin' and sdl_enabled
  test('mac_menu', executable('test_mac_menu', 'test_mac_menu.m', objc_args : ['-fobjc-arc'],
                              link_with : sdl_menu_bar_parts, dependencies : appkit))
  test('mac_clipboard', executable('test_mac_clipboard', 'test_mac_clipboard.m', objc_args : ['-fobjc-arc'],
                                   link_with : sdl_menu_bar_parts, dependencies : appkit))
endif

# Without <ostream>, the standard library of Visual Studio does not compile a check that prints a pointer.
doctest_std_args = cpp.get_id() == 'msvc' ? ['-DDOCTEST_CONFIG_USE_STD_HEADERS'] : []
doctest_headers_dep = declare_dependency(
  dependencies : dependency('doctest', fallback : ['doctest', 'doctest_dep']),
  compile_args : cpp.get_supported_arguments(doctest_clang_args) + doctest_std_args,
  link_args : test_node_link_args,
)
# A test is a .cpp of TEST_CASEs: its main() comes from here.
doctest_dep = declare_dependency(
  link_with : static_library('doctest_main', 'doctest_main.cpp', dependencies : doctest_headers_dep),
  dependencies : doctest_headers_dep,
)

# Headless tests — no SDL, no backend
headless_tests = {
  'mpsc_queue' : files('test_mpsc_queue.cpp'),
  'atomic_cell' : files('test_atomic_cell.cpp'),
  'draw_list' : files('test_draw_list.cpp'),
  'input_event' : files('test_input_event.cpp'),
  'pixel_buffer' : files('test_pixel_buffer.cpp'),
  'software_renderer' : files('test_software_renderer.cpp'),
  'layout' : files('test_layout.cpp'),
  'layout_spacing' : files('test_layout_spacing.cpp'),
  'form_layout' : files('test_form_layout.cpp'),
  'board_layout' : files('test_board_layout.cpp'),
  'hit_test' : files('test_hit_test.cpp'),
  'connection' : files('test_connection.cpp'),
  'wiring' : files('test_wiring.cpp'),
  'connection_thread_safety' : files('test_connection_thread_safety.cpp'),
  'field' : files('test_field.cpp'),
  'state' : files('test_state.cpp'),
  'list' : files('test_list.cpp'),
  'reflect' : files('test_reflect.cpp'),
  'umbrella' : files('test_umbrella.cpp'),
  'widget_tree' : files('test_widget_tree.cpp'),
  'widget' : files('test_widget.cpp'),
  'exec' : files('test_exec.cpp'),
  'text_field' : files('test_text_field.cpp'),
  'text_history' : files('test_text_history.cpp'),
  'dropdown' : files('test_dropdown.cpp'),
  'password' : files('test_password.cpp'),
  'text_area' : files('test_text_area.cpp'),
  'types' : files('test_types.cpp'),
  'view' : files('test_view.cpp'),
  'node' : files('test_node.cpp'),
  'scroll' : files('test_scroll.cpp'),
  'split' : files('test_split.cpp'),
  'second_button' : files('test_second_button.cpp'),
  'virtual_list' : files('test_virtual_list.cpp'),
  'animation' : files('test_animation.cpp'),
  'table' : files('test_table.cpp'),
  'tabs' : files('test_tabs.cpp'),
  'window' : files('test_window.cpp'),
  'window_registry' : files('test_window_registry.cpp'),
  'window_chrome' : files('test_window_chrome.cpp'),
  'theme' : files('test_theme.cpp'),
  'svg_export' : files('test_svg_export.cpp'),
  'plot' : files('test_plot.cpp'),
  'plot_spans' : files('test_plot_spans.cpp'),
  'plot_grid' : files('test_plot_grid.cpp'),
  'plot_grid_kind' : files('test_plot_grid_kind.cpp'),
  'plot_timeline' : files('test_plot_timeline.cpp'),
  'plot_flame' : files('test_plot_flame.cpp'),
  'plot_bars' : files('test_plot_bars.cpp'),
  'image_view' : files('test_image_view.cpp'),
  'page_view' : files('test_page_view.cpp'),
  'plot_dates' : files('test_plot_dates.cpp'),
  'plot_powers' : files('test_plot_powers.cpp'),
  'plot_waves' : files('test_plot_waves.cpp'),
  'transaction' : files('test_transaction.cpp'),
  'transaction_cycle_guard' : files('test_transaction_cycle_guard.cpp'),
  'nested_scroll_bubble' : files('test_nested_scroll_bubble.cpp'),
  'table_hover_alias' : files('test_table_hover_alias.cpp'),
  'table_ops' : files('test_table_ops.cpp'),
  'node_ports' : files('test_node_ports.cpp'),
  'node_graph' : files('test_node_graph.cpp'),
  'node_board' : files('test_node_board.cpp'),
  'node_snap' : files('test_node_snap.cpp'),
  'node_tidy' : files('test_node_tidy.cpp'),
  'dependency_order' : files('test_dependency_order.cpp'),
  'diagram' : files('test_diagram.cpp'),
  'sequence' : files('test_sequence.cpp'),
  'wire_geometry' : files('test_wire_geometry.cpp'),
  'wire_route' : files('test_wire_route.cpp'),
  'back_route' : files('test_back_route.cpp'),
  'derived' : files('test_derived.cpp'),
  'derived_sources' : files('test_derived_sources.cpp'),
  'derived_tracking' : files('test_derived_tracking.cpp'),
  'value' : files('test_value.cpp'),
  'sum_tree' : files('test_sum_tree.cpp'),
  'text_document' : files('test_text_document.cpp'),
  'text_ansi' : files('test_text_ansi.cpp'),
  'text_layout' : files('test_text_layout.cpp'),
  'text_line_edits' : files('test_text_line_edits.cpp'),
  'text_view' : files('test_text_view.cpp'),
  'preview_editor' : files('test_preview_editor.cpp'),
  'highlight' : files('test_highlight.cpp'),
  'code_editor' : files('test_code_editor.cpp'),
  'completion' : files('test_completion.cpp'),
  'inlay_hints' : files('test_inlay_hints.cpp'),
  'semantic_spans' : files('test_semantic_spans.cpp'),
  'snippet' : files('test_snippet.cpp'),
  'fuzzy' : files('test_fuzzy.cpp'),
  'list_tabs' : files('test_list_tabs.cpp'),
  'find' : files('test_find.cpp'),
  'find_bar' : files('test_find_bar.cpp'),
  'shared' : files('test_shared.cpp'),
  'utf8' : files('test_utf8.cpp'),
  'case_fold' : files('test_case_fold.cpp'),
  'text_metrics' : files('test_text_metrics.cpp'),
  'text_edit' : files('test_text_edit.cpp'),
  'queued_clipboard' : files('test_queued_clipboard.cpp'),
  'headless_clipboard' : files('test_headless_clipboard.cpp'),
  'frame_cache' : files('test_frame_cache.cpp'),
  'shape_mesh' : files('test_shape_mesh.cpp'),
  'access' : files('test_access.cpp'),
  'intrinsic_size' : files('test_intrinsic_size.cpp'),
  'image' : files('test_image.cpp'),
  'popup' : files('test_popup.cpp'),
  'enabled' : files('test_enabled.cpp'),
  'visible' : files('test_visible.cpp'),
  'drag' : files('test_drag.cpp'),
  'dock' : files('test_dock.cpp'),
  'outside_and_rest' : files('test_outside_and_rest.cpp'),
  'parts' : files('test_parts.cpp'),
  'floating_bar' : files('test_floating_bar.cpp'),
  'icons' : files('test_icons.cpp'),
  'when_empty' : files('test_when_empty.cpp'),
  'chooser' : files('test_chooser.cpp'),
  'file_watcher' : files('test_file_watcher.cpp')
                   + (host_machine.system() == 'linux' ? files('../src/io/file_watcher_tree.cpp') : []),
  'settings' : files('test_settings.cpp'),
  'picture_letters' : files('test_picture_letters.cpp'),
  'text_segmentation' : files('test_text_segmentation.cpp'),
  'text_bidi' : files('test_text_bidi.cpp'),
  'combo_box' : files('test_combo_box.cpp'),
  'menu' : files('test_menu.cpp'),
  'menu_items' : files('test_menu_items.cpp'),
  'buttons' : files('test_buttons.cpp'),
  'frames' : files('test_frames.cpp'),
  'choice' : files('test_choice.cpp'),
  'label_wrap' : files('test_label_wrap.cpp'),
  'picture' : files('test_picture.cpp'),
  'chip' : files('test_chip.cpp'),
  'command_link' : files('test_command_link.cpp'),
  'link' : files('test_link.cpp'),
  'section' : files('test_section.cpp'),
  'table_edit' : files('test_table_edit.cpp'),
  'list_selection' : files('test_list_selection.cpp'),
  'list_fit' : files('test_list_fit.cpp'),
  'flow' : files('test_flow.cpp'),
  'list_follow' : files('test_list_follow.cpp'),
  'knob' : files('test_knob.cpp'),
  'placed' : files('test_placed.cpp'),
  'latest' : files('test_latest.cpp'),
  'byte_stream' : files('test_byte_stream.cpp'),
  'windows_command' : files('test_windows_command.cpp', '../src/io/windows_command.cpp'),
  'block_outline' : files('test_block_outline.cpp'),
  'color_picker' : files('test_color_picker.cpp'),
  'date_picker' : files('test_date_picker.cpp'),
  'time_picker' : files('test_time_picker.cpp'),
  'layout_reuse' : files('test_layout_reuse.cpp'),
  'tree_selection' : files('test_tree_selection.cpp'),
  'tree_edit' : files('test_tree_edit.cpp'),
  'table_cells' : files('test_table_cells.cpp'),
  'table_fold' : files('test_table_fold.cpp'),
  'table_choices' : files('test_table_choices.cpp'),
  'table_columns' : files('test_table_columns.cpp'),
  'submenus' : files('test_submenus.cpp'),
  'context_menu' : files('test_context_menu.cpp'),
  'dialog' : files('test_dialog.cpp'),
  'deadline_timer' : files('test_deadline_timer.cpp'),
  'queued_platform_services' : files('test_queued_platform_services.cpp'),
  'menu_bar' : files('test_menu_bar.cpp'),
  'form_widgets' : files('test_form_widgets.cpp'),
  'modern_widgets' : files('test_modern_widgets.cpp'),
  'modern_containers' : files('test_modern_containers.cpp'),
  'modern_chrome' : files('test_modern_chrome.cpp'),
  'tessellate' : files('test_tessellate.cpp'),
  'channel' : files('test_channel.cpp'),
  'pending_flag' : files('test_pending_flag.cpp'),
  'field_mirror' : files('test_field_mirror.cpp'),
  'inspector' : files('test_inspector.cpp'),
  'fixed_string' : files('test_fixed_string.cpp'),
  'cursor' : files('test_cursor.cpp'),
  'debug_name' : files('test_debug_name.cpp'),
  'flatten_tree' : files('test_flatten_tree.cpp'),
  'tree' : files('test_tree.cpp'),
  'tree_inspector_model' : files('test_tree_inspector_model.cpp'),
  'tree_inspector_controller' : files('test_tree_inspector_controller.cpp'),
  'tree_widget' : files('test_tree_widget.cpp'),
  'tree_controller' : files('test_tree_controller.cpp'),
  'tree_view_builder' : files('test_tree_view_builder.cpp'),
  'tree_filter' : files('test_tree_filter.cpp'),
  'tree_reflect' : files('test_tree_reflect.cpp'),
  'file_tree_source' : files('test_file_tree_source.cpp'),
  'proc_metrics' : files('test_proc_metrics.cpp'),
  'orbit_camera' : files('test_orbit_camera.cpp'),
  'orbit_game' : files('test_orbit_game.cpp'),
  'view_transform' : files('test_view_transform.cpp'),
  'board_view' : files('test_board_view.cpp'),
  'patch' : files('test_patch.cpp'),
  'notes_logic' : files('test_notes_logic.cpp'),
  'lab_bench' : files('test_lab_bench.cpp'),
  'synth_rack' : files('test_synth_rack.cpp'),
  'task_runner' : files('test_task_runner.cpp'),
  'process_tree_source' : files('test_process_tree_source.cpp'),
  'snapshot_stats' : files('test_snapshot_stats.cpp'),
  'resolve_clips' : files('test_resolve_clips.cpp'),
  'record_reuse' : files('test_record_reuse.cpp'),
  'perf_lab' : files('test_perf_lab.cpp'),
  'frame_pacer' : files('test_frame_pacer.cpp'),
  'damage' : files('test_damage.cpp'),
  'raster_canvas' : files('test_raster_canvas.cpp'),
  'diagram_picture' : files('test_diagram_picture.cpp'),
  'raster_fonts' : files('test_raster_fonts.cpp'),
  'raster_pixel' : files('test_raster_pixel.cpp'),
  'gif_frames' : files('test_gif_frames.cpp'),
  'image_ops' : files('test_image_ops.cpp'),
  'paint_image' : files('test_paint_image.cpp'),
  'spsc_ring' : files('test_spsc_ring.cpp'),
  'audio_convert' : files('test_audio_convert.cpp'),
  'audio_render_gate' : files('test_audio_render_gate.cpp'),
}

foreach name, src : headless_tests
  exe = executable('test_' + name, src,
    dependencies : [prism_core_dep, prism_raster_dep, doctest_dep],
  )
  test(name, exe)
endforeach

# The editor's undo section runs against a bound crdt::Doc when that flavor is built, so this one is
# apart from the loop above: it links libprism-crdt and says so to the test.
text_editor_deps = [prism_core_dep, prism_raster_dep, doctest_dep]
text_editor_args = []
if prism_crdt_dep.found()
  text_editor_deps += [prism_crdt_dep]
  text_editor_args += ['-DPRISM_HAS_CRDT']
endif
test('text_editor', executable('test_text_editor', files('test_text_editor.cpp'),
  dependencies : text_editor_deps, cpp_args : text_editor_args,
))

# Input opens a device through its registry, which lives with SDL's backend on the desktop and in
# libprism without it (src/meson.build), so this test links whichever carries it. It is apart from
# the loop above for that reason.
audio_input_deps = [prism_core_dep, prism_raster_dep, doctest_dep]
if sdl_enabled
  audio_input_deps += prism_software_backend_dep
endif
test('audio_input', executable('test_audio_input', files('test_audio_input.cpp'),
  dependencies : audio_input_deps,
))

# The SDR demo's app constructs an audio input, so like the audio_input test above it links
# whichever library carries the device registry. Its sources are not a library yet, so they are
# compiled directly.
sdr_waterfall_deps = [prism_core_dep, prism_raster_dep, doctest_dep]
if sdl_enabled
  sdr_waterfall_deps += prism_software_backend_dep
endif
# It opens an audio input: SDL's dummy driver, not whatever the machine has (a CI runner's
# PipeWire fails to start, and SDL leaks the error message that leaves behind).
test('sdr_waterfall', executable('test_sdr_waterfall',
  files('test_sdr_waterfall.cpp', '../examples/sdr_waterfall/radio_source.cpp'),
  dependencies : sdr_waterfall_deps,
), env : {'SDL_AUDIO_DRIVER' : 'dummy'})

# The Orbit solver sweep flies thousands of probe paths: unoptimised it took 11 s natively and over
# the 30 s timeout in node on a loaded CI runner. Pure arithmetic, so -O2 loses nothing a debug
# build checks; asserts stay on unless the build sets NDEBUG.
# A plain program (no doctest, whose registration allocates): main reads how many allocations
# ran before it.
test('no_static_allocation', executable('test_no_static_allocation', files('test_no_static_allocation.cpp'),
  dependencies : [prism_core_dep]))

# The table-free segmentation: headers only, so the Unicode variant libprism holds stays out.
test('text_segmentation_simple', executable('test_text_segmentation_simple',
  files('test_text_segmentation_simple.cpp'),
  include_directories : prism_inc, dependencies : [doctest_dep]))

# The game's physics tests (body steps, the solver's launch sweeps): 8 s natively unoptimised and
# over the 30 s timeout in node on a loaded runner. The same arithmetic, so -O2 too.
test('orbit', executable('test_orbit', files('test_orbit.cpp'),
  dependencies : [prism_core_dep, prism_raster_dep, doctest_dep],
  override_options : ['optimization=2'],
))

test('orbit_scene', executable('test_orbit_scene', files('test_orbit_scene.cpp'),
  dependencies : [prism_core_dep, doctest_dep],
  override_options : ['optimization=2'],
))

# Counts libprism's heap allocations by replacing operator new in the test program, which a
# Windows DLL does not see: there the test would count nothing and pass without testing.
if host_machine.system() != 'windows'
  test('alloc_free', executable('test_alloc_free', files('test_alloc_free.cpp'),
    dependencies : [prism_core_dep, doctest_dep],
  ))
  test('raster_allocations', executable('test_raster_allocations', files('test_raster_allocations.cpp'),
    dependencies : [prism_raster_dep, doctest_dep],
  ))
endif

if platform_on
# The frame runtime (platform/frame_app.hpp) and its timing line. Each executable defines the
# platform hooks the runtime reads (allocation_count, system_counters).
test('frame_stats', executable('test_frame_stats', files('test_frame_stats.cpp'),
  dependencies : [prism_platform_dep, doctest_dep],
))
# Two threads and a quit: a hang must fail the test, not stall the suite.
test('frame_app', executable('test_frame_app', files('test_frame_app.cpp'),
  dependencies : [prism_platform_dep, doctest_dep],
), timeout : 30)

# platform::run (include/prism/platform/run.hpp + port.hpp): one entry point on a board, the frame
# runtime under a real app::AppContext. The test registers a Port whose run_frames drives a memory
# sink, and defines the platform hooks itself. A stats line comes once a second, so the run the
# timing-line case waits for is about that long; a hang must fail the test.
test('platform_run', executable('test_platform_run', files('test_platform_run.cpp'),
  dependencies : [prism_platform_dep, doctest_dep],
), timeout : 30)
endif

# The shared board apps (examples/embedded/), moved from prism-stm32: their doctest tests, on
# prism_embedded_apps_dep (which carries the examples/ include directory, PRISM's core and
# CMSIS-DSP, the scope's FFT).
foreach name, src : {
  'embedded_apps_spectrum' : files('test_embedded_apps_spectrum.cpp'),
  'embedded_apps_synthetic_source' : files('test_embedded_apps_synthetic_source.cpp'),
}
  test(name, executable('test_' + name, src,
    dependencies : [prism_embedded_apps_dep, doctest_dep]))
endforeach

# The ones that build a widget snapshot also need the rasterizer (a text measurer for the tree);
# raster_snapshot draws both apps whole and in bands.
foreach name, src : {
  'embedded_apps_audio_scope' : files('test_embedded_apps_audio_scope.cpp'),
  'embedded_apps_widgets_app' : files('test_embedded_apps_widgets_app.cpp'),
  'raster_snapshot' : files('test_raster_snapshot.cpp'),
  'raster_damage' : files('test_raster_damage.cpp'),
}
  test(name, executable('test_' + name, src,
    dependencies : [prism_embedded_apps_dep, prism_raster_dep, doctest_dep]))
endforeach

if platform_on
# The board apps as apps (app::run -> platform::run), not as FrameContext hooks: the scope's model
# through the frame runtime with a test port, and the two apps' freedom from hooks. The test
# defines the two hooks the runtime reads (allocation_count, system_counters) itself. A hang must
# fail the test, not stall the suite. The scope owns an audio::Input, whose registry
# prism_embedded_apps_dep already carries (examples/embedded/meson.build).
test('embedded_apps_frame_hooks', executable('test_embedded_apps_frame_hooks',
  files('test_embedded_apps_frame_hooks.cpp'),
  dependencies : [prism_embedded_apps_dep, prism_platform_dep, doctest_dep],
), timeout : 30)
endif

# The profile recorder (include/prism/profile/recorder.hpp) and its clock: libprism only, no SDL.
test('profile_recorder', executable('test_profile_recorder', files('test_profile_recorder.cpp'),
  dependencies : [prism_core_dep, doctest_dep],
))

# The marks with PRISM_PROFILING off, even in a -Dprofiling=enabled build: a target's own
# cpp_args are appended on the compile command after the compile_args its dependencies
# contribute, so this -UPRISM_PROFILING lands after prism_headers_dep's -DPRISM_PROFILING and
# wins -- the file always compiles the macros away.
test('profile_macros_off', executable('test_profile_macros_off', files('test_profile_macros_off.cpp'),
  dependencies : [prism_core_dep, doctest_dep],
  cpp_args : ['-UPRISM_PROFILING'],
))

# The binary dump over any io::ByteStream (include/prism/profile/dump.hpp + trace_format.hpp,
# io/memory_stream.hpp, io/file_stream.hpp): libprism only, no SDL. The FileStream and
# dump_to_file cases compile out under emscripten (the node test runner has no host file
# system to write to).
test('profile_dump', executable('test_profile_dump', files('test_profile_dump.cpp'),
  dependencies : [prism_core_dep, doctest_dep],
))

# prism-trace's dump reader and Chrome trace-event JSON writer (tools/prism-trace, linked as the
# prism_trace_dep static library): the round trip through Recorder + dump, a damaged events
# chunk, garbage around the dump, a missing end chunk, a wrapped ring, a hand-built
# pointer-size-4 dump.
test('prism_trace', executable('test_prism_trace', files('test_prism_trace.cpp'),
  dependencies : [prism_trace_dep, prism_core_dep, doctest_dep, glaze_dep],
))

# PRISM's own marks (doc/design/profiling.md, "Marks PRISM places itself"): a frame_app run leaves
# a "logic" thread with "snapshot" blocks and a "render" thread with "draw"/"present" blocks on
# the global recorder (tests/test_profile_marks.cpp). Only with -Dprofiling=enabled --
# profiling_enabled is set in the top-level meson.build, and global() (src/profile/global.cpp)
# is compiled into libprism only then -- so the test is registered only there. It links the
# frame runtime, like test_frame_app, and defines the platform hooks itself.
if profiling_enabled and platform_on
  test('profile_marks', executable('test_profile_marks', files('test_profile_marks.cpp'),
    dependencies : [prism_platform_dep, doctest_dep],
  ), timeout : 30)
endif

test_data_studio = executable('test_data_studio', files('test_data_studio.cpp'),
  dependencies : [prism_core_dep, doctest_dep, dependency('sqlite3', fallback : ['sqlite3', 'sqlite3_dep'])],
)
test('data_studio', test_data_studio)

# Tests that need BackendBase vtable but not SDL
backend_base_tests = {
  'null_backend' : files('test_null_backend.cpp'),
  'menu_rows' : files('test_menu_rows.cpp'),
  'test_backend' : files('test_test_backend.cpp'),
  'ui' : files('test_ui.cpp'),
  'model_app' : files('test_model_app.cpp'),
  'golden_snapshot' : files('test_golden_snapshot.cpp'),
  'mutation_queue' : files('test_mutation_queue.cpp'),
  'tooltip' : files('test_tooltip.cpp'),
  'windows' : files('test_windows.cpp'),
  'image_decoder' : files('test_image_decoder.cpp'),
  'platform_services' : files('test_platform_services.cpp'),
  'publish_batching' : files('test_publish_batching.cpp'),
  'text_area_scroll' : files('test_text_area_scroll.cpp'),
  'input_skew' : files('test_input_skew.cpp'),
  'table_selection' : files('test_table_selection.cpp'),
  'table_filter' : files('test_table_filter.cpp'),
  'menu_mnemonics' : files('test_menu_mnemonics.cpp'),
  'part_shortcuts' : files('test_part_shortcuts.cpp'),
}

foreach name, src : backend_base_tests
  exe = executable('test_' + name, src,
    dependencies : [prism_software_backend_dep, doctest_dep],
  )
  test(name, exe)
endforeach

# SoftwareBackend::request_window includes <prism/backends/software_backend.hpp>
# directly, which pulls in SDL3/SDL3_ttf headers — prism_software_backend_dep only
# forwards prism_core_dep, so this one needs sdl3_dep/sdl3_ttf_dep explicitly too.
test_software_backend_request_window = executable('test_software_backend_request_window',
  files('test_software_backend_request_window.cpp'),
  dependencies : [prism_software_backend_dep, sdl3_dep, sdl3_ttf_dep, doctest_dep],
)
test('software_backend_request_window', test_software_backend_request_window)

# io::TcpStream / TcpListener on localhost, io::SerialPort on a pseudo-terminal (openpty: libutil
# before glibc 2.34).
if prism_io_dep.found()
  test_io_streams = executable('test_io_streams', files('test_io_streams.cpp'),
    dependencies : [prism_io_dep, doctest_dep, meson.get_compiler('cpp').find_library('util', required : false)],
  )
  test('io_streams', test_io_streams)
  # The lab bench's SCPI link over loopback TCP (examples/model_lab_bench/scpi_link.hpp).
  test_lab_bench_link = executable('test_lab_bench_link', files('test_lab_bench_link.cpp'),
    dependencies : [prism_io_dep, doctest_dep],
  )
  test('lab_bench_link', test_lab_bench_link)
endif

# Rich text editing and text::to_markdown; read back through text::markdown when it is built.
rich_text_deps = [prism_core_dep, doctest_dep]
rich_text_args = []
if prism_markdown_dep.found()
  rich_text_deps += [prism_markdown_dep]
  rich_text_args += ['-DPRISM_HAS_MARKDOWN']
endif
test('rich_text', executable('test_rich_text', files('test_rich_text.cpp'),
  dependencies : rich_text_deps, cpp_args : rich_text_args))

# text::markdown: GitHub-flavoured Markdown into a document.
if prism_markdown_dep.found()
  test('markdown', executable('test_markdown', files('test_markdown.cpp'),
    dependencies : [prism_markdown_dep, doctest_dep]))
endif

# io::Pty: a real program in a pseudo terminal.
pty_tests = {'linux' : 'test_pty.cpp', 'darwin' : 'test_pty.cpp', 'windows' : 'test_pty_windows.cpp'}
if host_machine.system() in pty_tests and not meson.is_cross_build()
  pty_deps = [prism_core_dep, doctest_dep]
  if host_machine.system() == 'windows'
    pty_deps += meson.get_compiler('cpp').find_library('shell32')   # CommandLineToArgvW
  endif
  test('pty', executable('test_pty', files(pty_tests[host_machine.system()]), dependencies : pty_deps), timeout : 120)
endif

# terminal/emulator.hpp: what a program's bytes show, and what its keys send.
if prism_terminal_dep.found()
  test('terminal_emulator', executable('test_terminal_emulator', files('test_terminal_emulator.cpp'),
    dependencies : [prism_terminal_dep, doctest_dep]))
  test('terminal', executable('test_terminal', files('test_terminal.cpp'),
    dependencies : [prism_terminal_dep, doctest_dep]))
endif

# text::syntax: KDE syntax definitions read into the definition model.
if prism_syntax_dep.found()
  test('syntax_definition', executable('test_syntax_definition', files('test_syntax_definition.cpp'),
    dependencies : [prism_syntax_dep, doctest_dep]))
  test('syntax_match', executable('test_syntax_match', files('test_syntax_match.cpp'),
    dependencies : [prism_syntax_dep, doctest_dep]))
  test('syntax_highlighter', executable('test_syntax_highlighter', files('test_syntax_highlighter.cpp'),
    dependencies : [prism_syntax_dep, doctest_dep]))
  test('syntax_repository', executable('test_syntax_repository', files('test_syntax_repository.cpp'),
    dependencies : [prism_syntax_dep, doctest_dep]))
  # KDE's reference files are fetched on the first run into the build directory; offline, the test skips.
  kde_reference = executable('test_syntax_kde_reference', files('test_syntax_kde_reference.cpp'),
    dependencies : [prism_syntax_dep, doctest_dep])
  test('syntax_kde_reference', find_program('python3'),
    args : [meson.project_source_root() / 'scripts/fetch_kde_syntax_tests.py',
            meson.project_build_root() / 'kde-syntax-tests', kde_reference],
    timeout : 300)
endif

test('windows_names', find_program('python3'),
  args : [files('check_windows_names.py'), meson.current_source_dir()])

# crdt::Doc: model fields shared between replicas (doc/design/sync.md).
if prism_crdt_dep.found()
  test('crdt_doc', executable('test_crdt_doc', files('test_crdt_doc.cpp'),
    dependencies : [prism_crdt_dep, doctest_dep]))
endif

# crdt::Doc::bind_text: a text::Document following a shared Yjs text (doc/design/sync.md, step 5).
if prism_crdt_dep.found()
  test('crdt_text', executable('test_crdt_text', files('test_crdt_text.cpp'),
    dependencies : [prism_crdt_dep, ycpp_dep, doctest_dep]))
endif

# crdt::Doc::bind_rich_text: spans and block kinds through the same text, in y-quill's delta shape.
# ycpp is here to write that shape as another language does and to read it back.
if prism_crdt_dep.found()
  test('crdt_rich', executable('test_crdt_rich', files('test_crdt_rich.cpp'),
    dependencies : [prism_crdt_dep, ycpp_dep, doctest_dep]))
endif

# crdt::List: a core::List whose items travel between replicas (doc/design/sync.md, step 4). ycpp is
# here to read the wire shape back and to write hostile entries as another language would.
if prism_crdt_dep.found()
  # 20 s and more under node (wasm), where Meson's 30 s are too short on a busy runner.
  test('crdt_list', executable('test_crdt_list', files('test_crdt_list.cpp'),
    dependencies : [prism_crdt_dep, ycpp_dep, doctest_dep]),
    timeout : 120)
endif

# crdt::Presence: each peer's caret, name and selection through Yjs awareness (doc/design/sync.md,
# step 6). ycpp is here to read the wire shape back and to build the y-codemirror fixture.
if prism_crdt_dep.found()
  test('crdt_presence', executable('test_crdt_presence', files('test_crdt_presence.cpp'),
    dependencies : [prism_crdt_dep, ycpp_dep, doctest_dep]))
endif

# Undo per peer: a text's history in the shared text, a Doc's over its fields and lists
# (doc/design/sync.md, step 6).
if prism_crdt_dep.found()
  test('crdt_undo', executable('test_crdt_undo', files('test_crdt_undo.cpp'),
    dependencies : [prism_crdt_dep, doctest_dep]))
endif

# crdt::Review: what an agent changed in a fork of one shared text, and taking a change into the
# original (doc/design/sync.md, later steps, item 6).
if prism_crdt_dep.found()
  test('crdt_review', executable('test_crdt_review', files('test_crdt_review.cpp'),
    dependencies : [prism_crdt_dep, ycpp_dep, doctest_dep]))
endif

# crdt::SyncSession and the y-protocols sync codec (doc/design/sync.md, "Step 2").
if prism_crdt_dep.found()
  test('crdt_sync', executable('test_crdt_sync', files('test_crdt_sync.cpp'),
    dependencies : [prism_crdt_dep, doctest_dep]))
endif

# crdt::Room: the hub's relay without sockets (doc/design/sync.md, "Step 3"): peers are ids and
# send functions, so it needs neither prism-net nor a thread.
if prism_crdt_dep.found()
  test('crdt_room', executable('test_crdt_room', files('test_crdt_room.cpp'),
    dependencies : [prism_crdt_dep, doctest_dep]))
endif

# crdt::Hub and the native Client (doc/design/sync.md, "Step 2"): a WebSocket relay around a Doc,
# so only built where prism-net (cpp-httplib) is.
if prism_crdt_dep.found() and prism_net_dep.found()
  test('crdt_hub', executable('test_crdt_hub', files('test_crdt_hub.cpp'),
    dependencies : [prism_crdt_dep, prism_net_dep, httplib_dep, doctest_dep]))
endif

# The Python agent peer (examples/crdt_pair/agent.py) against a real hub: it needs an
# interpreter carrying pycrdt and its websocket adapter, which the bindings test does not.
if prism_crdt_dep.found() and prism_net_dep.found()
  crdt_python = find_program('python3', required : false)
  crdt_agent_ready = false
  if crdt_python.found()
    crdt_agent_ready = run_command(crdt_python, '-c', 'import pycrdt, pycrdt.websocket',
      check : false).returncode() == 0
  endif
  if crdt_agent_ready
    crdt_hub_fixture = executable('crdt_hub_fixture', files('crdt_hub_fixture.cpp'),
      dependencies : [prism_crdt_dep, prism_net_dep, httplib_dep])
    crdt_agent_script = meson.project_source_root() / 'examples/crdt_pair/agent.py'
    crdt_agent_test = files('test_crdt_agent.py')
    test('crdt_agent', crdt_python,
      args : ['-m', 'pytest', crdt_agent_test, '-q', '-ra'],
      env : [
        'PRISM_CRDT_HUB_FIXTURE=' + crdt_hub_fixture.full_path(),
        'PRISM_CRDT_AGENT=' + crdt_agent_script,
      ],
      depends : crdt_hub_fixture,
      timeout : 60)
  endif
endif

# The crdt flavor: one model body compiled against core, then against crdt.
if prism_crdt_dep.found()
  test('crdt_flavor', executable('test_crdt_flavor', files('test_crdt_flavor.cpp'),
    dependencies : [prism_crdt_dep, doctest_dep]))
endif

# net::send / net::Client against an in-process cpp-httplib server on localhost.
if prism_net_dep.found()
  # httplib's std::regex trips a false -Wmaybe-uninitialized inside libstdc++'s regex automaton
  # under ASan at -O2 (https://gcc.gnu.org/bugzilla/show_bug.cgi?id=105616).
  test_http_args = get_option('b_sanitize').contains('address') ? cpp.get_supported_arguments('-Wno-maybe-uninitialized') : []
  test_http = executable('test_http', files('test_http.cpp'),
    dependencies : [prism_net_dep, httplib_dep, doctest_dep],
    cpp_args : test_http_args,
  )
  test('http', test_http)
endif

# audio::Output on SDL's dummy audio driver, and on its timer when no driver opens.
test_audio_output = executable('test_audio_output', files('test_audio_output.cpp'),
  dependencies : [prism_software_backend_dep, doctest_dep],
)
test('audio_device', executable('test_audio_device', files('test_audio_device.cpp'),
  dependencies : [prism_software_backend_dep, doctest_dep]))
# The image decoder registry: its own fakes, and SDL's decoder as the platform's.
test('png_frames', executable('test_png_frames', files('test_png_frames.cpp'),
  dependencies : [prism_software_backend_dep, doctest_dep]))
test('image_decoder_registry', executable('test_image_decoder_registry', files('test_image_decoder_registry.cpp'),
  dependencies : [prism_software_backend_dep, doctest_dep]))
test('audio_output_device', test_audio_output, args : ['-tc=device:*'],
     env : {'SDL_AUDIO_DRIVER' : 'dummy'})
test('audio_output_timer', test_audio_output, args : ['-tc=timer:*'],
     env : {'SDL_AUDIO_DRIVER' : 'no-such-driver'})

test_sdl_window = executable('test_sdl_window',
  files('test_sdl_window.cpp'),
  dependencies : [prism_software_backend_dep, sdl3_dep, sdl3_ttf_dep, doctest_dep],
)
if can_open_window
  test('sdl_window', test_sdl_window)
endif

test_software_backend_chrome_cursor = executable('test_software_backend_chrome_cursor',
  files('test_software_backend_chrome_cursor.cpp'),
  dependencies : [prism_software_backend_dep, sdl3_dep, sdl3_ttf_dep, doctest_dep],
  cpp_args : ['-DPRISM_TEST_UI_FONT_PATH="' + ui_font_path + '"'],
)
if can_open_window
  test('software_backend_chrome_cursor', test_software_backend_chrome_cursor, env : offscreen_env)
endif

test_software_backend_concurrent = executable('test_software_backend_concurrent',
  files('test_software_backend_concurrent.cpp'),
  dependencies : [prism_software_backend_dep, sdl3_dep, sdl3_ttf_dep, doctest_dep],
)
test('software_backend_concurrent', test_software_backend_concurrent)

test_font_lookup = executable('test_font_lookup',
  files('test_font_lookup.cpp'),
  dependencies : [prism_software_backend_dep, sdl3_dep, sdl3_ttf_dep, doctest_dep],
)
test('font_lookup', test_font_lookup)

test_settings_dir = executable('test_settings_dir',
  files('test_settings_dir.cpp'),
  dependencies : [prism_software_backend_dep, sdl3_dep, doctest_dep],
)
test('settings_dir', test_settings_dir)

test_run = executable('test_run', files('test_run.cpp'),
  dependencies : [prism_software_backend_dep, doctest_dep],
)
# app::run opens a real SDL window for its quit_after test: the offscreen video driver, and
# SDL's software renderer, so no graphics driver is loaded (it leaks, and the CI ASan lane
# checks leaks) -- this test only needs the window to open and close.
# The window's own surface picks its renderer from SDL_FRAMEBUFFER_ACCELERATION, not
# SDL_RENDER_DRIVER: without it that path still loaded the GL driver, and its leak failed ASan.
run_env = environment({'SDL_VIDEODRIVER' : 'offscreen', 'SDL_RENDER_DRIVER' : 'software',
                       'SDL_FRAMEBUFFER_ACCELERATION' : '0'})
test('run', test_run, env : run_env)

test_sdl_font_set = executable('test_sdl_font_set',
  files('test_sdl_font_set.cpp'),
  dependencies : [prism_software_backend_dep, sdl3_dep, sdl3_ttf_dep, doctest_dep],
  cpp_args : ['-DPRISM_TEST_UI_FONT_PATH="' + ui_font_path + '"',
              '-DPRISM_TEST_MONO_FONT_PATH="' + mono_font_path + '"'],
)
test('sdl_font_set', test_sdl_font_set)

test_sdl_clipboard = executable('test_sdl_clipboard',
  files('test_sdl_clipboard.cpp'),
  dependencies : [prism_software_backend_dep, sdl3_dep, doctest_dep],
)
test('sdl_clipboard', test_sdl_clipboard, env : offscreen_env)

test_sdl_text_measurer = executable('test_sdl_text_measurer',
  files('test_sdl_text_measurer.cpp'),
  dependencies : [prism_software_backend_dep, sdl3_dep, sdl3_ttf_dep, doctest_dep],
  cpp_args : ['-DPRISM_TEST_UI_FONT_PATH="' + ui_font_path + '"',
              '-DPRISM_TEST_MONO_FONT_PATH="' + mono_font_path + '"'],
)
test('sdl_text_measurer', test_sdl_text_measurer)

if prism_webgpu_dep.found()
  test_wgpu_renderer = executable('test_wgpu_renderer',
    files('test_wgpu_renderer.cpp'),
    dependencies : [prism_webgpu_dep, doctest_dep],
  )
  test('wgpu_renderer', test_wgpu_renderer)

  test_wgpu_window = executable('test_wgpu_window',
    files('test_wgpu_window.cpp'),
    dependencies : [prism_software_backend_dep, prism_webgpu_dep, sdl3_dep, sdl3_ttf_dep, doctest_dep],
    cpp_args : ['-DPRISM_TEST_UI_FONT_PATH="' + ui_font_path + '"',
                '-DPRISM_TEST_MONO_FONT_PATH="' + mono_font_path + '"'],
  )
  if can_open_window
    test('wgpu_window', test_wgpu_window)
  endif
endif

test_pixels = executable('test_pixels',
  files('test_pixels.cpp'),
  dependencies : [prism_software_backend_dep, prism_webgpu_dep, sdl3_dep, sdl3_ttf_dep, doctest_dep],
  cpp_args : ['-DPRISM_TEST_UI_FONT_PATH="' + ui_font_path + '"',
              '-DPRISM_TEST_MONO_FONT_PATH="' + mono_font_path + '"']
           + (prism_webgpu_dep.found() ? ['-DPRISM_TEST_WEBGPU'] : []),
)
if can_open_window
  # No leak report here: the renderer loads the system's graphics driver at run time, which leaks
  # a little and is unloaded before LeakSanitizer reports, so its frames have no name a
  # suppression could match. The other suites run with leak detection (the CI ASan lane).
  pixels_env = environment({'SDL_VIDEODRIVER' : 'offscreen', 'ASAN_OPTIONS' : 'detect_leaks=0'})
  test('pixels', test_pixels, env : pixels_env)
endif

test_software_backend_present_stats = executable('test_software_backend_present_stats',
  files('test_software_backend_present_stats.cpp'),
  dependencies : [prism_software_backend_dep, sdl3_dep, sdl3_ttf_dep, doctest_dep],
)
if can_open_window
  test('software_backend_present_stats', test_software_backend_present_stats)
endif

test_model_app_chrome_cursor = executable('test_model_app_chrome_cursor',
  files('test_model_app_chrome_cursor.cpp'),
  dependencies : [prism_software_backend_dep, sdl3_dep, sdl3_ttf_dep, doctest_dep],
)
if can_open_window
  test('model_app_chrome_cursor', test_model_app_chrome_cursor, env : offscreen_env)
endif

# A client library built with hidden symbols, like the Python extension: the edit state libprism
# writes must be readable from it and the reverse, which is what breaks on libc++ (it compares
# type_info by address, so only one copy of a state type's type_info may exist). emscripten has no
# shared libraries to link an executable against, so the case is skipped there.
if host_machine.system() != 'emscripten'
  hidden_visibility = cpp.get_argument_syntax() == 'gcc' ? 'hidden' : 'default'
  cross_library_state = shared_library('cross_library_state_helper',
    files('cross_library_state_helper.cpp'),
    dependencies : [prism_core_dep],
    gnu_symbol_visibility : hidden_visibility,
    install : false,
  )
  test('cross_library_state', executable('test_cross_library_state',
    files('test_cross_library_state.cpp'),
    dependencies : [prism_core_dep, prism_raster_dep, doctest_dep],
    link_with : cross_library_state,
  ))
endif

# Tests that need a backend (SDL)
backend_tests = {
  'app' : files('test_app.cpp'),
}

foreach name, src : backend_tests
  exe = executable('test_' + name, src,
    dependencies : [prism_software_backend_dep, sdl3_dep, sdl3_ttf_dep, doctest_dep],
  )
  if can_open_window
    test(name, exe)
  endif
endforeach
