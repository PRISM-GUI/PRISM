# crdt_rich: one rich text, two peers in one window, each its own Doc, joined by the y-protocols
# sync (crdt::Link). Both editors are rich, so the formatting travels too; the sample is Markdown, so
# this needs prism-markdown as well.
if prism_crdt_dep.found() and prism_markdown_dep.found()
  executable('crdt_rich', 'main.cpp',
    dependencies : [prism_dep, prism_crdt_dep, prism_markdown_dep],
    name_suffix : example_suffix,
    link_args : example_link_args,
    link_depends : example_shell,
  )
endif
