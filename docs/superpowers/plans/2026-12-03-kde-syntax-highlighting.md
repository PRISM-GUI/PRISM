# KDE Syntax Highlighting Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** PRISM code editors highlight with KDE's syntax definition files, read unmodified from folders; Candide downloads the definitions on first start.

**Architecture:** A new optional static library `prism-syntax` (`-Dsyntax`, like `prism-markdown`) parses KDE XML with pugixml, matches `RegExpr` rules with PCRE2, and implements the existing `text::Highlighter` interface with a context-stack engine whose stacks are interned into the `uint32_t` state. A small registry in libprism lets `vb.code_editor(doc, name)` find a KDE definition by name before falling back to the built-in rule languages. Candide downloads KDE's published set into its cache and points PRISM at it.

**Tech Stack:** C++26, Meson, pugixml 1.15 and pcre2 10.49 (WrapDB), doctest, nanobind; Python 3.14 for Candide.

**Spec:** docs/superpowers/specs/2026-12-03-kde-syntax-highlighting-design.md

## Global Constraints

- Read KDE definition files as they are; never edit one to make it pass.
- `text::Highlighter` stays as it is: `State highlight(std::string_view line, State before, std::vector<Span>& out) const`. State 0 is the start of a document.
- Equal context stacks (and equal dynamic captures) give equal state numbers.
- Colors come from the theme. The engine emits `text::Style` values only.
- No Qt, no KF6. pugixml and pcre2 come from WrapDB (`meson wrap install pugixml`, `meson wrap install pcre2`), linked statically into `prism-syntax`, like cmark-gfm into `prism-markdown`.
- `-Dsyntax` is a feature, `auto`; off on bare metal (`host_machine.system() == 'none'`), like `markdown` in meson.build line 97.
- No mutable `inline` variable in a header (AGENTS.md): registries live in a .cpp.
- Ruling: style mapping for now onto the existing `Style` values only (table in Task 3); no new `Style` values or theme colors in this plan. `simplify:` comment at the table: "new Style values (operator, control flow, built-in...) with theme colors when the mapped look is not enough".
- Builds and tests: the laptop container only, one foreground command at a time (commands in every task).
- Commit trailer: `Co-Authored-By: Claude Haiku 5.5 <noreply@anthropic.com>` for Haiku work.

Reference implementation (MIT, behaviour to follow where the format is silent): KSyntaxHighlighting,
https://invent.kde.org/frameworks/syntax-highlighting, files `src/lib/rule.cpp`,
`src/lib/abstracthighlighter.cpp`, `src/lib/definition.cpp`, `src/lib/context.cpp`
(raw: `https://invent.kde.org/frameworks/syntax-highlighting/-/raw/master/<path>`). Read them; do
not copy Qt types.

Build and test commands (every task):
```
cd /home/jeandet/Documents/prog/PRSIM && rsync -az --exclude 'builddir*/' --exclude '.venv/' --exclude 'subprojects/ycpp/' --exclude .git/ --exclude '.superpowers/' ./ pc-p-jeandet:prism-box/PRSIM/ && ssh pc-p-jeandet 'podman exec -w /home/coder/PRSIM prism-build bash -lc "ninja -C builddir 2>&1 | grep -E \"error|FAILED\" | head -30; ninja -C builddir 2>&1 | tail -1"'
ssh pc-p-jeandet 'podman exec -w /home/coder/PRSIM prism-build bash -lc "meson test -C builddir <name> 2>&1 | tail -5"'
```
A new wrap or meson option needs `meson setup --reconfigure builddir` inside the container first.
Full suites: `meson test -C builddir 2>&1 | grep -E "^(Ok|Fail)"` and
`PYTHONPATH=builddir/python timeout 600 python3 -m pytest -q -p no:cacheprovider python/tests 2>&1 | tail -2`.

## Review Focus

