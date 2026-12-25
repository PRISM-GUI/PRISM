"""windows.h, which doctest includes there, defines `near` and `far` as nothing: a test that names a variable so builds everywhere
but with MSVC, and that is known an hour later."""

import pathlib
import re
import sys

_NOT_CODE = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"', re.DOTALL)
_TAKEN = re.compile(r"\b(?:near|far)\b")


def _found(path: pathlib.Path) -> list[str]:
    code = _NOT_CODE.sub(lambda left_out: "\n" * left_out[0].count("\n"), path.read_text(encoding="utf-8"))
    return [f"{path}:{number}: {line.strip()}" for number, line in enumerate(code.splitlines(), 1) if _TAKEN.search(line)]


found = [each for path in sorted(pathlib.Path(sys.argv[1]).glob("*.[ch]pp")) for each in _found(path)]
print("\n".join(found))
sys.exit(1 if found else 0)
