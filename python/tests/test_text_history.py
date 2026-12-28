"""A one-line field that remembers what was entered: handle.keep_history()."""

import prism


class Prompt(prism.Model):
    """A command line: what is taken goes into a list, and the line is emptied for the next one."""

    line = prism.text_field("")
    taken = prism.list_field([])

    def __init__(self, entries=()):
        super().__init__()
        self.line.on_submit(self.take)
        self.history = self.line.keep_history(list(entries))

    def take(self, text):
        if text:
            self.taken.push(text)
            self.line.value = ""

    def view(self, vb):
        vb.vstack(lambda: (vb.widget(self.line), vb.list(self.taken)))


def test_enter_remembers_the_line_though_the_field_empties_after_it():
    m = Prompt()
    with prism.headless(m, timeout=10) as app:
        m.line.focus()
        app.type_text("ls -l")
        app.press_keys("Enter")
        app.wait_until(lambda: m.taken.to_list() == ["ls -l"], timeout=5)
        app.wait_until(lambda: m.line.value == "", timeout=5)
        app.press_keys("Up")
        assert m.line.value == "ls -l"


def test_up_walks_the_lines_from_before_and_down_comes_back_to_the_draft():
    m = Prompt(["one", "two"])
    with prism.headless(m, timeout=10) as app:
        m.line.focus()
        app.type_text("draft")
        app.press_keys("Up")
        assert m.line.value == "two"
        app.press_keys("Up")
        assert m.line.value == "one"
        app.press_keys("Down")
        assert m.line.value == "two"
        app.press_keys("Down")
        assert m.line.value == "draft"


def test_the_connection_it_returns_ends_the_walking():
    m = Prompt(["one"])
    with prism.headless(m, timeout=10) as app:
        m.line.focus()
        app.type_text("typed")
        m.history.disconnect()
        app.press_keys("Up")
        assert m.line.value == "typed"


def test_the_same_line_twice_in_a_row_is_remembered_once():
    m = Prompt()
    with prism.headless(m, timeout=10) as app:
        m.line.focus()
        for _ in range(2):
            app.type_text("make")
            app.press_keys("Enter")
            app.wait_until(lambda: m.line.value == "", timeout=5)
        app.press_keys("Up")
        assert m.line.value == "make"
        app.press_keys("Down")
        assert m.line.value == ""  # one entry and then the draft: the same line was kept once
