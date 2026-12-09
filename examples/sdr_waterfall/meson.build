sdr_waterfall_exe = executable('sdr_waterfall', 'main.cpp', 'radio_source.cpp',
  dependencies : [prism_dep, fmt_dep],
  name_suffix : example_suffix,
  link_args : example_link_args,
  link_depends : example_shell,
)

if not is_wasm
  custom_target('svg_sdr_waterfall',
    output : 'sdr_waterfall.svg',
    command : [sdr_waterfall_exe, '@OUTPUT@'],
    depends : sdr_waterfall_exe,
    build_by_default : true,
  )
endif
