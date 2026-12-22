"""Builds libghostty-vt offline and copies its static library where Meson expects it."""

import os
import pathlib
import platform
import shutil
import subprocess
import sys

zig, source, packages, work, output = sys.argv[1:]
# Absolute: Zig runs in the source folder. Everything it writes goes in the build folder.
work = pathlib.Path(work).absolute()
installed = work / "installed"
# The oldest macOS the rest is built for; Zig would build for this machine's.
macos = os.environ.get("MACOSX_DEPLOYMENT_TARGET") if sys.platform == "darwin" else None
arch = {"arm64": "aarch64"}.get(platform.machine(), platform.machine())
target = [f"-Dtarget={arch}-macos.{macos}"] if macos else []
# baseline: a wheel runs on other machines than the one that built it.
subprocess.run(
    [zig, "build", "--prefix", str(installed), "--system", packages, "--cache-dir", str(work / "cache"),
     "-Doptimize=ReleaseFast", "-Dcpu=baseline", "-Dstrip=true", *target],
    cwd=source,
    env={**os.environ, "ZIG_GLOBAL_CACHE_DIR": str(work / "global-cache")},
    check=True,
)
shutil.copyfile(installed / "lib" / "libghostty-vt.a", output)
shutil.rmtree(work)
