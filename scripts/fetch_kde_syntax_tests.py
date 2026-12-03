#!/usr/bin/env python3
"""Fetch KDE's syntax highlighting reference tests into tests/data/kde/.

    scripts/fetch_kde_syntax_tests.py COMMIT highlight.cpp:C++ test.py:Python ...

For each INPUT:DEFINITION pair: the input (autotests/input/<name>), its reference (autotests/reference/<name>.ref)
and its optional `.syntax` hint (the definition to use) from KDE's syntax-highlighting repository at
COMMIT, plus the named definition and what it needs (data/syntax/*.xml) and, recursively, every definition a
`##Name` include or context switch names. Definition names resolve to files through kate-editor.org's
update list of the commit's KF series (update-<major.minor>.xml, from KF_VERSION). A definition missing from the repository (generated from a template) comes from the
`url` of that list instead.

Everything downloaded is data: it is only written to disk, never executed.
"""
import datetime
import pathlib
import re
import sys
import urllib.error
import urllib.parse
import urllib.request

RAW = "https://invent.kde.org/frameworks/syntax-highlighting/-/raw/{commit}/{path}"
UPDATE_LIST = "https://kate-editor.org/syntax/update-{series}.xml"
KF_VERSION = re.compile(r'set\(KF_VERSION "(\d+\.\d+)')
FALLBACK_HOST = "kate-editor.org"
DEFINITION_ENTRY = re.compile(r'<Definition name="([^"]+)" url="([^"]+)"')
INCLUDED_NAME = re.compile(r'context="[^"]*##([^"]+)"')
SAFE_FILE = re.compile(r"[A-Za-z0-9_.+-]+\.xml")
DEST = pathlib.Path(__file__).resolve().parent.parent / "tests" / "data" / "kde"


def get(url):
    with urllib.request.urlopen(url, timeout=60) as response:
        return response.read()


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


def fetch_definitions(commit, wanted):
    urls = definition_urls(commit)
    found, queue = {}, list(wanted)
    while queue:
        name = queue.pop()
        if name in found:
            continue
        if name not in urls:
            print(f"no definition named {name!r}, skipped", file=sys.stderr)
            found[name] = None
            continue
        file_name, text = fetch_definition(commit, urls[name])
        found[name] = (file_name, text)
        queue.extend(INCLUDED_NAME.findall(text.decode("utf-8")))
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


def main(commit, pairs):
    fetched = {name: fetch_input(commit, name) for name, _ in pairs}
    for name, parts in fetched.items():
        write(DEST / "input" / name, parts["input"])
        write(DEST / "reference" / (name + ".ref"), parts["reference"])
        if parts["syntax"]:
            write(DEST / "input" / (name + ".syntax"), parts["syntax"])
    for file_name, text in fetch_definitions(commit, [d for _, d in pairs]).values():
        write(DEST / "syntax" / file_name, text)
    write(DEST / "SOURCE", f"{commit}\n{datetime.date.today().isoformat()}\n".encode())


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    main(sys.argv[1], [tuple(arg.split(":", 1)) for arg in sys.argv[2:]])
