"""prism.Chooser: a popup to choose one thing by typing a part of its name."""

import gc
import weakref

import pytest

import prism


class Board(prism.Model):
    """A window holding the chooser the test made, for as long as it shows it."""

    def __init__(self, chooser):
        super().__init__()
        self.chooser = chooser

    def view(self, vb):
        vb.chooser(self.chooser)


def opened(rows, title="What to do"):
    chooser = prism.Chooser()
    board = Board(chooser)
    chooser.open(rows, title=title)
    return board, chooser


def commands(taken):
    return [
        ("Rebuild", lambda: taken.append("Rebuild")),
        ("Run tests", lambda: taken.append("Run tests")),
        ("Open", lambda: taken.append("Open")),
    ]


def test_the_rows_and_what_is_asked_show():
    board, chooser = opened(commands([]))
    assert chooser.is_open
    assert {"What to do", "Rebuild", "Run tests", "Open"} <= set(prism._texts(board))


def test_a_chooser_nobody_opened_is_closed():
    assert not prism.Chooser().is_open


def test_typing_narrows_the_rows_and_enter_takes_the_best_one():
    taken = []
    chooser = prism.Chooser()
    with prism.headless(Board(chooser), timeout=10) as app:
        chooser.open(commands(taken))
        app.wait_until(lambda: chooser.is_open, timeout=5)
        app.type_text("rt")
        app.press_keys("Enter")
        app.wait_until(lambda: taken == ["Run tests"], timeout=5)
        assert not chooser.is_open


def test_an_arrow_then_enter_takes_the_row_it_chose():
    taken = []
    chooser = prism.Chooser()
    with prism.headless(Board(chooser), timeout=10) as app:
        chooser.open(commands(taken))
        app.wait_until(lambda: chooser.is_open, timeout=5)
        app.press_keys("Down")
        app.press_keys("Enter")
        app.wait_until(lambda: taken == ["Run tests"], timeout=5)


def test_escape_takes_none_and_closes_it():
    taken = []
    chooser = prism.Chooser()
    with prism.headless(Board(chooser), timeout=10) as app:
        chooser.open(commands(taken))
        app.wait_until(lambda: chooser.is_open, timeout=5)
        app.press_keys("Escape")
        app.wait_until(lambda: not chooser.is_open, timeout=5)
    assert taken == []


def test_a_function_gives_the_rows_of_each_text_typed():
    typed = []

    def find(text):
        typed.append(text)
        return [(f"new {text}", lambda: None)]

    chooser = prism.Chooser()
    with prism.headless(Board(chooser), timeout=10) as app:
        chooser.open(find)
        app.wait_until(lambda: chooser.is_open, timeout=5)
        app.type_text("app")
        app.wait_until(lambda: typed[-1] == "app", timeout=5)
        assert typed[0] == ""  # the first rows are those of nothing typed
        app.press_keys("Enter")
        app.wait_until(lambda: not chooser.is_open, timeout=5)


def test_a_row_may_ask_the_next_question():
    taken = []
    chooser = prism.Chooser()

    def where():
        chooser.open([("in src", lambda: taken.append("in src")), ("in tests", lambda: taken.append("in tests"))])

    with prism.headless(Board(chooser), timeout=10) as app:
        chooser.open([("new file", where)])
        app.wait_until(lambda: chooser.is_open, timeout=5)
        app.press_keys("Enter")
        app.wait_until(lambda: chooser.is_open, timeout=5)
        app.press_keys("Down")
        app.press_keys("Enter")
        app.wait_until(lambda: taken == ["in tests"], timeout=5)


def test_a_row_of_another_shape_is_refused():
    _, chooser = opened([])
    with pytest.raises(TypeError, match="text, fn"):
        chooser.open([("Build",)])
    with pytest.raises(TypeError, match="function to run"):
        chooser.open([("Build", "not a function")])


class Listener:
    def take(self):
        pass


def test_the_row_callables_are_let_go_when_it_closes():
    _, chooser = opened([])
    listener = Listener()
    probe = weakref.ref(listener)
    chooser.open([("Build", listener.take)])
    del listener
    gc.collect()
    assert probe() is not None  # the chooser keeps what it shows
    chooser.close()
    gc.collect()
    assert probe() is None


def test_the_row_callables_are_let_go_once_one_is_taken():
    listener, chooser = Listener(), prism.Chooser()
    probe = weakref.ref(listener)
    with prism.headless(Board(chooser), timeout=10) as app:
        chooser.open([("Build", listener.take)])
        del listener
        app.wait_until(lambda: chooser.is_open, timeout=5)
        app.press_keys("Escape")
        app.wait_until(lambda: not chooser.is_open, timeout=5)
        gc.collect()
        assert probe() is None


class Dropped(prism.Model):
    """Its view makes the chooser, and nobody else keeps it."""

    def view(self, vb):
        chooser = prism.Chooser()
        chooser.open([("Build", lambda: None)])
        vb.chooser(chooser)


def test_a_chooser_nobody_keeps_lives_as_long_as_its_view():
    board = Dropped()
    with prism.headless(board, timeout=10) as app:
        gc.collect()
        app.type_text("b")
        app.press_keys("Enter")
    assert "Build" in prism._texts(Dropped())


def test_the_rows_before_are_let_go_when_it_opens_again():
    _, chooser = opened([])
    listener = Listener()
    probe = weakref.ref(listener)
    chooser.open([("Build", listener.take)])
    chooser.open([("Open", lambda: None)])
    del listener
    gc.collect()
    assert probe() is None


class Asking(prism.Model):
    """The usual shape: the rows are methods of the model that shows the chooser."""

    def __init__(self):
        super().__init__()
        self.chooser = prism.Chooser()

    def view(self, vb):
        vb.chooser(self.chooser)

    def ask(self, how):
        self.chooser.open(how)

    def rows(self, typed=""):
        return [("Build", self.rows)]


@pytest.mark.parametrize("by_function", [True, False])
def test_a_model_and_the_chooser_it_left_open_are_let_go(by_function):
    board = Asking()
    board.ask(board.rows if by_function else board.rows())
    probe = weakref.ref(board)
    del board
    gc.collect()
    assert probe() is None


def test_what_a_view_still_shows_is_kept():
    """Nobody but the rows keeps the listener, which keeps the chooser: a cycle, and one the window needs."""
    taken, shown = [], []

    class Listener:
        def take(self):
            taken.append("Build")

    class Shows(prism.Model):
        def view(self, vb):
            listener = Listener()
            shown.append(weakref.ref(listener))
            listener.chooser = prism.Chooser()
            listener.chooser.open([("Build", listener.take)])
            vb.chooser(listener.chooser)

    with prism.headless(Shows(), timeout=10) as app:
        app.wait_until(lambda: shown, timeout=5)
        gc.collect()
        app.press_keys("Enter")
        app.wait_until(lambda: taken == ["Build"], timeout=5)
