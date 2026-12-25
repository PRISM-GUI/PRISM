from pathlib import Path
import re

import pytest

from prism import icons


def test_icons_have_the_names_of_the_cpp_header():
    assert icons.play == "\ueb2c"
    header = Path(__file__).parents[2] / "include/prism/ui/icons.hpp"
    if not header.exists():
        pytest.skip("not run from the sources")
    named = dict(re.findall(r'std::string_view (\w+) = "\\u(\w{4})"', header.read_text()))
    assert {name: chr(int(code, 16)) for name, code in named.items()} == {
        name: value for name, value in vars(icons).items() if isinstance(value, str) and not name.startswith("__")
    }


def test_the_icon_of_a_file():
    assert icons.for_file("a.py") == icons.for_file("B.PYI") != icons.for_file("a.txt")
