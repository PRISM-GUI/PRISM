"""Windows: since Python 3.8 an extension's DLLs are no longer looked up on PATH. Meson puts the
build tree's library folders on PATH for the test; this names those (and only those: not every
toolchain's on the machine) to prism's __init__, here and in the Pythons the tests start."""

import os
import sys
from pathlib import Path

if sys.platform == "win32" and os.environ.get("PYTHONPATH"):
    build = Path(os.environ["PYTHONPATH"].split(os.pathsep)[0]).resolve().parent
    os.environ["PRISM_DLL_DIRS"] = os.pathsep.join(
        folder for folder in os.environ.get("PATH", "").split(os.pathsep)
        if folder and Path(folder).is_dir() and Path(folder).resolve().is_relative_to(build))
