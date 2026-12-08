import pytest

import prism


def test_template_dir_holds_both_kinds():
    d = prism.project_template_dir()
    assert (d / "copier.yml").is_file()
    assert (d / "templates/cpp_app").is_dir()
    assert (d / "templates/python_app").is_dir()


def test_jinja_names_survive():
    d = prism.project_template_dir() / "templates/cpp_app"
    assert any("{{" in p.name or "{%" in p.name for p in d.rglob("*"))


def test_hidden_files_survive():
    d = prism.project_template_dir() / "templates"
    assert (d / "cpp_app/.gitignore").is_file()
    assert (d / "python_app/.gitignore").is_file()


def test_renders_offline(tmp_path):
    copier = pytest.importorskip("copier")
    d = prism.project_template_dir()
    copier.run_copy(str(d), str(tmp_path), data={"kind": "python_app", "project_name": "X"}, defaults=True)
    assert (tmp_path / "pyproject.toml").is_file()
