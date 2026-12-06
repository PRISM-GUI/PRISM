"""prism.Diagram: the read-only board of cards and links (vb.diagram)."""

import pytest

import prism


def calls():
    diagram = prism.Diagram()
    ids = {
        name: diagram.add(title=name, subtitle="mod.py:1", family="function", at=(x, 20))
        for name, x in (("main", 20), ("parse", 200), ("run", 340))
    }

    class Board(prism.Model):
        def view(self, vb):
            vb.diagram(diagram)

    return Board(), diagram, ids


def test_add_link_cards_round_trip():
    diagram = prism.Diagram()
    a = diagram.add(title="f")
    b = diagram.add(title="g", subtitle="m.py:3", family="class")
    diagram.link(a, b)
    diagram.link(a, b)
    diagram.link(a, 999)
    assert diagram.cards() == [a, b]
    assert isinstance(a, int) and a != b
    diagram.clear()
    assert diagram.cards() == []


def test_position_starts_at_at_and_an_unknown_id_raises():
    diagram = prism.Diagram()
    a = diagram.add(title="f", at=(30, 40))
    assert diagram.position(a) == (30.0, 40.0)
    with pytest.raises(IndexError):
        diagram.position(12345)


def test_tidy_with_a_pinned_card_puts_its_caller_on_the_left():
    board, diagram, ids = calls()
    diagram.link(ids["run"], ids["main"])
    diagram.link(ids["main"], ids["parse"])
    diagram.tidy(pinned={ids["main"]: 0})
    prism._settle(board)
    x = lambda name: diagram.position(ids[name])[0]
    assert x("run") < x("main") < x("parse")


def test_a_click_calls_on_click_and_a_double_click_on_activate():
    board, diagram, ids = calls()
    clicked, activated = [], []
    diagram.on_click(clicked.append)
    diagram.on_activate(activated.append)
    prism._click(board, "parse")
    assert clicked == [ids["parse"]]
    prism._click(board, "main", clicks=2)
    assert activated == [ids["main"]]


def test_a_callback_that_raises_is_reported_and_does_not_crash():
    board, diagram, ids = calls()
    seen = []

    def boom(card_id):
        raise RuntimeError("nope")

    diagram.on_click(boom)
    prism.on_error(seen.append)
    try:
        prism._click(board, "run")
    finally:
        prism.on_error(None)
    assert [str(e) for e in seen] == ["nope"]


def test_fit_is_accepted():
    diagram = prism.Diagram()
    diagram.add(title="f")
    diagram.fit()
