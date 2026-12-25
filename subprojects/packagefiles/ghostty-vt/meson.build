# Our own build file: upstream builds with Zig. PRISM's src/meson.build overrides 'zig' with the
# one it found.
project('ghostty-vt', 'c', version : '1.1.0')

packages_dir = subproject('ghostty-vt-deps').get_variable('packages_dir')

# Upstream has no switch for the static library alone, so its shared one is built too, unused.
archive = custom_target('libghostty-vt.a',
  output : 'libghostty-vt.a',
  command : [find_program('python3'), files('build_with_zig.py'), find_program('zig'), meson.project_version(),
             meson.current_source_dir(), packages_dir, '@PRIVATE_DIR@', '@OUTPUT@'],
  console : true,
  install : true,   # prism-terminal, a static library too, needs it at link time
  install_dir : get_option('libdir'),
  install_tag : 'devel',
)

ghostty_vt_dep = declare_dependency(
  include_directories : include_directories('include', is_system : true),
  link_with : archive,
  dependencies : [dependency('threads'), meson.get_compiler('c').find_library('m', required : false)],
  compile_args : ['-DGHOSTTY_STATIC'],
)
