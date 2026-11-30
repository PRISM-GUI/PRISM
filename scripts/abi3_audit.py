"""cibuildwheel's audit command: abi3audit, failing on any symbol outside the stable ABI but
PyGILState_Check.

PyGILState_Check is a documented public function every CPython since 3.4 exports, yet the stable
ABI list leaves it out, and it has no stable stand-in: PyGILState_Ensure answers too, but takes the
GIL to do so, which can deadlock where the glue waits on the logic thread (python/src/common.hpp).
"""

import json
import subprocess
import sys

ALLOWED = {"PyGILState_Check"}


def violations(report: dict) -> list[str]:
    return [
        f"{extension['name']}: {symbol}"
        for wheel in report["specs"].values()
        for extension in wheel["wheel"]
        for symbol in extension["result"].get("non_abi3_symbols") or []
        if symbol not in ALLOWED
    ]


def main(wheel: str) -> int:
    run = subprocess.run(["abi3audit", "--report", wheel], capture_output=True, text=True)
    print(run.stderr, file=sys.stderr)
    lines = [line for line in run.stdout.splitlines() if line.startswith("{")]
    if not lines:
        print(run.stdout)
        print("abi3audit gave no report", file=sys.stderr)
        return 1
    found = violations(json.loads(lines[-1]))
    for line in found:
        print(f"not in the stable ABI: {line}", file=sys.stderr)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
