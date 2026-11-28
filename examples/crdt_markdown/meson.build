# crdt_markdown: one Markdown source, two peers in one window, each its own Doc, joined by the
# y-protocols sync (crdt::Link). Each peer renders a preview of the source, so it needs prism-markdown.
if prism_crdt_dep.found() and prism_markdown_dep.found()
  executable('crdt_markdown', 'main.cpp',
    dependencies : [prism_dep, prism_crdt_dep, prism_markdown_dep],
    name_suffix : example_suffix,
    link_args : example_link_args,
    link_depends : example_shell,
  )
endif
