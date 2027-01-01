# Core: headers for templates, libprism (below) for the rest; stdexec is header-only
stdexec_dep = dependency('stdexec', fallback : ['stdexec', 'stdexec_dep'])
if host_machine.system() == 'none'
  # Its os.cc needs POSIX file calls a bare-metal libc lacks.
  fmt_dep = dependency('fmt', fallback : ['fmt', 'fmt_header_only_dep'], default_options : ['header-only=true'])
else
  fmt_dep = dependency('fmt', fallback : ['fmt', 'fmt_dep'])
endif
# Header-only {fmt} instantiates its localized-formatting path (write_loc) in every translation
# unit that formats, and that path constructs a std::locale: libstdc++'s locale facets and
# wide-char streams follow it into the image (~184 KiB), which a 1 MiB Cortex-M part cannot pay.
# With fmt_locale=false {fmt} ignores the L flag instead; nothing in PRISM formats with it.
if not get_option('fmt_locale')
  fmt_dep = declare_dependency(dependencies : fmt_dep, compile_args : ['-DFMT_USE_LOCALE=0'])
endif

# Not used by a compiler with reflection, and there all the same: clangd has none, and reads these headers with the include
# directories of the build. test=false here, not only as -Dmagic_enum:test=false on the command line.
magic_enum_dep = dependency('magic_enum', fallback : ['magic_enum', 'magic_enum_dep'],
                            default_options : ['test=false'], required : not has_reflection)

# Unicode text boundaries (ui/text_segmentation.hpp): graphemes and line breaks.
# Static: it links into our libraries, so a wheel needs no extra shared library to bundle.
# With line_breaking=simple the header carries its own table-free rules instead, and libunibreak
# (its 64 KiB BMP line-break table and its grapheme tables, ~100 KiB on a Cortex-M) is not used.
if get_option('line_breaking') == 'unicode'
  unibreak_dep = dependency('libunibreak', fallback : ['libunibreak', 'unibreak_dep'],
                            default_options : ['tests=disabled', 'default_library=static'])
else
  unibreak_dep = declare_dependency(compile_args : ['-DPRISM_SIMPLE_SEGMENTATION'])
endif

# Bidirectional text (ui/text_bidi.hpp): visual runs of a line. Static, like libunibreak.
sheenbidi_dep = dependency('sheenbidi', fallback : ['sheenbidi', 'sheenbidi_dep'])

# Settings files (app/settings.hpp): a struct of fields to and from TOML. Header-only.
glaze_dep = dependency('glaze', fallback : ['glaze', 'glaze_dep'])

prism_headers_dep = declare_dependency(
  include_directories : prism_inc,
  compile_args : prism_header_args,
  dependencies : [stdexec_dep, magic_enum_dep, fmt_dep, unibreak_dep, sheenbidi_dep, glaze_dep],
)

