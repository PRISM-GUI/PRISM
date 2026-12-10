"""prism.Diagram: the read-only board of cards and links (vb.diagram)."""

import gc
import weakref

import pytest

import prism


def calls():
    diagram = prism.Diagram()
    ids = {
        name: diagram.add(
            title=name, subtitle="mod.py:1", family="function", at=(x, 20)
        )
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
    diagram.link(999, a)
    assert diagram.cards() == [a, b]
    assert isinstance(a, int) and a != b
    diagram.clear()
    assert diagram.cards() == []


def test_a_link_carries_a_weight_that_replaces_on_relink_and_clamps_at_one():
    diagram = prism.Diagram()
    a = diagram.add(title="f")
    b = diagram.add(title="g")
    assert diagram.weight(a, b) == 0  # not linked
    diagram.link(a, b)
    assert diagram.weight(a, b) == 1  # the default
    diagram.link(a, b, weight=3)
    assert diagram.weight(a, b) == 3  # relinking replaces, still one link
    diagram.link(a, b, weight=0)
    assert diagram.weight(a, b) == 1  # under 1 is stored as 1
    assert diagram.weight(b, a) == 0  # the other way round is not linked


def test_a_card_tooltip_shows_when_the_pointer_rests_on_it():
    diagram = prism.Diagram()
    diagram.add(title="f", tooltip="F TIP", at=(20, 20))
    diagram.add(title="g", at=(300, 20))  # no tooltip

    class Board(prism.Model):
        def view(self, vb):
            vb.diagram(diagram)

    board = Board()
    assert prism._hover_tooltip(board, "f", "F TIP")
    assert not prism._hover_tooltip(
        board, "g", "F TIP"
    )  # a card without one shows none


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


def view_that_drops_its_diagram(clicked):
    class Board(prism.Model):
        def view(self, vb):
            d = prism.Diagram()
            d.add(title="main", at=(20, 20))
            d.on_click(clicked.append)
            vb.diagram(d)

    return Board()


def test_callbacks_outlive_the_python_handle():
    clicked = []
    prism._click(view_that_drops_its_diagram(clicked), "main")
    assert len(clicked) == 1


def test_the_diagram_and_its_callbacks_are_freed_with_the_board():
    class Board(prism.Model):
        def view(self, vb):
            d = prism.Diagram()
            d.add(title="main", at=(20, 20))
            d.on_click(self.callback)
            vb.diagram(d)

    board = Board()
    board.callback = lambda card_id: None
    probe = weakref.ref(board.callback)
    prism._click(board, "main")
    del board.callback
    gc.collect()
    assert probe() is None


def test_a_callback_that_refers_to_its_diagram_does_not_leak_it():
    diagram = prism.Diagram()
    diagram.add(title="main")
    diagram.on_click(lambda card_id: diagram.clear())
    probe = weakref.ref(diagram)
    del diagram
    gc.collect()
    assert probe() is None


def test_a_graph_can_be_rebuilt_from_inside_on_activate():
    diagram = prism.Diagram()
    diagram.add(title="old", at=(20, 20))
    clicked = []

    def rebuild(card_id):
        diagram.clear()
        fresh = diagram.add(title="fresh", at=(20, 20))
        diagram.link(fresh, fresh)
        diagram.tidy()
        diagram.on_click(clicked.append)
        diagram.on_activate(lambda c: None)

    diagram.on_activate(rebuild)

    class Board(prism.Model):
        def view(self, vb):
            vb.diagram(diagram)

    board = Board()
    prism._click(board, "old", clicks=2)
    assert len(diagram.cards()) == 1
    prism._click(board, "fresh")
    assert clicked == diagram.cards()


def test_unlinked_cards_share_a_column_so_a_link_to_nowhere_made_none():
    diagram = prism.Diagram()
    a, b = diagram.add(title="a"), diagram.add(title="b")
    diagram.link(a, 999)
    diagram.link(999, b)
    diagram.tidy()

    class Board(prism.Model):
        def view(self, vb):
            vb.diagram(diagram)

    prism._settle(Board())
    assert diagram.position(a)[0] == diagram.position(b)[0]


def family_label_colour(family):
    diagram = prism.Diagram()
    diagram.add(title="card", family=family, at=(20, 20))

    class Board(prism.Model):
        def view(self, vb):
            vb.diagram(diagram)

    return dict(prism._text_colors(Board()))[family.upper()]


def test_a_registered_family_colours_its_cards_and_others_keep_the_default():
    before = family_label_colour("zz_plain")
    prism.set_family_color("zz_red", "#ff0000", "#aa0000")
    r, g, b, _ = family_label_colour("zz_red")
    assert r > g + 40 and r > b + 40
    assert family_label_colour("zz_plain") == before


def test_set_family_color_takes_one_colour_for_both_looks_and_rejects_a_malformed_one():
    prism.set_family_color("zz_blue", "#0000ff")
    r, g, b, _ = family_label_colour("zz_blue")
    assert b > r + 40
    with pytest.raises(ValueError):
        prism.set_family_color("zz_bad", "red")
