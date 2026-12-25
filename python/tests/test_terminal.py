import sys
import threading
import time

import pytest

import prism

pytestmark = pytest.mark.skipif(not prism.has_terminal, reason="built without prism-terminal")
WINDOWS = sys.platform == "win32"
ANSWERS = (
    ["cmd", "/d", "/v:on", "/c", "cd & echo !WHO!& set /p x=& echo got !x!& exit 3"]
    if WINDOWS
    else ["sh", "-c", "pwd; echo $WHO; read x; echo got $x; exit 3"]
)
PRINTS_FOREVER = ["cmd", "/d", "/c", "for /l %i in (1,0,2) do @echo yes"] if WINDOWS else ["yes"]


class Shell(prism.Model):
    term = prism.terminal(scrollback=100)

    def view(self, vb):
        vb.terminal(self.term)


def soon(holds):
    end = time.monotonic() + 10
    while time.monotonic() < end:
        if holds():
            return True
        time.sleep(0.01)
    return holds()


def test_what_is_fed_is_its_text_without_an_app():
    m = Shell()
    titles = []
    m.term.on_title(titles.append)
    m.term.feed(b"\x1b[31mred\x1b[0m and more\r\n\x1b]0;a title\x07")
    assert m.term.text == "red and more"
    assert m.term.title == "a title" and titles == ["a title"]
    m.term.clear()
    assert m.term.text == ""


def test_the_program_is_answered_and_told_what_is_sent():
    m = Shell()
    sent = []
    m.term.on_input(sent.append)
    m.term.feed(b"\x1b[6n")
    m.term.send(b"ls\r")
    m.term.paste("a\nb")
    assert sent == [b"\x1b[1;1R", b"ls\r", b"a\rb"]


def test_while_the_find_bar_is_open_the_keys_are_its_own():
    m = Shell()
    sent = []
    m.term.on_input(sent.append)
    prism._prism_ext._press_keys(m, ["Tab", "Ctrl+Shift+F", "Ctrl+C", "Enter"])
    assert sent == []
    prism._prism_ext._press_keys(m, ["Tab", "Escape", "Ctrl+C"])
    assert sent == [b"\x03"]


def test_the_status_a_program_reports():
    m = Shell()
    said = []
    m.term.on_status(lambda *a: said.append(a))
    m.term.feed(b"\x1b]7501;state=blocked:msg=b2s=\x07")
    assert said == [("blocked", "", "ok")]


def test_a_shortcut_it_does_not_know_is_refused():
    with pytest.raises(ValueError, match="app_keys"):
        Shell().new_terminal(app_keys=["Ctrl+Nothing"])


def test_run_says_why_it_cannot():
    with pytest.raises(FileNotFoundError, match="no-such-program"):
        Shell().term.run(["no-such-program"])


@pytest.mark.parametrize("name", ["plain", "\u00e9t\u00e9"])
def test_a_program_runs_in_a_running_app(tmp_path, name):
    folder = tmp_path / name
    folder.mkdir()
    m = Shell()
    ended, done = [], threading.Event()
    m.term.on_exit(lambda code: (ended.append(code), done.set()))
    seen = {}

    def drive():
        try:
            m.term.run(ANSWERS, cwd=str(folder), env={"WHO": "its-me"})
            assert soon(lambda: "its-me" in m.term.text)
            seen["running"] = m.term.running
            m.term.send(b"hello\r")
            assert done.wait(10)
            seen["text"], seen["after"] = m.term.text, m.term.running
            m.term.run(PRINTS_FOREVER)   # still printing when the app ends
        finally:
            prism.quit()

    driver = threading.Thread(target=drive)
    with prism.headless(m):
        driver.start()
        driver.join(30)
    assert ended == [3]
    assert seen["running"] and not seen["after"]
    assert "got hello" in seen["text"] and name in seen["text"].replace("\n", "")


@pytest.mark.skipif(not WINDOWS, reason="batch files are Windows'")
def test_a_batch_file_runs_and_its_arguments_start_nothing(tmp_path):
    (tmp_path / "say.cmd").write_bytes(b"@echo said>said\r\n")
    m = Shell()
    m.term.run([str(tmp_path / "say.cmd"), '"&echo x>other'], cwd=str(tmp_path))
    assert soon(lambda: not m.term.running)
    assert (tmp_path / "said").exists() and not (tmp_path / "other").exists()


@pytest.mark.skipif(WINDOWS, reason="a shell's trap; tests/test_pty_windows.cpp does it there")
def test_a_forgotten_terminal_ends_its_program(tmp_path):
    m = Shell()
    m.term.run(["sh", "-c", f"trap 'echo x > {tmp_path}/gone; exit' HUP; while :; do sleep 0.05; done"])
    time.sleep(0.3)
    del m
    import gc
    gc.collect()
    assert soon((tmp_path / "gone").exists)


def test_the_apps_keys_can_change_while_it_is_open():
    shell = Shell()
    shell.term.set_app_keys(["Ctrl+Shift+N"])
    with pytest.raises(ValueError, match="app_keys"):
        shell.term.set_app_keys(["Ctrl+Nothing"])