# The non-template code of the headers, compiled once instead of in every file that includes
# them. simplify: built with this build's flags (reflection or not, NDEBUG or not); a header
# whose inline code differs on those must keep that code in the header. A project linking an
# installed libprism with other flags needs a library per flag set; add when one is packaged.
prism_lib_platform_deps = []   # system libraries a hosted backend needs (CoreServices on macOS)
prism_lib_parts = []           # C code built apart, without the C++ flags of prism_headers_dep
prism_lib_sources = [
  'app/backend.cpp',
  'app/dock_builder.cpp',
  'app/headless_clipboard.cpp',
  'app/model_app.cpp',
  'app/code_names.cpp',
  'app/picture_look.cpp',
  'app/node_board.cpp',
  'app/node_board_drag.cpp',
  'app/node_board_glide.cpp',
  'app/node_board_paint.cpp',
  'app/diagram_legend.cpp',
  'app/diagram_routes.cpp',
  'app/node_board_sequence.cpp',
  'app/node_board_snap.cpp',
  'app/node_palette.cpp',
  'app/table_paint.cpp',
  'app/view_builder.cpp',
  'app/widget_tree.cpp',
  'app/block_outline.cpp',
  'app/drag_draw.cpp',
  'app/event_routing.cpp',
  'app/handle_drag.cpp',
  'app/table_access.cpp',
  'app/table_input.cpp',
  'app/widget_tree_layout.cpp',
  'app/widget_tree_traversal.cpp',
  'app/window_registry.cpp',
  'audio/convert.cpp',
  'core/case_fold.cpp',
  'core/connection.cpp',
  'core/read_log.cpp',
  'core/shared_state.cpp',
  'input/input_event.cpp',
  'render/damage.cpp',
  'render/draw_list.cpp',
  'render/frame_canvas.cpp',
  'render/gif_frames.cpp',
  'render/moving_picture.cpp',
  'render/picture_letters.cpp',
  'render/png_frames.cpp',
  'render/image_ops.cpp',
  'render/png_encode.cpp',
  'render/scene_snapshot.cpp',
  'render/view_transform.cpp',
  'render/svg_export.cpp',
  'nodes/board_view.cpp',
  'nodes/graph.cpp',
  'nodes/port_type.cpp',
  'nodes/snap.cpp',
  'nodes/tidy.cpp',
  'nodes/wire_route.cpp',
  'nodes/back_route.cpp',
  'nodes/diagram.cpp',
  'nodes/dependency_order.cpp',
  'nodes/sequence.cpp',
  'delegates/color_delegates.cpp',
  'delegates/date_delegates.cpp',
  'delegates/dialog_delegates.cpp',
  'delegates/dropdown_delegates.cpp',
  'delegates/busy_ring.cpp',
  'delegates/form_delegates.cpp',
  'delegates/menu_delegates.cpp',
  'delegates/tabs_delegates.cpp',
  'delegates/text_delegates.cpp',
  'delegates/time_delegates.cpp',
  'text/document.cpp',
  'text/layout.cpp',
  'text/view.cpp',
  'text/web_address.cpp',
  'text/editor.cpp',
  'text/editor_find_bar.cpp',
  'text/editor_carets.cpp',
  'text/editor_snippets.cpp',
  'text/editor_suggestion.cpp',
  'text/snippet.cpp',
  'text/editor_brackets.cpp',
  'text/editor_pairs.cpp',
  'text/markdown_typing.cpp',
  'text/line_edits.cpp',
  'text/highlight.cpp',
  'text/to_markdown.cpp',
  'text/ansi.cpp',
  'text/find.cpp',
  'text/find_bar.cpp',
  'text/complete.cpp',
  'text/fuzzy.cpp',
  'text/sections.cpp',
  'ui/delegate.cpp',
  'ui/floating_bar.cpp',
  'ui/icon_names.cpp',
  'ui/icons.cpp',
  'ui/layout.cpp',
  'ui/node_family.cpp',
  'ui/nodes.cpp',
  'ui/when_empty.cpp',
  'ui/cell_graph.cpp',
  'ui/side_bar.cpp',
  'ui/shortcut.cpp',
  'ui/text_input_hooks.cpp',
  'ui/text_history.cpp',
  'ui/dock.cpp',
  'ui/table_ops.cpp',
  'ui/text_edit.cpp',
  'ui/tree.cpp',
  'ui/widget_node.cpp',
  'widgets/plot.cpp',
  'widgets/plot_render.cpp',
  'widgets/chooser.cpp',
  'widgets/image_view.cpp',
  'widgets/page_text.cpp',
  'widgets/page_view.cpp',
  'widgets/plot_dates.cpp',
  'widgets/plot_powers.cpp',
  'widgets/plot_spans.cpp',
  'widgets/plot_colormap.cpp',
  'widgets/plot_colormap_tables.cpp',
  'widgets/plot_grid.cpp',
  'widgets/plot_grid_kind.cpp',
  'widgets/plot_timeline.cpp',
  'widgets/plot_flame.cpp',
  'widgets/plot_bars.cpp',
  'widgets/plot_waves.cpp',
  'widgets/wave_values.cpp',
  'widgets/debug/tree_inspector.cpp',
  # The profile recorder (include/prism/profile/recorder.hpp): always in libprism -- tests and
  # ports drive a Recorder directly, with or without PRISM_PROFILING.
  'profile/recorder.cpp',
]

# Output, its device registry and ManualDevice live with the platform's audio backend: on the
# desktop in the SDL backend's library, so a program that makes an Output links SDL's devices too
# (a registration in a library nothing references would be dropped by --as-needed); without SDL
# (bare metal, ESP-IDF) in libprism, where the board registers its own devices.
prism_audio_sources = ['audio/input.cpp', 'audio/manual_device.cpp', 'audio/output.cpp', 'audio/registry.cpp']
if not sdl_enabled
  prism_lib_sources += prism_audio_sources
endif
# The image decoder registry and the two decode entry points follow the same rule: with SDL the
# platform's decoder sits beside them, without it libprism carries the registry and a board
# registers its own (a hardware JPEG engine, say).
prism_image_sources = ['render/image_decoders.cpp']
if not sdl_enabled
  prism_lib_sources += prism_image_sources
endif
# The global recorder behind the PRISM_PROFILE_* marks: only with -Dprofiling=enabled, which
# also puts -DPRISM_PROFILING/-DPRISM_PROFILING_EVENTS/-DPRISM_PROFILING_THREADS on
# prism_header_args (meson.build).
if profiling_enabled
  prism_lib_sources += 'profile/global.cpp'
endif
# The hosted profile clock (std::chrono::steady_clock): on bare metal the port defines
# prism::platform::profile_ticks itself (the DWT cycle counter extended to 64 bits).
if host_machine.system() != 'none'
  prism_lib_sources += 'profile/steady_clock.cpp'
