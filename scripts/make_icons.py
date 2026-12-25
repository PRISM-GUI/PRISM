#!/usr/bin/env -S uv run --script
# /// script
# dependencies = ["fonttools"]
# ///
"""Writes the names of the mono font's Codicons, for C++ and for Python, from the font itself.

Run it after the font changed: `uv run scripts/make_icons.py`.
"""

import keyword
from pathlib import Path

from fontTools.ttLib import TTFont

ROOT = Path(__file__).resolve().parent.parent
FONT = ROOT / "assets/fonts/JetBrainsMonoNerdFont-Regular.ttf"
PREFIX = "cod-"
CPP_KEYWORDS = {"export"}
MADE = "Written by scripts/make_icons.py from the font: change that script, not this file."


def icons() -> list[tuple[str, str]]:
    """(name, character), by name."""
    named = ((glyph.removeprefix(PREFIX), chr(code)) for code, glyph in TTFont(FONT).getBestCmap().items() if glyph.startswith(PREFIX))
    return sorted((name + "_" * (name in CPP_KEYWORDS or keyword.iskeyword(name)), char) for name, char in named)


def header(found) -> str:
    names = "\n".join(f'inline constexpr std::string_view {name} = "\\u{ord(char):04X}";' for name, char in found)
    return f"""#pragma once

// {MADE}

#include <span>
#include <string_view>

// The icons of PRISM's mono font (Codicons), as text: a Button's, a Label's, a tree row's glyph.
// The page of a web build and a board's font have them only if their own font does.
namespace prism::ui::icons {{

struct Named {{
    std::string_view name, glyph;
}};
std::span<const Named> all();   // by name

// The icon of a file called `name`, or a plain page's.
std::string_view for_file(std::string_view name);

{names}

}} // namespace prism::ui::icons
"""


def source(found) -> str:
    rows = "\n".join(f'    {{"{name}", {name}}},' for name, _char in found)
    return f"""// {MADE}

#include <prism/ui/icons.hpp>

namespace prism::ui::icons {{

namespace {{
constexpr Named names[] = {{
{rows}
}};
}} // namespace

std::span<const Named> all() {{ return names; }}

}} // namespace prism::ui::icons
"""


def module(found) -> str:
    names = "\n".join(f'{name} = "\\u{ord(char):04x}"' for name, char in found)
    return f'''"""The icons of PRISM's mono font (Codicons), as text: ``prism.button(icons.play)``. ``for_file(name)`` is the icon of a file.

{MADE}
"""

from ._prism_ext import _icon_for_file as for_file  # noqa: F401

{names}
'''


found = icons()
(ROOT / "include/prism/ui/icons.hpp").write_text(header(found))
(ROOT / "src/ui/icon_names.cpp").write_text(source(found))
(ROOT / "python/prism/icons.py").write_text(module(found))
print(len(found), "icons")
