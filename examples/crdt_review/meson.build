# crdt_review: one rich text the user edits, an agent editing a fork of it, and the review that shows
# what the agent changed and takes each change into the original or drops it.
if prism_crdt_dep.found()
  executable('crdt_review', 'main.cpp',
    dependencies : [prism_dep, prism_crdt_dep],
    name_suffix : example_suffix,
    link_args : example_link_args,
    link_depends : example_shell,
  )
endif