endif
# The dump's hosted parts: io::FileStream (src/io/file_stream.cpp) and dump_to_file
# (src/profile/dump.cpp) -- no file system on bare metal, and dump_to_file also needs the
# global recorder (-Dprofiling=enabled).
if host_machine.system() != 'none'
  prism_lib_sources += 'io/file_stream.cpp'
endif
# io::FileWatcher (doc/design/file-watching.md): hosted only; polling everywhere, the system's
# own way where there is one.
if host_machine.system() != 'none'
  prism_lib_sources += ['io/file_watcher.cpp', 'io/file_watcher_poll.cpp']
  if host_machine.system() == 'linux'
    prism_lib_sources += 'io/file_watcher_inotify.cpp'
  elif host_machine.system() == 'darwin'
    # FSEvents through a C shim: Apple's headers want Apple clang, PRISM's C++ may be GCC there.
    add_languages('c', native : false, required : true)
    prism_lib_sources += ['io/file_watcher_fsevents.cpp', 'io/file_watcher_tree.cpp']
    core_services = dependency('appleframeworks', modules : ['CoreServices'])
    prism_lib_parts += static_library('prism_fsevents_shim', 'io/fsevents_shim.c',
      dependencies : core_services, pic : true)
    prism_lib_platform_deps += core_services
  elif host_machine.system() == 'windows'
    prism_lib_sources += ['io/file_watcher_windows.cpp', 'io/file_watcher_tree.cpp']
  else
    prism_lib_sources += 'io/file_watcher_none.cpp'
  endif
  # io::Pty: a program in a pseudo terminal.
  pty_sources = {
    'linux' : ['io/pty_posix.cpp'],
    'darwin' : ['io/pty_posix.cpp'],
    'windows' : ['io/pty_windows.cpp', 'io/windows_command.cpp'],
  }
  prism_lib_sources += pty_sources.get(host_machine.system(), ['io/pty_none.cpp'])
endif
if host_machine.system() != 'none'
  if profiling_enabled
    prism_lib_sources += 'profile/dump.cpp'
  endif
endif

# stb: header-only; libprism writes PNGs with stb_image_write, prism-raster draws text with
# stb_truetype.
stb_dep = dependency('stb', fallback : ['stb', 'stb_dep'])

# A bare-metal link has no shared libraries. MSVC exports nothing from a DLL whose symbols are not
# marked __declspec(dllexport) (MinGW exports them all), so there PRISM's libraries are static.
# simplify: static on MSVC; a PRISM_API export macro on the public classes would allow DLLs there.
prism_lib_type = host_machine.system() == 'none' or cpp.get_id() == 'msvc' ? 'static_library' : 'library'

# prism-net and prism-io: shared in PRISM's wheel; static in an app's project, where they are built only if linked and a
# shared one would have to be installed.
optional_lib_type = is_own_project ? prism_lib_type : 'static_library'

prism_lib = build_target('prism',
  prism_lib_sources,
  # Without it GCC may not inline an exported function into its callers in the same file: another library could replace it.
  # Clang inlines it anyway, and warns that the flag is unused.
  cpp_args : cpp.get_id() == 'gcc' ? ['-fno-semantic-interposition'] : [],
  dependencies : [prism_headers_dep, stb_dep] + prism_lib_platform_deps,
  link_whole : prism_lib_parts,
  target_type : prism_lib_type,
  install : true,
)

prism_core_dep = declare_dependency(
  link_with : prism_lib,
  dependencies : [prism_headers_dep],
)

# Software rasterizer (and the frame runtime below): a static library, not installed, as all those below: PRISM installs no
# headers, so an installed archive would be unusable.
# Software rasterizer: draws a SceneSnapshot into an ARGB framebuffer with stb_truetype and
# Latin Noto Sans faces compiled in (scripts/embed.py), so a target with no SDL can show a UI.
embedded_fonts_dir = meson.project_source_root() / 'assets' / 'fonts' / 'embedded'
embed_py = files(meson.project_source_root() / 'scripts' / 'embed.py')
embedded_font_sources = [
  custom_target('embedded_noto_sans_latin',
    input : files(embedded_fonts_dir / 'NotoSans-Latin.ttf'),
    output : 'embedded_noto_sans_latin.cpp',
    command : [find_program('python3'), embed_py, '@INPUT@', '@OUTPUT@', 'noto_sans_latin'],
  ),
]
# The bold face costs ~20 KiB of flash. With embedded_bold_face=off it is not compiled in: a small
# file stands in for the generated one and Fonts draws bold text with the regular face.
if get_option('embedded_bold_face')
  embedded_font_sources += custom_target('embedded_noto_sans_bold_latin',
    input : files(embedded_fonts_dir / 'NotoSans-Bold-Latin.ttf'),
    output : 'embedded_noto_sans_bold_latin.cpp',
    command : [find_program('python3'), embed_py, '@INPUT@', '@OUTPUT@', 'noto_sans_bold_latin'],
  )
