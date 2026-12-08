from __future__ import annotations

import os
import re
import subprocess
import sys
from pathlib import Path

import pytest
from copier import run_copy

ROOT = Path(__file__).resolve().parents[3]

DESKTOP_FILES = (
    "meson.build",
    "subprojects/prism.wrap",
    "src/model.hpp",
    "src/main.cpp",
    "tests/test_model.cpp",
    "tests/meson.build",
    "README.md",
    "LICENSE",
    ".gitignore",
    ".github/workflows/ci.yml",
    ".copier-answers.yml",
)

IDENTIFIER = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")

BOARD_FILES = (
    "boards/korvo1/CMakeLists.txt",
    "boards/korvo1/main/CMakeLists.txt",
    "boards/korvo1/main/main.cpp",
    "boards/korvo1/sdkconfig.defaults",
    "scripts/build.sh",
    "scripts/flash.sh",
    ".gitmodules",
)


def render(dst: Path, **data: object) -> Path:
    run_copy(str(ROOT), str(dst), data=data, defaults=True, vcs_ref="HEAD", quiet=True)
    return dst


def identifiers(out: Path) -> tuple[str, str]:
    meson = (out / "meson.build").read_text()
    model = (out / "src/model.hpp").read_text()
    return (
        re.search(r"project\('([^']+)'", meson).group(1),
        re.search(r"struct (\w+)Model", model).group(1),
    )


def test_defaults_render(tmp_path: Path) -> None:
    out = render(tmp_path / "demo")

    for name in DESKTOP_FILES:
        assert (out / name).is_file(), name

    wrap = (out / "subprojects/prism.wrap").read_text()
    assert "url = https://github.com/PRISM-GUI/PRISM.git" in wrap
    assert "depth = 1" in wrap

    meson = (out / "meson.build").read_text()
    for option in ("examples=disabled", "tests=disabled", "benchmarks=disabled"):
        assert option in meson


def test_slug_from_awkward_name(tmp_path: Path) -> None:
    slug, model_class = identifiers(
        render(tmp_path / "awkward", project_name="2D Plotter")
    )

    assert IDENTIFIER.fullmatch(slug), slug
    assert not slug[0].isdigit(), slug
    assert IDENTIFIER.fullmatch(model_class), model_class


def test_manual_reflection_has_view(tmp_path: Path) -> None:
    out = render(tmp_path / "manual", reflection="manual")

    assert "void view(app::ViewBuilder& vb)" in (out / "src/model.hpp").read_text()


def test_no_license_no_ci(tmp_path: Path) -> None:
    out = render(tmp_path / "bare", license="none", github_ci=False)

    assert not (out / "LICENSE").exists()
    assert not (out / ".github").exists()


def test_esp32_target_renders(tmp_path: Path) -> None:
    out = render(
        tmp_path / "board",
        targets=["desktop", "esp32_korvo1"],
        project_name="Board Demo",
    )

    for name in BOARD_FILES:
        assert (out / name).is_file(), name

    gitmodules = (out / ".gitmodules").read_text()
    assert "path = subprojects/prism-esp32" in gitmodules
    assert "url = https://github.com/PRISM-GUI/prism-esp32.git" in gitmodules

    assert "project(board_demo)" in (out / "boards/korvo1/CMakeLists.txt").read_text()

    main = (out / "boards/korvo1/main/main.cpp").read_text()
    assert "prism/platform/frame_app.hpp" in main
    assert "BoardDemoModel" in main

    sdkconfig = (out / "boards/korvo1/sdkconfig.defaults").read_text()
    assert 'CONFIG_IDF_TARGET="esp32s31"' in sdkconfig


def test_desktop_only_has_no_board(tmp_path: Path) -> None:
    out = render(tmp_path / "plain")

    assert not (out / "boards").exists()
    assert not (out / ".gitmodules").exists()
    assert not (out / "scripts").exists()


def test_cpp_app_renders_from_kind(tmp_path: Path) -> None:
    out = render(tmp_path / "demo", kind="cpp_app", project_name="Demo")

    assert (out / "meson.build").is_file()
    assert (out / "src/main.cpp").is_file()


def test_prism_ref_pins_the_wrap(tmp_path: Path) -> None:
    out = render(tmp_path / "demo", kind="cpp_app", prism_ref="v0.1.9")

    assert "revision = v0.1.9" in (out / "subprojects/prism.wrap").read_text()


def test_cpp_questions_hidden_for_python(tmp_path: Path) -> None:
    import yaml

    questions = yaml.safe_load((ROOT / "copier.yml").read_text())
    assert "cpp_app" in questions["targets"]["when"]
    assert "cpp_app" in questions["reflection"]["when"]

    out = render(tmp_path / "py", kind="python_app")
    answers = yaml.safe_load((out / ".copier-answers.yml").read_text())

    assert answers["kind"] == "python_app"
    assert "targets" not in answers
    assert "reflection" not in answers


def test_python_app_renders(tmp_path: Path) -> None:
    out = render(
        tmp_path / "py",
        kind="python_app",
        project_name="My Tool",
        prism_ref="v0.1.9",
    )

    for name in ("pyproject.toml", "src/my_tool/app.py", "tests/test_app.py"):
        assert (out / name).is_file(), name
    assert not (out / "meson.build").exists()
    assert '"prism-gui>=0.1.9"' in (out / "pyproject.toml").read_text()


def test_python_app_without_tag_depends_on_any_prism(tmp_path: Path) -> None:
    out = render(tmp_path / "py", kind="python_app", prism_ref="main")

    pyproject = (out / "pyproject.toml").read_text()
    assert '"prism-gui"' in pyproject
    assert "prism-gui>=" not in pyproject


def test_python_app_test_passes(tmp_path: Path) -> None:
    pytest.importorskip("prism")
    out = render(tmp_path / "py", kind="python_app", project_name="My Tool")

    result = subprocess.run(
        [sys.executable, "-m", "pytest", "-q", "-p", "no:cacheprovider", "tests"],
        cwd=out,
        env={**os.environ, "PYTHONPATH": os.pathsep.join([str(out / "src"), os.environ.get("PYTHONPATH", "")])},
        capture_output=True,
        text=True,
    )
    assert result.returncode == 0, result.stdout + result.stderr


def test_python_app_pyproject_is_valid_toml_for_awkward_text(tmp_path: Path) -> None:
    import tomllib

    author = 'Jane "JD" O\'Brien'
    description = "a \\ tool"
    out = render(tmp_path / "py", kind="python_app", author=author, description=description)

    project = tomllib.loads((out / "pyproject.toml").read_text())["project"]
    assert project["authors"] == [{"name": author}]
    assert project["description"] == description


def test_python_app_requires_python_matches_prism(tmp_path: Path) -> None:
    import tomllib

    prism_floor = tomllib.loads((ROOT / "pyproject.toml").read_text())["project"]["requires-python"]
    out = render(tmp_path / "py", kind="python_app")

    project = tomllib.loads((out / "pyproject.toml").read_text())["project"]
    assert project["requires-python"] == prism_floor


def test_python_app_title_survives_quotes(tmp_path: Path) -> None:
    import ast

    name = 'Bob\'s "App"'
    out = render(tmp_path / "py", kind="python_app", project_name=name, project_slug="bobs_app")

    tree = ast.parse((out / "src/bobs_app/app.py").read_text())
    titles = [
        kw.value.value
        for node in ast.walk(tree)
        if isinstance(node, ast.Call)
        for kw in node.keywords
        if kw.arg == "title"
    ]
    assert titles == [name]
