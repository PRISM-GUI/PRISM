# KDE syntax definitions in PRISM

Status: draft for review (2026-12-03); download question decided.

## Why

Candide (and any PRISM code editor) highlights only the languages PRISM has rules for: C++,
Python, SQL, JSON, TOML, Markdown, diffs. KDE's syntax definitions (the XML files of the
KSyntaxHighlighting framework, used by Kate, KDevelop, Qt Creator) cover about 300 languages and
are maintained by others. The user asked to switch to them "soon".

## Goals

- Read KDE syntax definition files as they are, unmodified, and highlight with them.
- Same `Highlighter` interface (`include/prism/text/highlight.hpp`): per line, from the state the
  line before ended in; an edit re-highlights until a line ends in the same state as before.
- Pick a definition from a file name (extensions, MIME types in each definition's header).
- Colors from the theme, never from the definition.

Non-goals: KDE's color themes (PRISM themes own colors); code folding (later: definitions carry
`beginRegion`/`endRegion`, kept for then); indenters.

Anti-goals: depending on Qt or KF6 (KSyntaxHighlighting itself needs Qt); making the embedded or
browser builds bigger when they do not use it.

## Approaches

**A. Our own engine reading KDE's XML (pick).** A new optional module, like Markdown
(`prism-syntax`, `-Dsyntax`): pugixml to read the files, PCRE2 for the `RegExpr` rules (both on
WrapDB, both work in the browser). The engine is a few hundred lines: a context stack and a rule
loop. KSyntaxHighlighting is MIT, so its engine's behaviour can be followed closely where the
format leaves it open.

**B. Convert the XML at build time** into a compact data file or generated C++, so no XML parser
ships. Smaller at run time, but every definition change needs the converter, and a user cannot
drop a new `.xml` in a folder. Possible later as an optimisation for small targets.

**C. tree-sitter.** Exact trees, but one compiled grammar per language and fewer languages. Stays
the later option for languages where rules are not enough (the design note already plans it
behind the same interface).

## The design (A)

**Engine.** A definition is a list of contexts. Each context has rules tried in order at the
current column; a matching rule gives its text a style and may switch context (push one, `#pop`,
`#pop#pop`, `#stay`, or `#pop!Other`). All KDE rule kinds: `DetectChar`, `Detect2Chars`,
`AnyChar`, `StringDetect`, `WordDetect`, `RegExpr`, `keyword`, `Int`, `Float`, `HlCOct`,
`HlCHex`, `HlCStringChar`, `HlCChar`, `RangeDetect`, `LineContinue`, `DetectSpaces`,
`DetectIdentifier`, `IncludeRules`, with their attributes (`lookAhead`, `firstNonSpace`,
`column`, `insensitive`, `dynamic`). A context's `lineEndContext`, `lineEmptyContext` and
`fallthroughContext` are honoured. `##Other` includes rules from another definition (C++ inside
Markdown, SQL inside Python strings): the repository loads it on first use.

**State.** The `Highlighter` state is a `uint32_t`. A KDE state is a stack of contexts, plus
captured texts for `dynamic` rules (a heredoc's end word). Each definition interns its stacks: the
state number is an index into a table of distinct stacks (0: the start). Equal stacks give equal
numbers, so the "stop when a line ends in the same state" rule keeps working. simplify: the table
only grows; a file with many distinct heredoc words grows it by one entry each. Logic thread only,
like every model value.

**Styles.** Each item style in a definition names one of KDE's 31 default styles. They map onto
PRISM's `Style` names: the existing ones (keyword, type, string, number, comment, preprocessor,
function, error, warning...) plus a few new ones where KDE separates things the eye should
separate: control flow, operator, built-in, variable, constant, character, special character,
attribute, annotation, documentation, import, region marker, alert. The theme gives each a color;
the modern and classic themes, light and dark, get values.

**Repository.** `text::SyntaxRepository` loads every `*.xml` in the folders it is given, reading
only each file's header at first (name, extensions, MIME types, priority); a definition is parsed
on first use. `repository.for_file("src/app.py")` returns the best match by extension pattern
and priority, `repository.by_name("Python")` by name. The built-in rule languages stay, for
builds without the module and as the fallback.

**Where the definitions come from.** KDE's published set (below). Each file declares its license:
most are MIT, some LGPL or GPL; downloading them at run time ships none of them with PRISM or
Candide. PRISM does not compile them in; it reads a folder.

**Getting the definitions: downloaded, like Qt Creator.** KDE publishes an index of every
definition, one per KDE Frameworks version: `https://kate-editor.org/syntax/update-6.10.xml`
(checked 2026-12-03: 439 entries, each `<Definition name url version/>`). Qt Creator downloads
from it (KSyntaxHighlighting's `DefinitionDownloader`). We do the same:
- The wheel ships no definitions; the built-in rule languages work offline from the start.
- Candide downloads the whole set into its cache folder on first start, in the background (a few
  MB, once), then highlights open files again with the KDE definitions. The index has no file
  extensions, so it is all of them, not one language on demand.
- "Update Syntax Definitions" downloads only the entries whose `version` grew.
- The index version we read is fixed in the code and raised when our engine supports what the
  newer format adds; KDE bumps the index name when definitions start using new features.
- Offline or on a failed download: the built-in rules, and a status message.
- The download is plain Python (`urllib`) in Candide; PRISM only reads folders. If a second app
  wants it, it moves into PRISM's Python package.

**Python.** `prism.syntax_folder(path)` adds a folder; `vb.code_editor(doc, "Python")` then
finds the KDE definition by name, and `prism.syntax_for("x.rs")` gives the name for a file.

**Testing.** KDE's repository has, for many languages, an input file and the expected
highlighting (`autotests/input/` and `autotests/reference/`). A test highlights each input with
our engine and compares item styles to the reference. Start with C++, Python, Rust, Bash, CMake,
Markdown, JSON, YAML; add more as they pass. Plus unit tests for each rule kind, the state
interning (an edit stops after one line), and `##` includes. A benchmark: a 10,000-line C++ file,
built-in rules against the KDE definition, per line and for a key press.

## What is left to the builder

The exact names of the new `Style` values and their theme colors; how to cache a compiled regex
(per rule, compiled on first use); how much of KDE's behaviour on malformed definitions to match
(log and skip a bad rule).

## Decided

- 2026-12-03, the user: download the definitions on the fly, as Qt Creator does (see "Getting the
  definitions"). Nothing bundled.