else
  embedded_font_sources += files('raster/embedded_bold_none.cpp')
endif
prism_raster_lib = static_library('prism-raster',
  'raster/canvas.cpp',
  'raster/diagram_picture.cpp',
  'raster/draw_snapshot.cpp',
  'raster/fonts.cpp',
  'raster/paint_image.cpp',
  embedded_font_sources,
  dependencies : [prism_core_dep, stb_dep],
  install : false,
  build_by_default : is_own_project,
)
prism_raster_dep = declare_dependency(
  link_with : prism_raster_lib,
  dependencies : [prism_core_dep],
)

# The frame runtime (platform/frame_app.hpp): a model on a framebuffer target, drawn by the
# rasterizer. Static: it calls allocation_count() and system_counters(), which whoever links it
# defines (a port, a test program). port.cpp and run.cpp are the board-facing half: a port
# registers how the runtime runs on its display (platform/port.hpp), an app calls platform::run
# (platform/run.hpp) exactly as it calls app::run on the desktop.
# Its threads are pthreads (the stack size matters on an RTOS): no pthread.h (MSVC), no runtime.
platform_on = cpp.has_header('pthread.h')
if platform_on
prism_platform_lib = static_library('prism-platform',
  'platform/frame_backend.cpp',
  'platform/frame_runtime.cpp',
  'platform/frame_stats.cpp',
  'platform/port.cpp',
  'platform/run.cpp',
  dependencies : [prism_core_dep, prism_raster_dep],
  install : false,
  build_by_default : is_own_project,
)
prism_platform_dep = declare_dependency(
  link_with : prism_platform_lib,
  dependencies : [prism_core_dep, prism_raster_dep],
)
endif

if sdl_enabled
# Software backend: links SDL3 + SDL3_ttf
if host_machine.system() == 'emscripten'
  # The wrapdb SDL3 port has no emscripten support; emscripten ships its own ports.
  # Emscripten's SDL3 port, also as `sdl3` for the subprojects built on it (SDL3_image: there
  # is no sdl3_image port, so it is built from our wrap as on desktop).
  sdl3_dep = declare_dependency(compile_args : ['--use-port=sdl3'], link_args : ['--use-port=sdl3'],
                                version : '3.4.0')
  meson.override_dependency('sdl3', sdl3_dep)
  sdl3_ttf_dep = declare_dependency(compile_args : ['--use-port=sdl3_ttf'], link_args : ['--use-port=sdl3_ttf'])
  sdl_platform_src = 'backends/sdl_platform_web.cpp'
else
  sdl3_dep = dependency('sdl3', fallback : ['sdl3', 'sdl3_dep'])
  # Text shaping (right-to-left runs, ligatures, kerning) is HarfBuzz inside SDL_ttf, which only
  # uses it when it is found: an optional dependency never falls back to our wrap, so without a
  # system HarfBuzz (Windows) text was laid out unshaped. Required here, before SDL_ttf looks.
  harfbuzz_dep = dependency('harfbuzz',
                            default_options : ['freetype=enabled', 'tests=disabled', 'docs=disabled',
                                               'utilities=disabled', 'introspection=disabled',
                                               'glib=disabled', 'gobject=disabled', 'cairo=disabled',
                                               'chafa=disabled', 'icu=disabled'])
  # WrapDB's SDL3_ttf marks no exports for MSVC: its DLL comes without an import library.
  sdl3_ttf_dep = dependency('sdl3_ttf', fallback : ['sdl3_ttf', 'sdl3_ttf_dep'],
    default_options : cpp.get_id() == 'msvc' ? ['default_library=static'] : [])
  sdl_platform_src = 'backends/sdl_platform_desktop.cpp'
endif
sdl3_image_dep = dependency('sdl3_image', fallback : ['sdl3_image', 'sdl3_image_dep'])

fonts_dir = meson.project_source_root() / 'assets' / 'fonts'
fonts_install_dir = get_option('datadir') / 'prism' / 'fonts'
ui_font_path = fonts_dir / 'NotoSans-Regular.ttf'
mono_font_path = fonts_dir / 'JetBrainsMonoNerdFont-Regular.ttf'

# WebGPU renderer (opt-in, -Dwebgpu=enabled): prebuilt wgpu-native, one wrap per platform.
wgpu_wraps = {
  'linux-x86_64' : 'wgpu-native-linux-x86_64',
  'linux-aarch64' : 'wgpu-native-linux-aarch64',
  'darwin-x86_64' : 'wgpu-native-macos-x86_64',
  'darwin-aarch64' : 'wgpu-native-macos-aarch64',
}
wgpu_platform = host_machine.system() + '-' + host_machine.cpu_family()
prism_webgpu_dep = dependency('', required : false)
if get_option('webgpu').allowed() and wgpu_platform in wgpu_wraps
  wgpu_native_dep = subproject(wgpu_wraps[wgpu_platform]).get_variable('wgpu_native_dep')
  prism_webgpu_lib = build_target('prism-webgpu',
    'backends/wgpu_renderer.cpp',
    target_type : prism_lib_type,
    dependencies : [prism_core_dep, wgpu_native_dep],
    install : true,
  )
  prism_webgpu_dep = declare_dependency(
    link_with : prism_webgpu_lib,
    dependencies : [prism_core_dep, wgpu_native_dep],
  )
