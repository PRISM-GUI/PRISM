#!/usr/bin/env python3
"""Fetch KDE's syntax highlighting reference tests, then run a test program over them.

    scripts/fetch_kde_syntax_tests.py CACHE_ROOT TEST_PROGRAM

The files go to CACHE_ROOT/<COMMIT>/{input,reference,syntax}, once: a folder with a SOURCE file is
complete and is reused. TEST_PROGRAM runs with PRISM_KDE_DATA set to that folder. When the files cannot
be downloaded, or not in SECONDS, the exit status is 77, which meson reports as a skip.

For each INPUT:DEFINITION pair of PAIRS: the input (autotests/input/<name>), its reference
(autotests/reference/<name>.ref) and its optional `.syntax` hint (the definition to use) from KDE's
syntax-highlighting repository at COMMIT, plus the named definition and what it needs (data/syntax/*.xml)
and, recursively, every definition a `##Name` include or context switch names. Definition names resolve
to files through kate-editor.org's update list of the commit's KF series (update-<major.minor>.xml, from
KF_VERSION). A definition missing from the repository (generated from a template) comes from the `url`
of that list instead.

Everything downloaded is data: it is only written to disk, never executed.
"""
import concurrent.futures
import datetime
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

RAW = "https://invent.kde.org/frameworks/syntax-highlighting/-/raw/{commit}/{path}"
UPDATE_LIST = "https://kate-editor.org/syntax/update-{series}.xml"
KF_VERSION = re.compile(r'set\(KF_VERSION "(\d+\.\d+)')
FALLBACK_HOST = "kate-editor.org"
DEFINITION_ENTRY = re.compile(r'<Definition name="([^"]+)" url="([^"]+)"')
CONTEXT_ATTRIBUTE = re.compile(r'\w*[Cc]ontext="([^"]*)"')
MAX_BYTES = 16 * 1024 * 1024
SAFE_FILE = re.compile(r"[A-Za-z0-9_.+-]+\.xml")
COMMIT = "a418fce921e3a5c40a40c44f8dd13b7e2ea02353"
PAIRS = [
    ("highlight.cpp", "C++"), ("test.py", "Python"), ("highlight.sh", "Bash"), ("highlight.cmake", "CMake"),
    ("test.rs", "Rust"), ("test.yaml", "YAML"), ("test.json.witherror", "JSON"), ("test.markdown", "Markdown"),
]
SKIP = 77
SECONDS = 120  # for all the files together: the server may be slow
AT_ONCE = 6


STARTED = time.monotonic()


def get(url):
    left = SECONDS - (time.monotonic() - STARTED)
    if left <= 0:
        raise TimeoutError(f"not done in {SECONDS} s")
    with urllib.request.urlopen(url, timeout=min(left, 30)) as response:
        data = response.read(MAX_BYTES + 1)
    if len(data) > MAX_BYTES:
        raise ValueError(f"{url} is larger than {MAX_BYTES} bytes")
    return data


def get_optional(url):
    try:
        return get(url)
    except urllib.error.HTTPError as error:
        if error.code == 404:
            return None
        raise


def definition_urls(commit):
    cmake = get(RAW.format(commit=commit, path="CMakeLists.txt")).decode("utf-8")
    series = KF_VERSION.search(cmake).group(1)
    entries = DEFINITION_ENTRY.findall(get(UPDATE_LIST.format(series=series)).decode("utf-8"))
    return {name: url for name, url in entries}


def included_names(text):
    """The definitions named by `Context##Name` in any context attribute, also in a `A##X!B##Y` multi-push."""
    values = CONTEXT_ATTRIBUTE.findall(text.decode("utf-8", errors="replace"))
    return {part.split("##", 1)[1] for value in values for part in value.split("!") if "##" in part}


def definition_file(url):
    name = pathlib.PurePosixPath(urllib.parse.urlparse(url).path).name
    if not SAFE_FILE.fullmatch(name):
        raise ValueError(f"unexpected definition file name {name!r}")
    return name


def fetch_definition(commit, url):
    name = definition_file(url)
    text = get_optional(RAW.format(commit=commit, path="data/syntax/" + name))
    if text is None:
        if urllib.parse.urlparse(url).hostname != FALLBACK_HOST:
            raise ValueError(f"no repository file and no trusted fallback for {url}")
        text = get(url)
    return name, text


def fetch_definitions(commit, wanted, pool):
    """Those wanted, then those they name, and so on."""
    urls = definition_urls(commit)
    found, names = {}, set(wanted)
    while names:
        for name in sorted(names - urls.keys()):
            print(f"no definition named {name!r}, skipped", file=sys.stderr)
        known = sorted(names & urls.keys())
        fetched = dict(zip(known, pool.map(lambda name: fetch_definition(commit, urls[name]), known)))
        found |= dict.fromkeys(names) | fetched
        names = {name for _, text in fetched.values() for name in included_names(text)} - found.keys()
    return {name: value for name, value in found.items() if value}


def fetch_input(commit, name):
    base = f"autotests/input/{name}"
    return {
        "input": get(RAW.format(commit=commit, path=base)),
        "reference": get(RAW.format(commit=commit, path=f"autotests/reference/{name}.ref")),
        "syntax": get_optional(RAW.format(commit=commit, path=base + ".syntax")),
    }


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def fetch_into(dest, commit, pairs):
    with concurrent.futures.ThreadPoolExecutor(AT_ONCE) as pool:
        names = [name for name, _ in pairs]
        fetched = dict(zip(names, pool.map(lambda name: fetch_input(commit, name), names)))
        definitions = fetch_definitions(commit, [definition for _, definition in pairs], pool)
    for name, parts in fetched.items():
        write(dest / "input" / name, parts["input"])
        write(dest / "reference" / (name + ".ref"), parts["reference"])
        if parts["syntax"]:
            write(dest / "input" / (name + ".syntax"), parts["syntax"])
    for file_name, text in definitions.values():
        write(dest / "syntax" / file_name, text)
    write(dest / "SOURCE", f"{commit}\n{datetime.date.today().isoformat()}\n".encode())


def ensure_fetched(cache_root):
    """The complete folder of COMMIT under cache_root; made in a temp folder and renamed at the end."""
    final = cache_root / COMMIT
    if (final / "SOURCE").exists():
        return final
    cache_root.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(dir=cache_root, prefix="partial-"))
    try:
        fetch_into(work, COMMIT, PAIRS)
        shutil.rmtree(final, ignore_errors=True)
        work.rename(final)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return final


def main(cache_root, program):
    try:
        folder = ensure_fetched(pathlib.Path(cache_root))
    except (OSError, ValueError, AttributeError) as error:
        print(f"cannot fetch KDE's reference files: {error}", file=sys.stderr)
        return SKIP
    # A cross build (wasm: node) runs its test programs through the wrapper meson names.
    wrapper = shlex.split(os.environ.get("MESON_EXE_WRAPPER", ""))
    return subprocess.run([*wrapper, program], env={**os.environ, "PRISM_KDE_DATA": str(folder)}).returncode


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    sys.exit(main(sys.argv[1], sys.argv[2]))