1. A definition whose `RegExpr` does not compile under PCRE2 (KDE uses Qt's PCRE2 flavour, mostly compatible): that rule is skipped with one log line, the rest of the file highlights (Task 2 test).
2. A `##Other` include naming a definition not in any folder: the include is skipped, no crash (Task 4 test).
3. A rule that matches zero characters without switching context (an empty `RegExpr` match, a `lookAhead` that pops nothing): the engine must advance one character or stop, never loop forever (Task 3 test).
4. A very long line (a minified JSON file, 1 MB on one line): highlighting finishes, linear in the line's length (Task 3 test, 100,000 characters under 1 s on the laptop).
5. Editing a line in the middle of a 10,000-line file: only lines whose start state changed are re-highlighted (Task 3 test through state equality).

---

### Task 1: Build plumbing and the definition model

**Files:**
- Modify: `meson_options.txt`, `meson.build` (the `foreach o : ['http', 'io', 'markdown']` list), `src/meson.build` (next to the markdown block, ~line 348), `tests/meson.build` (next to `markdown`, ~line 416)
- Create: `subprojects/pugixml.wrap`, `subprojects/pcre2.wrap` (via `meson wrap install`)
- Create: `include/prism/text/syntax.hpp`, `src/text/syntax_definition.cpp`
- Test: `tests/test_syntax_definition.cpp` (registered as `syntax_definition`, only when `prism_syntax_dep.found()`)

**Interfaces:**
- Produces (namespace `prism::text::syntax`):
  - `enum class DefaultStyle : std::uint8_t` with KDE's 31 names in KDE order: `normal, keyword, function, variable, control_flow, operator_, built_in, extension, preprocessor, attribute, character, special_char, string, verbatim_string, special_string, import, data_type, dec_val, base_n, floating, constant, comment, documentation, annotation, comment_var, region_marker, information, warning, alert, others, error` (XML values `dsNormal` ... `dsError`).
  - `struct ItemData { std::string name; DefaultStyle style; };`
  - `enum class RuleKind` (one per KDE rule element: `DetectChar, Detect2Chars, AnyChar, StringDetect, WordDetect, RegExpr, keyword, Int, Float, HlCOct, HlCHex, HlCStringChar, HlCChar, RangeDetect, LineContinue, DetectSpaces, DetectIdentifier, IncludeRules`).
  - `struct ContextSwitch { int pops = 0; std::string push; };` parsed from `#stay`, `#pop`, `#pop#pop`, `#pop!Name`, `Name`, `Name##Def` (`push` keeps the raw target name; resolution is Task 3/4).
  - `struct Rule { RuleKind kind; std::string attribute; ContextSwitch context; std::string string; char32_t char0 = 0, char1 = 0; bool insensitive = false, dynamic = false, look_ahead = false, first_non_space = false, minimal = false; int column = -1; std::string include; std::vector<Rule> children; };` (`string` holds `String`, keyword list name, or include target; `children` are a rule's nested rules, e.g. under `Int`).
  - `struct Context { std::string name; std::string attribute; ContextSwitch line_end, line_empty, fallthrough; bool has_fallthrough = false; std::vector<Rule> rules; };`
  - `struct Definition { std::string name, section; std::vector<std::string> extensions, mimetypes; int priority = 0; int version = 0; std::string license; bool case_sensitive = true; std::string weak_delimiters, additional_delimiters; std::map<std::string, std::vector<std::string>> keyword_lists, list_includes; std::vector<Context> contexts; std::vector<ItemData> item_datas; };`
  - `std::optional<Definition> parse_definition(std::string_view xml, std::string* error = nullptr);`
  - `std::optional<Definition> parse_header(std::string_view xml);` (name, section, extensions, mimetypes, priority, version, license only; no contexts).

- [ ] **Step 1: Add the wraps and the option.** `meson wrap install pugixml` and `meson wrap install pcre2` (run locally: they only write `.wrap` files). `meson_options.txt`: `option('syntax', type : 'feature', value : 'auto', description : 'Build prism-syntax: KDE syntax definitions, through pugixml and PCRE2')`. Add `'syntax'` to the foreach in meson.build. In src/meson.build, model the block on markdown's: `prism_syntax_dep`, a static `prism-syntax` library over `text/syntax_definition.cpp`, pugixml and pcre2 (`pcre2-8`, static, `werror=false`, `warning_level=0`). Register `syntax_definition` in tests/meson.build when found.
- [ ] **Step 2: Write the failing tests** in `tests/test_syntax_definition.cpp`, on inline XML strings:
  - `"a header gives name, extensions, mimetypes and priority"`: `<language name="Toy" section="Sources" extensions="*.toy;*.ty" mimetype="text/x-toy" priority="5" version="3" license="MIT">` → `extensions == {"*.toy", "*.ty"}`, `priority == 5`, `version == 3`.
  - `"contexts, rules and item datas are read in order"`: two contexts, the first with `<DetectChar attribute="String" context="str" char="&quot;"/>` and `<keyword attribute="Keyword" String="kw"/>`; `rules[0].kind == RuleKind::DetectChar`, `rules[0].char0 == U'"'`, `rules[0].context.push == "str"`; `item_datas` maps `"String"` to `DefaultStyle::string`.
  - `"context switches parse"`: `#stay` → `{0, ""}`, `#pop#pop` → `{2, ""}`, `#pop!Other` → `{1, "Other"}`, `Cmt##Doxygen` → `{0, "Cmt##Doxygen"}`.
  - `"keyword lists keep their items, trimmed"`: `<list name="kw"><item> if </item><item>else</item></list>` → `{"if", "else"}`.
  - `"a list's includes are kept apart from its items"`: `<list name="all"><include>kw</include><item>x</item></list>` → `keyword_lists["all"] == {"x"}`, `list_includes["all"] == {"kw"}` (the `keyword` rule resolves them in Task 2).
  - `"a malformed file gives nullopt and an error"`: `"<language"` → `nullopt`, `error` non-empty.
  - `"entities in a definition's DOCTYPE are expanded"`: a `<!DOCTYPE language [ <!ENTITY int "(?:[0-9]+)"> ]>` with `String="&int;"` gives `"(?:[0-9]+)"` (pugixml: `parse_default | parse_doctype` does not expand custom entities; expand them in a pre-pass over the DOCTYPE's `<!ENTITY name "value">` lines, then parse).
- [ ] **Step 3: Run them to see them fail** (they do not compile: no header). Command: the build command, then `meson test -C builddir syntax_definition`. Expected: build error naming `prism/text/syntax.hpp`.
- [ ] **Step 4: Implement** `include/prism/text/syntax.hpp` (the types above) and `src/text/syntax_definition.cpp` (pugixml; attribute names as in KDE's `data/schema/language.xsd`: `char`, `char1`, `String`, `insensitive`, `dynamic`, `lookAhead`, `firstNonSpace`, `column`, `minimal`, `context`, `attribute`, `lineEndContext`, `lineEmptyContext`, `fallthroughContext`, `fallthrough`; `general/keywords` gives `casesensitive`, `weakDeliminator`, `additionalDeliminator`).
- [ ] **Step 5: Run the tests.** Expected: `syntax_definition` OK.
- [ ] **Step 6: Commit** `feat(syntax): read KDE syntax definitions (prism-syntax, -Dsyntax)` with the files above.

### Task 2: Matching one rule at one column

**Files:**
- Create: `src/text/syntax_match.cpp`, `include/prism/text/syntax_match.hpp` (internal header, `prism::text::syntax::match_detail` namespace per AGENTS.md naming)
- Test: `tests/test_syntax_match.cpp` (`syntax_match`)

**Interfaces:**
- Consumes: Task 1's `Rule`, `Definition`.
- Produces: `struct Match { std::size_t length; std::vector<std::string> captures; };` and `std::optional<Match> match_rule(const Rule& rule, const Definition& def, std::string_view line, std::size_t column, std::span<const std::string> captures, const Compiled& compiled);` where `class Compiled` caches one compiled PCRE2 code per `RegExpr` rule (keyed by the rule's address; compiled on first use; a rule that fails to compile is remembered as failed and logs once through `core::log` or `std::fprintf(stderr)` as the codebase does). A match at the column returns its length (0 allowed for lookahead-style zero-width regex), `nullopt` otherwise. Columns and lengths are bytes of UTF-8.

- [ ] **Step 1: Write the failing tests**, one `TEST_CASE` per rule kind, each a minimal `Rule` built in code: `DetectChar` matches `'"'` at column 2 of `ab"c` (length 1); `Detect2Chars` `//`; `AnyChar` with `String="+-*"`; `StringDetect` with `insensitive`; `WordDetect` `int` matches in `int x` but not in `integer` (word boundary from the definition's delimiters: default `.():!+,-<=>%&*/;?[]^{|}~\` plus space and tab, minus `weak_delimiters`, plus `additional_delimiters`); `keyword` over list `{"if","else"}` respects `case_sensitive=false`; `Int` `123` but not `123abc`; `Float` `1.5e3`; `HlCOct` `017`; `HlCHex` `0x1F`; `HlCStringChar` `\n`; `HlCChar` `'a'`; `RangeDetect` `<` to `>` on one line; `LineContinue` `\` at the line's end only; `DetectSpaces`; `DetectIdentifier` `_ab1`; `RegExpr` `[0-9]+` at a column (anchored there: PCRE2_ANCHORED); `RegExpr` `minimal="true"` is non-greedy; `RegExpr` `dynamic="true"` with `String="%1end"` and captures `{"x"}` matches `xend`; `column="0"` only matches at column 0; `firstNonSpace` only after leading spaces; a `RegExpr` with an invalid pattern `(` returns nullopt every time and logs once (Review Focus 1).
- [ ] **Step 2: Run to see them fail.** Expected: build error, no `syntax_match.hpp`.
- [ ] **Step 3: Implement `match_rule`** following `src/lib/rule.cpp` of the reference for each kind's exact semantics (e.g. `Int` and `Float` also require a word boundary before them).
- [ ] **Step 4: Run the tests.** Expected: OK.
- [ ] **Step 5: Commit** `feat(syntax): match each KDE rule kind at a column`.

### Task 3: The engine: contexts, state interning, the Highlighter

**Files:**
- Create: `src/text/syntax_highlighter.cpp`; add to `include/prism/text/syntax.hpp`
- Test: `tests/test_syntax_highlighter.cpp` (`syntax_highlighter`)

**Interfaces:**
- Consumes: Tasks 1-2.
- Produces:
  - `struct Run { std::size_t begin, end; const ItemData* item; };`
  - `class KdeHighlighter final : public text::Highlighter { public: explicit KdeHighlighter(std::shared_ptr<const Definition> def, IncludeResolver resolve = {}); State highlight(std::string_view line, State before, std::vector<Span>& out) const override; State runs(std::string_view line, State before, std::vector<Run>& out) const; };` with `using IncludeResolver = std::function<std::shared_ptr<const Definition>(std::string_view name)>;` (Task 4 passes the repository's lookup; Task 3 tests pass a map).
  - `Style` mapping (the ruling): keyword, control_flow → `keyword`; data_type → `type`; dec_val, base_n, floating, constant → `number`; character, string, verbatim_string, special_string, special_char → `string`; comment, documentation, comment_var, annotation, region_marker → `comment`; preprocessor, import, extension, attribute → `preprocessor`; function, built_in → `function`; alert, error → `error`; warning → `warning`; normal, variable, operator_, information, others → no span.

Engine (follow `abstracthighlighter.cpp`): the state is a stack of `(definition, context index, captures)`; at each column try the top context's rules in order (an `IncludeRules` rule splices the named context's rules in place, `##Def` from another definition through the resolver; `includeAttrib` ignored for now); a match emits a run with the rule's attribute (or the context's when the rule has none) unless `lookAhead`, applies its context switch, and advances by its length; no match: the context's `fallthrough` switch if set, else one character (a whole UTF-8 sequence) in the context's attribute. A zero-length match that leaves the stack unchanged advances one character as a no-match would (Review Focus 3). At the line's end apply `lineEndContext` repeatedly as KDE does; an empty line applies `lineEmptyContext` if set. Adjacent runs with the same item merge. State interning: a per-highlighter `mutable std::vector<Stack>` plus a `mutable std::map<Stack, State>`; state 0 is the stack holding the first context alone; logic thread only (say so in a comment).

- [ ] **Step 1: Write the failing tests** on a toy definition in the test file (a string, parsed by Task 1): a C-like language with keywords, `//` line comments, `/* */` block comments in their own context, and strings.
  - `"a block comment carries over to the next line through the state"`: line 1 `a /* b` ends in a state ≠ 0; line 2 `c */ d` from it gives a comment run `[0,4)`.
  - `"equal stacks give equal states"`: two different lines that both end inside the block comment return the same state.
  - `"a line that ends where it began returns the state it got"`: `int x;` from 0 returns 0.
  - `"#pop and lineEndContext"`: a `//` comment context with `lineEndContext="#pop"` ends at the line's end (next line starts at 0).
  - `"a zero-length match does not loop"`: a context whose only rule is `<RegExpr String="(?=x)" .../>` without a switch, on `abc`, returns (Review Focus 3).
  - `"runs merge and map to styles"`: `if` gives one `Span{0,2,Style::keyword}`; normal text gives no span.
  - `"a 100,000-character line highlights in under one second"` (Review Focus 4; measure with `std::chrono::steady_clock`).
  - `"IncludeRules from another definition"`: the toy definition includes `##Inner` (a second toy definition passed through the resolver map) and its keyword is highlighted.
- [ ] **Step 2: Run to see them fail.** Expected: build error, no `KdeHighlighter`.
- [ ] **Step 3: Implement `KdeHighlighter`.**
- [ ] **Step 4: Run the tests.** Expected: OK.
- [ ] **Step 5: Commit** `feat(syntax): highlight with a KDE definition, its context stack as the line state`.

### Task 4: The repository and the registry

**Files:**
- Create: `src/text/syntax_repository.cpp`; add to `include/prism/text/syntax.hpp`
- Modify: `include/prism/text/highlight.hpp`, `src/text/highlight.cpp`, `src/core/shared_state.cpp` (the registry's storage), `src/app/view_builder.cpp` ~line 536-544
- Test: `tests/test_syntax_repository.cpp` (`syntax_repository`), `tests/test_highlight.cpp` (registry)

**Interfaces:**
- Consumes: Tasks 1-3.
- Produces:
  - libprism (core, always built), `highlight.hpp`: `using HighlighterLookup = const Highlighter* (*)(std::string_view name);` `void set_highlighter_lookup(HighlighterLookup lookup);` and `[[nodiscard]] const Highlighter* highlighter(std::string_view name);` → the lookup's answer when set and non-null, else `&language(name)` when `name` is a built-in language, else `&language(name)` (the rule-less one, as today). `view_builder.cpp` uses `text::highlighter(language)` where it used `&text::language(language)` for `.highlighter` (completion keeps `text::language`).
  - prism-syntax: `class Repository { public: void add_folder(const std::filesystem::path& dir); const KdeHighlighter* by_name(std::string_view name) const; std::optional<std::string> name_for_file(std::string_view file_name) const; std::vector<std::string> names() const; };` and `Repository& repository();` (the process's one, in the .cpp). `add_folder` reads headers only (`parse_header` on each `*.xml`); `by_name` parses on first use and keeps the highlighter (case-insensitive name match); `name_for_file` matches the extension globs (`*.py`, `Makefile`, `*.[ch]`: `?`, `*`, `[...]`) against the file's name, highest `priority` wins; a later folder's definition with the same name and a higher `version` replaces an earlier one. `void install_repository_lookup();` calls `set_highlighter_lookup` with a function over `repository().by_name`.

- [ ] **Step 1: Write the failing tests.** In `test_syntax_repository.cpp`, write two toy definitions into a temp folder:
  - `"a folder's definitions are found by name and by file name"`: `by_name("toy")` non-null; `name_for_file("a.toy") == "Toy"`; `name_for_file("Makefile")` matches a definition with `extensions="Makefile"`.
  - `"priority picks between two definitions for one extension"`.
  - `"a higher version in a later folder wins"`.
  - `"a missing ##include is skipped"` (Review Focus 2): a definition including `##Nowhere` highlights its own rules.
  - `"an unreadable or malformed file is skipped"`.
  In `test_highlight.cpp`: `"highlighter() falls back to the built-in language without a lookup"` and `"a lookup's highlighter wins over the built-in one"` (reset the lookup to nullptr at the end).
- [ ] **Step 2: Run to see them fail.**
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run the tests and the full C++ suite.** Expected: `Fail: 0`.
- [ ] **Step 5: Commit** `feat(syntax): a repository of definition folders; code editors find KDE definitions by name`.

### Task 5: Conformance with KDE's own reference outputs

**Files:**
- Create: `scripts/fetch_kde_syntax_tests.py`, `tests/data/kde/` (fetched files, committed), `tests/test_syntax_kde_reference.cpp` (`syntax_kde_reference`)

**Interfaces:**
- Consumes: Tasks 1-4 (`Repository`, `KdeHighlighter::runs`).

- [ ] **Step 1: The fetch script.** `scripts/fetch_kde_syntax_tests.py COMMIT LANGUAGES...` downloads from `https://invent.kde.org/frameworks/syntax-highlighting/-/raw/<COMMIT>/`: for each input name (`test.py`, `test.cpp`, `test.json`, `highlight.sh`, `test.rs`, `cmake.cmake`, `markdown.md`, `test.yaml`: check the names in `autotests/input/`) the input and `autotests/reference/<name>.ref`, plus the definitions they need from `data/syntax/` and, recursively, every definition their `##Name` includes resolve to (names → files through `https://kate-editor.org/syntax/update-6.10.xml`). Generated definitions that are not in `data/syntax/` (some come from templates) are taken from kate-editor.org's `url` instead. It writes `tests/data/kde/{syntax,input,reference}/` and a `SOURCE` file with the commit and the date. Pin the commit: the current `master` head when the task runs.
- [ ] **Step 2: Write the test**: for each input, highlight it line by line from state 0 with the repository over `tests/data/kde/syntax`, render the runs as the `.ref` format (`<ItemName>text</ItemName>` per run, `<br/>` at each line's end; check an empty line's form against a `.ref`), and `CHECK` equality line by line (report the first differing line per file). The definition is chosen with `name_for_file(input name)`.
- [ ] **Step 3: Run it.** Expected: failures; fix the engine (Tasks 2-3 code) until each language passes. A difference that needs a feature this plan does not have (folding markers `<beginfold>` in the reference: strip them from the reference before comparing) is handled in the test, said in a comment. Any language still failing after real effort is listed in a `known_failing` set in the test with a one-line reason each, and reported.
- [ ] **Step 4: Full C++ suite.** Expected: `Fail: 0`.
- [ ] **Step 5: Commit** `test(syntax): KDE's reference highlighting for eight languages`.

### Task 6: Python, docs, the gallery

**Files:**
- Modify: `python/meson.build` (link `prism_syntax_dep` when found; a define as markdown's `has_markdown`), `python/src/prism_ext.cpp`, `python/prism/__init__.py`, `doc/integrations/python-reference.md`, the code editor page under `doc/widgets/`, `doc/design/text-stack.md` (section 4: the KDE engine), `python/tests/test_prism_python.py`

**Interfaces:**
- Produces (Python): `prism.has_syntax: bool`; `prism.syntax_folder(path)` (adds a folder to `repository()`, installs the lookup on first call); `prism.syntax_for(file_name) -> str | None`; `prism.syntax_names() -> list[str]`.

- [ ] **Step 1: Failing Python tests** (`-k syntax`): write a toy definition into `tmp_path`, `prism.syntax_folder(tmp_path)`, `prism.syntax_for("a.toy") == "Toy"`, and a headless model with `vb.code_editor(doc, "Toy")` shows a keyword span (use how existing code-editor tests read spans, e.g. `doc.spans` or the highlighted-spans helper; search the file for `code_editor`). Skip when `not prism.has_syntax`.
- [ ] **Step 2: Run to see them fail.** **Step 3: Implement.** **Step 4: Run, then both full suites.**
- [ ] **Step 5: Docs** (a "KDE syntax definitions" section in the code editor page, C++ and Python; the reference lines; text-stack.md section 4 updated). **Step 6: Commit** `feat(python): KDE syntax definitions from Python`.

### Task 7 (Candide): download the definitions, use them

**Files (repository /home/jeandet/Documents/prog/candide):**
- Create: `src/candide/core/syntax_download.py`, `tests/core/test_syntax_download.py`
- Modify: `src/candide/app.py` (start-up, `highlight_of`, a command "Update Syntax Definitions")

**Interfaces:**
- Produces: `INDEX_URL = "https://kate-editor.org/syntax/update-6.10.xml"`; `parse_index(xml: str) -> dict[str, tuple[str, int]]` (name → (url, version)); `stale(index, folder: Path) -> list[str]` (names missing from the folder or with a lower `version` in the file's header); `download(folder: Path, fetch=urllib-based default) -> int` (downloads the stale ones, writes each file atomically, returns the count; network errors raise `DownloadError`).

- [ ] **Step 1: Failing tests** with a fake `fetch` (no network): `parse_index` on a two-entry index; `stale` lists a missing file and an older version, not an up-to-date one; `download` writes the files and returns 2; a fetch error leaves no partial file.
- [ ] **Step 2: Run to see them fail. Step 3: Implement.**
- [ ] **Step 4: Wire it:** on start, `prism.syntax_folder(<candide cache>/syntax)` when it has files; if empty, download in a background thread and, when done, add the folder and re-apply the language of open editors; status bar: "Downloading syntax definitions…", then "N syntax definitions" or "Syntax definitions: offline (built-in highlighting)". `highlight_of(core, path)`: a language plugin's `highlight` first, else `prism.syntax_for(path)`, else today's fallback. Command "Update Syntax Definitions" runs `download` again. Window test with a fake fetch.
- [ ] **Step 5: Full Candide suite** (laptop command from the Candide briefs). **Step 6: Commit** `feat(syntax): download KDE's syntax definitions and highlight with them`.
