# Perf-lab benchmarks (doc/history/review-2026-08-28.md) -- standalone executables that print numbers,
# not doctest cases. Run manually, e.g.: ./builddir/benchmarks/bench_stall_latency

executable('bench_stall_latency', 'stall_latency.cpp',
  dependencies : [prism_software_backend_dep],
)

executable('bench_widget_scale', 'widget_scale.cpp',
  dependencies : [prism_core_dep, fmt_dep],
)

executable('bench_table_sort', 'table_sort.cpp',
  dependencies : [prism_core_dep, fmt_dep],
)

executable('bench_text_scale', 'text_scale.cpp',
  dependencies : [prism_core_dep, fmt_dep],
)

executable('bench_node_board_scale', 'node_board_scale.cpp',
  dependencies : [prism_core_dep, fmt_dep],
)

executable('bench_scope_frame', 'scope_frame.cpp',
  dependencies : [prism_embedded_apps_dep, prism_raster_dep, fmt_dep],
)

executable('bench_dirty_area', 'dirty_area.cpp',
  dependencies : [prism_embedded_apps_dep, prism_raster_dep, fmt_dep],
)