elif get_option('webgpu').enabled()
  error('webgpu: no prebuilt wgpu-native for ' + wgpu_platform)
endif

# The SDL backend draws with WebGPU when asked (RenderConfig::renderer) if it was built with it.
# The menus of vb.menu_bar in macOS's own menu bar: AppKit through an Objective-C shim, which
# needs Apple clang while PRISM's C++ may be GCC there.
sdl_menu_bar_src = 'backends/sdl_menu_bar_none.cpp'
sdl_menu_bar_parts = []
sdl_menu_bar_deps = []
if host_machine.system() == 'darwin'
  add_languages('objc', native : false, required : true)
  appkit = dependency('appleframeworks', modules : ['AppKit'])
  sdl_menu_bar_src = 'backends/sdl_menu_bar_mac.cpp'
  sdl_menu_bar_deps += appkit
  sdl_menu_bar_parts += static_library('prism_mac_menu', 'backends/mac_menu.m', 'backends/mac_clipboard.m',
    objc_args : ['-fobjc-arc'], dependencies : appkit, pic : true)
endif

sdl_webgpu_src = prism_webgpu_dep.found() ? 'backends/sdl_webgpu.cpp' : 'backends/sdl_webgpu_stub.cpp'

prism_software_backend_lib = build_target('prism-software-backend',
  prism_audio_sources,
  prism_image_sources,
  'backend.cpp',
  'backends/software_backend.cpp',
  'backends/window_picture.cpp',
  'backends/sdl_window.cpp',
  'backends/sdl_clipboard.cpp',
  'backends/sdl_text_measurer.cpp',
  'backends/sdl_font_set.cpp',
  'backends/font_lookup.cpp',
  'backends/system_fonts.cpp',
  'backends/settings_dir.cpp',
  'backends/sdl_image_decoder.cpp',
  'backends/sdl_audio.cpp',
  sdl_platform_src,
  sdl_webgpu_src,
  'backends/menu_rows.cpp',
  sdl_menu_bar_src,
  target_type : prism_lib_type,
  link_whole : sdl_menu_bar_parts,
  # dl: dladdr() lives in libdl before glibc 2.34; empty dependency elsewhere.
  dependencies : [prism_core_dep, sdl3_dep, sdl3_ttf_dep, sdl3_image_dep, prism_webgpu_dep, sdl_menu_bar_deps,
                  meson.get_compiler('cpp').find_library('dl', required : false),
                  # shell32: the files copied in Explorer (sdl_clipboard.cpp, DragQueryFileW)
                  host_machine.system() == 'windows' ? meson.get_compiler('cpp').find_library('shell32') : []],
  cpp_args : ['-DPRISM_SDL_BACKENDS',
              '-DPRISM_UI_FONT_PATH="' + ui_font_path + '"',
              '-DPRISM_UI_FONT_INSTALL_PATH="' + fonts_install_dir / 'NotoSans-Regular.ttf' + '"',
              '-DPRISM_MONO_FONT_PATH="' + mono_font_path + '"',
              '-DPRISM_MONO_FONT_INSTALL_PATH="' + fonts_install_dir / 'JetBrainsMonoNerdFont-Regular.ttf' + '"'],
  install : true,
)

endif # end sdl_enabled

# HTTP (net/http.hpp): cpp-httplib behind prism-net. Header-only upstream; TLS when OpenSSL is
# found. No sockets in the browser, so never built there.
prism_net_dep = dependency('', required : false)
httplib_dep = dependency('', required : false)
if host_machine.system() != 'emscripten' and http_on
  # Its async name lookup calls GetAddrInfoExCancel, which MinGW's headers do not declare.
  httplib_options = ['zlib=disabled', 'brotli=disabled', 'zstd=disabled']
  if host_machine.system() == 'windows'
    httplib_options += 'non_blocking_getaddrinfo=disabled'
  endif
  httplib_dep = dependency('cpp-httplib', required : get_option('http'), fallback : ['cpp-httplib', 'cpp_httplib_dep'],
                           default_options : httplib_options)
  # A system header: its own warnings (OpenSSL 4.1 deprecations, ...) are not ours to fail on.
  httplib_dep = httplib_dep.as_system('system')
  # httplib.h asks for winsock and the certificate store with #pragma comment(lib), which only
  # MSVC reads: MinGW must be told. Part of httplib_dep, so the test's own server gets them too.
  if host_machine.system() == 'windows' and httplib_dep.found()
    httplib_dep = declare_dependency(dependencies : [httplib_dep,
                                                     meson.get_compiler('cpp').find_library('ws2_32'),
                                                     meson.get_compiler('cpp').find_library('crypt32')])
  endif
  if httplib_dep.found()
    prism_net_lib = build_target('prism-net', 'net/http.cpp',
      target_type : optional_lib_type,
      dependencies : [prism_core_dep, httplib_dep],
      install : is_own_project,
      build_by_default : is_own_project,
    )
    prism_net_dep = declare_dependency(link_with : prism_net_lib, dependencies : [prism_core_dep])
  endif
