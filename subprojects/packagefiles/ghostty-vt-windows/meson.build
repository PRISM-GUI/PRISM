# Overlay for Ghostty's prebuilt Windows files. The DLL: the static library there does not link with
# MSVC. It is installed beside the programs, and a wheel's repair step finds it on PATH.
project('ghostty-vt-windows', 'c', version : '1.1.0')

ghostty_vt_dep = declare_dependency(
  include_directories : include_directories('include', is_system : true),
  dependencies : meson.get_compiler('c').find_library('ghostty-vt', dirs : meson.current_source_dir() / 'lib'),
)
ghostty_vt_dll = files('bin/ghostty-vt.dll')
install_data(ghostty_vt_dll, install_dir : get_option('bindir'), install_tag : 'runtime')
