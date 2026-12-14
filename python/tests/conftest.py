"""Windows: since Python 3.8 an extension's DLLs are no longer looked up on PATH. Meson puts the
build tree's library folders on PATH for the test; this hands those (and only those: not every
toolchain's on the machine) to Python. An installed wheel carries its DLLs and needs none of it."""

import os
import sys
from pathlib import Path

if sys.platform == "win32" and os.environ.get("PYTHONPATH"):
    build = Path(os.environ["PYTHONPATH"].split(os.pathsep)[0]).resolve().parent
    for folder in os.environ.get("PATH", "").split(os.pathsep):
        if folder and Path(folder).is_dir() and Path(folder).resolve().is_relative_to(build):
            os.add_dll_directory(folder)
