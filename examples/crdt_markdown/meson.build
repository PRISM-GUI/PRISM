# crdt_markdown: one Markdown source, two peers in one window, each its own Doc, synced through the
# y-protocols messages (crdt::SyncSession). With prism-markdown each peer renders a preview of the
# source; without it the preview shows the source as it is, as the gallery's document tab does.
# One source file serves the desktop window and the browser page.
if prism_crdt_dep.found()
  crdt_markdown_cpp_args = []
  if prism_markdown_dep.found()
    crdt_markdown_cpp_args += ['-DCRDT_MARKDOWN']
  endif
  executable('crdt_markdown', 'main.cpp',
    include_directories : include_directories('..'),
    dependencies : [prism_dep, prism_crdt_dep, prism_markdown_dep],
    cpp_args : crdt_markdown_cpp_args,
    name_suffix : example_suffix,
    link_args : example_link_args,
    link_depends : example_shell,
  )
endif