endif

# Markdown (text/markdown.hpp): GitHub's CommonMark parser, cmark-gfm, into a text::Document.
# Static, like libunibreak: a wheel needs no extra shared library. Its own warnings are not ours.
prism_markdown_dep = dependency('', required : false)
if markdown_on
  cmark_dep = dependency('libcmark-gfm', required : get_option('markdown'),
                         fallback : ['cmark-gfm', 'cmark_gfm_dep'],
                         default_options : ['default_library=static', 'werror=false', 'warning_level=0'])
  if cmark_dep.found()
    # WrapDB's port writes Python's True into its export headers (#if True), which the
    # preprocessor reads as 0: the static build is not seen as static, and on Windows every
    # function is declared dllimport. Said here instead, for whoever compiles against it.
    cmark_dep = declare_dependency(dependencies : cmark_dep, compile_args : ['-DCMARK_GFM_STATIC_DEFINE'])
    # Static: one source over a static parser. A DLL would export only cmark's own functions
    # (its objects carry dllexport, which turns MinGW's export-everything off), not ours.
    prism_markdown_sources = files('text/markdown.cpp', 'text/html_tokens.cpp', 'text/html_page.cpp')
    prism_markdown_lib = static_library('prism-markdown', prism_markdown_sources,
      dependencies : [prism_core_dep, cmark_dep.as_system('system')],
      build_by_default : is_own_project,
    )
    prism_markdown_dep = declare_dependency(link_with : prism_markdown_lib, dependencies : [prism_core_dep])
  endif
endif

# Syntax definitions (text/syntax.hpp): KDE's XML definitions through pugixml, their regular
# expressions through PCRE2. Static, like markdown: a wheel needs no extra shared library.
prism_syntax_dep = dependency('', required : false)
if syntax_on
  pugixml_dep = dependency('pugixml', required : get_option('syntax'),
                           fallback : ['pugixml', 'pugixml_dep'],
                           default_options : ['default_library=static', 'werror=false', 'warning_level=0',
                                              'tests=false'])
  pcre2_dep = dependency('libpcre2-8', required : get_option('syntax'),
                         fallback : ['pcre2', 'libpcre2_8_dep'],
                         default_options : ['default_library=static', 'werror=false', 'warning_level=0'])
  if pugixml_dep.found() and pcre2_dep.found()
    prism_syntax_lib = static_library('prism-syntax', 'text/syntax_definition.cpp', 'text/syntax_match.cpp',
      'text/syntax_highlighter.cpp',
      'text/syntax_repository.cpp',
      dependencies : [prism_core_dep, pugixml_dep, pcre2_dep.as_system('system')],
      build_by_default : is_own_project,
    )
    prism_syntax_dep = declare_dependency(link_with : prism_syntax_lib, dependencies : [prism_core_dep])
  endif
endif

# Byte streams (io/streams.hpp): TCP and serial ports through standalone Asio (header-only) behind
# prism-io. No sockets in the browser, so never built there.
prism_io_dep = dependency('', required : false)
if host_machine.system() != 'emscripten' and io_on
  asio_dep = dependency('asio', required : get_option('io'), fallback : ['asio', 'asio_dep']).as_system('system')
  if asio_dep.found()
    # Asio's accept uses AcceptEx from mswsock; WrapDB's asio links only ws2_32.
    io_platform_deps = host_machine.system() == 'windows' ? [meson.get_compiler('cpp').find_library('mswsock')] : []
    prism_io_lib = build_target('prism-io', 'io/streams.cpp',
      target_type : optional_lib_type,
      dependencies : [prism_headers_dep, asio_dep] + io_platform_deps,
      install : is_own_project,
      build_by_default : is_own_project,
    )
    prism_io_dep = declare_dependency(link_with : prism_io_lib, dependencies : [prism_headers_dep])
  endif
endif

