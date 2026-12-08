import pytest

import prism
from prism import Model


def test_fuzzy_rank_puts_the_word_start_match_first():
    ranked = prism.fuzzy_rank(["glow", "get_widget", "button"], "gw")
    assert ranked[0] == ("get_widget", [0, 4])
    assert [c for c, _ in ranked] == ["get_widget", "glow"]


def test_fuzzy_rank_positions_are_code_points():
    assert prism.fuzzy_rank(["é_w"], "w") == [("é_w", [2])]


def test_fuzzy_rank_non_ascii_query_gives_one_position_per_letter():
    assert prism.fuzzy_rank(["é_w"], "é") == [("é_w", [0])]
    assert prism.fuzzy_rank(["é_w"], "éw") == [("é_w", [0, 2])]


def test_fuzzy_rank_key_and_limit():
    class Item:
        def __init__(self, name):
            self.name = name

    items = [Item("alpha"), Item("beta"), Item("alphabet")]
    ranked = prism.fuzzy_rank(items, "alp", key=lambda i: i.name)
    assert [i.name for i, _ in ranked] == ["alpha", "alphabet"]
    assert len(prism.fuzzy_rank(items, "a", key=lambda i: i.name, limit=2)) == 2


def test_fuzzy_rank_empty_query_keeps_the_order():
    assert prism.fuzzy_rank(["b", "a"], "") == [("b", []), ("a", [])]


def test_fuzzy_rank_ties_prefer_shorter_then_given_order():
    ranked = prism.fuzzy_rank(["abcd", "abc", "abc"], "ab")
    assert [c for c, _ in ranked] == ["abc", "abc", "abcd"]


def test_fuzzy_rank_ranks_a_name_with_a_lone_surrogate():
    name = "caf\udce9.txt"
    assert prism.fuzzy_rank([name, "other"], "caf") == [(name, [0, 1, 2])]
    assert prism.fuzzy_rank([name], "\udce9.t") == [(name, [3, 4, 5])]


def make_model(**kw):
    class M(Model):
        doc = prism.document()

        def view(self, vb):
            vb.log_view(self.doc, rows=5, **kw)

    return M()


def selected(m):
    return m.doc.selection


def test_find_all_fuzzy_forgives_a_typo():
    m = make_model()
    m.doc.append(["call function here", "nothing"])
    assert m.doc.find_all("funcion", fuzzy=True) == [(5, 13)]
    assert m.doc.find_all("funcion") == []


def test_open_find_selects_the_first_match_and_find_step_walks():
    m = make_model()
    m.doc.append(["a b", "b c b"])
    with prism.headless(m) as app:
        m.doc.open_find("b")
        app.wait_until(lambda: m.doc.selection == ((0, 2), (0, 3)), timeout=5)
        m.doc.find_step(1)
        app.wait_until(lambda: m.doc.selection == ((1, 0), (1, 1)), timeout=5)
        m.doc.find_step(-1)
        app.wait_until(lambda: m.doc.selection == ((0, 2), (0, 3)), timeout=5)


def test_find_step_opens_the_bar_with_the_last_query():
    class M(Model):
        doc = prism.document("x y\ny y")

        def view(self, vb):
            vb.code_editor(self.doc, rows=5)

    m = M()
    with prism.headless(m) as app:
        m.doc.open_find("y")
        app.wait_until(lambda: m.doc.selection == ((0, 2), (0, 3)), timeout=5)
        prism._inject_input(["Escape"], "")
        prism._inject_input([], "z")   # a bar still open would take the letter as its query
        app.wait_until(lambda: m.doc.text == "x z\ny y", timeout=5)
        m.doc.find_step(1)
        app.wait_until(lambda: m.doc.selection == ((1, 0), (1, 1)), timeout=5)


def test_open_find_gives_the_editor_the_keyboard():
    class M(Model):
        other = prism.document()
        doc = prism.document()

        def view(self, vb):
            vb.log_view(self.other, rows=3)
            vb.log_view(self.doc, rows=3)

    m = M()
    m.doc.append(["ab", "b"])
    with prism.headless(m) as app:
        m.doc.open_find("a")
        app.wait_until(lambda: m.doc.selection == ((0, 0), (0, 1)), timeout=5)
        prism._inject_input([], "b")   # replaces the selected query
        app.wait_until(lambda: m.doc.selection == ((0, 1), (0, 2)), timeout=5)


def test_log_view_fuzzy_starts_the_toggle_on():
    m = make_model(fuzzy=True)
    m.doc.append(["get_widget"])
    with prism.headless(m) as app:
        m.doc.open_find("widgat")
        app.wait_until(lambda: m.doc.selection == ((0, 4), (0, 10)), timeout=5)


def test_log_view_without_fuzzy_finds_nothing_for_a_typo():
    m = make_model()
    m.doc.append(["get_widget"])
    with prism.headless(m) as app:
        m.doc.open_find("widgat")
        m.doc.find_step(1)
        with pytest.raises(TimeoutError):
            app.wait_until(lambda: m.doc.selection != ((0, 0), (0, 0)), timeout=0.3)


def test_fuzzy_with_a_preview_is_refused(capfd):
    class M(Model):
        doc = prism.document()

        def view(self, vb):
            vb.code_editor(self.doc, preview=lambda p: None, fuzzy=True)

    prism._texts(M())
    assert "fuzzy cannot be combined with preview" in capfd.readouterr().err


def test_close_find_closes_the_bar_of_a_shown_editor():
    class M(Model):
        doc = prism.document("x y\ny y")

        def view(self, vb):
            vb.code_editor(self.doc, rows=5)

    m = M()
    with prism.headless(m) as app:
        m.doc.open_find("y")
        app.wait_until(lambda: m.doc.selection == ((0, 2), (0, 3)), timeout=5)
        m.doc.close_find()
        prism._inject_input([], "z")   # a bar still open would take the letter as its query
        app.wait_until(lambda: m.doc.text == "x z\ny y", timeout=5)