# The terminal (terminal/terminal.hpp): Ghostty's engine behind prism-terminal, static like syntax.
# It is written in Zig, taken from the PATH or from the `ziglang` Python package; on Windows its
# prebuilt DLL serves (x86_64). simplify: no cross build, until a target needs one (Zig can target it),
# and no Windows on Arm, though Ghostty has a DLL for it: nothing of PRISM is built there.
prism_terminal_dep = dependency('', required : false)
if terminal_on and host_machine.system() != 'emscripten' and not meson.is_cross_build()
  zig_version = ['>=0.17', '<0.18']
  if host_machine.system() != 'windows'
    zig = find_program('zig', version : zig_version, version_argument : 'version', required : false)
    if not zig.found()
      zig_in_python = run_command(find_program('python3'), '-c',
        'import pathlib, ziglang; print(pathlib.Path(ziglang.__file__).with_name("zig"))', check : false)
      if zig_in_python.returncode() == 0
        zig = find_program(zig_in_python.stdout().strip(), version : zig_version, version_argument : 'version', required : false)
        if zig.found()
          meson.override_find_program('zig', zig)   # Meson refuses this for one it found as 'zig'
        endif
      endif
    endif
    if not zig.found() and get_option('terminal').enabled()
      error('terminal: Zig 0.17 not found (`pip install "ziglang==0.17.*"` is enough)')
    endif
  endif
  if host_machine.system() == 'windows' and host_machine.cpu_family() == 'x86_64'
    ghostty_vt_windows = subproject('ghostty-vt-windows')
    ghostty_vt_dep = ghostty_vt_windows.get_variable('ghostty_vt_dep')
    terminal_engine_found = true
  else
    terminal_engine_found = host_machine.system() != 'windows' and zig.found()
    if terminal_engine_found
      ghostty_vt_dep = subproject('ghostty-vt').get_variable('ghostty_vt_dep')
    endif
  endif
  if terminal_engine_found
    prism_terminal_lib = static_library('prism-terminal', ['terminal/emulator.cpp', 'terminal/terminal.cpp', 'terminal/box_drawing.cpp', 'terminal/find_box.cpp'],
      dependencies : [prism_core_dep, ghostty_vt_dep],
      build_by_default : is_own_project,
    )
    prism_terminal_dep = declare_dependency(link_with : prism_terminal_lib, dependencies : [prism_core_dep, ghostty_vt_dep])
  endif
endif

# CRDT (doc/design/sync.md, include/prism/crdt/): model fields shared between replicas, through
# ycpp, a Yjs-compatible CRDT in plain C++ that subprojects/ycpp.wrap pins. Static, like markdown,
# and a wheel needs no extra shared library. ycpp's types stay inside src/crdt/: the public API
# carries plain values and bytes only.
prism_crdt_dep = dependency('', required : false)
if crdt_on
  # Text for Doc::bind_text (a shared Markdown source), and undo for the per-peer history the
  # editor's Ctrl+Z goes through. The map-only board build is ycpp's own size check; PRISM's boards
  # pay for both until bind_text is optional.
  ycpp_dep = dependency('ycpp', default_options : ['text=enabled', 'undo=enabled'])
  # Room is the relay on its own, so a transport that is not cpp-httplib (the board's server) keeps
  # it: no sockets, no threads, no prism-net.
  crdt_sources = ['crdt/doc.cpp', 'crdt/rich_text.cpp', 'crdt/review.cpp', 'crdt/sync.cpp', 'crdt/room.cpp', 'crdt/presence.cpp']
  crdt_deps = [prism_core_dep, ycpp_dep]
  # Hub and Client are transports over cpp-httplib's WebSocket server and client, the dependency
  # prism-net already brings. Without it prism-crdt still builds, with no way to reach a peer.
  if prism_net_dep.found()
    crdt_sources += 'crdt/hub.cpp'
    crdt_deps += [prism_net_dep, httplib_dep]
  endif
  crdt_link_args = []
  # The browser has no server sockets, and its client is emscripten/websocket.h: same Client API,
  # implemented in client_web.cpp, whose symbols -lwebsocket.js provides at link time.
  if host_machine.system() == 'emscripten'
    crdt_sources += 'crdt/client_web.cpp'
    crdt_link_args += '-lwebsocket.js'
  endif
  prism_crdt_lib = static_library('prism-crdt', crdt_sources,
    dependencies : crdt_deps,
    build_by_default : is_own_project,
  )
  prism_crdt_dep = declare_dependency(link_with : prism_crdt_lib,
    link_args : crdt_link_args,
    dependencies : [prism_core_dep, ycpp_dep.partial_dependency(links : true)])
endif

if sdl_enabled
# OFL: the licence texts travel with the fonts. Own install tag, so wheels (tags runtime,
# python-runtime) don't carry a second copy: the Python package ships its own (python/prism).
# The script fonts and the emoji are found beside the UI font (SdlFontSet::script_font_files, picture_font_file).
script_font_paths = [fonts_dir / 'NotoSansHebrew-Regular.ttf', fonts_dir / 'NotoSansArabic-Regular.ttf',
                     fonts_dir / 'NotoEmoji-Regular.ttf', fonts_dir / 'PrismEmoji-Color.ttf']   # by scripts/make_emoji_font.py
# The real bold and italic faces of both fonts, found beside them (SdlFontSet::styled). Those of the mono font are
# JetBrains's own (0.27 MB each, where the Nerd Font's are 2.4): the icons come from the regular face.
ui_style_paths = [fonts_dir / 'NotoSans-Bold.ttf', fonts_dir / 'NotoSans-Italic.ttf',
                  fonts_dir / 'NotoSans-BoldItalic.ttf']
mono_style_paths = [fonts_dir / 'JetBrainsMono-Bold.ttf', fonts_dir / 'JetBrainsMono-Italic.ttf',
                    fonts_dir / 'JetBrainsMono-BoldItalic.ttf']
bundled_font_files = [ui_font_path, mono_font_path] + ui_style_paths + mono_style_paths + script_font_paths + [
                      fonts_dir / 'NotoSans-OFL.txt', fonts_dir / 'JetBrainsMono-OFL.txt',
                      fonts_dir / 'NotoSansScripts-OFL.txt', fonts_dir / 'NotoEmoji-OFL.txt',
                      fonts_dir / 'PrismEmoji-CC-BY.txt']
install_data(bundled_font_files, install_dir : fonts_install_dir, install_tag : 'fonts')

prism_software_backend_dep = declare_dependency(
  link_with : prism_software_backend_lib,
  dependencies : [prism_core_dep],
)


# In a browser the main thread must keep returning to the page's event loop, but the backend's
# loop blocks in SDL_WaitEvent. Under JSPI, SDL's wait sleeps via emscripten_sleep, which
# suspends the wasm stack and resumes it later -- so the desktop loop runs unchanged. The font is
# preloaded into the virtual filesystem at its desktop path, so font lookup is unchanged too.
# One pre-started worker for model_app's logic thread: without it emscripten spawns the worker
# on demand and warns that the (exhausted) pool may deadlock.
app_link_args = []
app_sources = []
if host_machine.system() == 'emscripten'
  # 10k of the Nerd Font's 11.7k characters are icons PRISM never draws. The page ships subsets
  # with only the text ranges (Latin, IPA, Greek, Cyrillic, punctuation, arrows, maths, box
  # drawing, shapes) -- plus, for mono, the icons with a name -- instead of ~1.9 MB of fonts.
  # Each subset is preloaded at its desktop path, so font lookup is unchanged. pyftsubset comes
  # from fonttools.
  text_ranges = 'U+0000-02FF,U+0370-03FF,U+0400-052F,U+1E00-1EFF,U+2000-2BFF,U+FB00-FB06,U+FFFD'
  # The icons with a name (ui/icons.hpp), a folder, and those of files (ui/icons.cpp).
  icon_ranges = 'U+EA60-EC1E,U+F07B,U+E606,U+E60B,U+E60C,U+E60E,U+E614,U+E615,U+E61D,U+E61E,U+E627,U+E628,U+E678,U+E6A8,U+E6B2,U+E702,U+E73E,U+E794,U+E7A8,U+F023,U+F0A3,U+F0AD,U+F0F6,U+F0FD,U+F15B,U+F1C1,U+F1C5,U+F1C6,U+F308,U+F489'
  web_fonts = []
  app_link_args = ['-sJSPI', '-sPTHREAD_POOL_SIZE=1',
                   # settings kept in the page's IndexedDB (backends/web_settings.js says how)
                   '-lidbfs.js', '--pre-js=' + (meson.current_source_dir() / 'backends' / 'web_settings.js')]
  foreach f : [[ui_font_path, 'web_ui_font.ttf', text_ranges],
               [ui_style_paths[0], 'web_ui_bold.ttf', text_ranges],
               [ui_style_paths[1], 'web_ui_italic.ttf', text_ranges],
               [ui_style_paths[2], 'web_ui_bold_italic.ttf', text_ranges],
               [mono_style_paths[0], 'web_mono_bold.ttf', text_ranges],
               [mono_style_paths[1], 'web_mono_italic.ttf', text_ranges],
               [mono_style_paths[2], 'web_mono_bold_italic.ttf', text_ranges],
               [mono_font_path, 'web_mono_font.ttf', text_ranges + ',' + icon_ranges]]
    t = custom_target(f[1],
      input : f[0],
      output : f[1],
      command : [find_program('pyftsubset'), '@INPUT@', '--output-file=@OUTPUT@', '--layout-features=*',
                 '--unicodes=' + f[2]],
    )
    web_fonts += t
    app_link_args += ['--preload-file', t.full_path() + '@' + f[0]]
  endforeach
  app_sources = web_fonts
  foreach f : script_font_paths   # small already (Hebrew 26 KB, Arabic 229 KB, signs 58 KB) but the emoji (1.7 MB)
    app_link_args += ['--preload-file', f + '@' + f]
  endforeach
endif

# Convenience: core + default software backend (SDL3 headers exposed for keycodes etc.)
prism_dep = declare_dependency(
  dependencies : [prism_core_dep, prism_software_backend_dep, sdl3_dep],
  sources : app_sources,
  link_args : app_link_args,
)
endif # end sdl_enabled
