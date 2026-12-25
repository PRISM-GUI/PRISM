"""prism.Diagram: the read-only board of cards and links (vb.diagram)."""

import gc
import re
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


def test_a_diagram_can_show_what_uses_what():
    board, diagram, ids = calls()
    diagram.link(ids["main"], ids["parse"])
    diagram.link(ids["parse"], ids["main"])
    with prism.headless(board):
        diagram.set_dependencies(True)
        assert diagram.png(200)
        diagram.set_dependencies(False)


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


def tidied_positions(bogus_links):
    diagram = prism.Diagram()
    a, b = diagram.add(title="a"), diagram.add(title="b")
    if bogus_links:
        diagram.link(a, 999)
        diagram.link(999, b)
    diagram.tidy()

    class Board(prism.Model):
        def view(self, vb):
            vb.diagram(diagram)

    prism._settle(Board())
    return diagram.position(a), diagram.position(b)


def test_a_link_to_nowhere_makes_none_so_tidy_lays_the_cards_out_as_without_it():
    assert tidied_positions(True) == tidied_positions(False)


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


def test_connect_makes_one_id_per_link_and_links_between_lists_them():
    diagram = prism.Diagram()
    a, b = diagram.add(title="a"), diagram.add(title="b")
    first = diagram.connect(a, b, label="uses")
    second = diagram.connect(a, b, style="dashed", head="open_diamond", emphasis="muted")
    assert isinstance(first, int) and first != second
    assert diagram.links_between(a, b) == [first, second]
    assert diagram.links_between(b, a) == []
    assert diagram.links_between(a, 999) == []


def test_an_unknown_enum_string_raises_value_error_naming_the_allowed_ones():
    diagram = prism.Diagram()
    a, b = diagram.add(title="a"), diagram.add(title="b")
    with pytest.raises(ValueError, match="dashed"):
        diagram.connect(a, b, style="wavy")
    with pytest.raises(ValueError, match="open_diamond"):
        diagram.connect(a, b, head="spike")
    with pytest.raises(ValueError, match="flagged"):
        diagram.connect(a, b, emphasis="loud")
    with pytest.raises(ValueError, match="flagged"):
        diagram.add(title="c", emphasis="loud")
    with pytest.raises(ValueError, match="flagged"):
        diagram.set_card_emphasis(a, "loud")
    with pytest.raises(ValueError, match="flagged"):
        diagram.set_link_emphasis(1, "loud")
    with pytest.raises(ValueError, match="top_to_bottom"):
        diagram.set_direction("sideways")
    assert diagram.links_between(a, b) == []


def test_heads_of_messages_and_links_of_whole_groups():
    diagram = prism.Diagram()
    group = diagram.add_group("group")
    a, b = diagram.add(title="a", group=group), diagram.add(title="b", at=(400, 0))
    links = [
        diagram.connect(a, b, head="open"),
        diagram.connect(a, b, head="cross"),
        diagram.connect(a, b, both_ways=True),
        diagram.connect(a, b, from_group=group),
        diagram.connect(b, a, to_group=group),
    ]
    assert diagram.links_between(a, b) + diagram.links_between(b, a) == links
    assert diagram.png().startswith(b"\x89PNG")


def test_emphasis_setters_accept_unknown_ids():
    diagram = prism.Diagram()
    a = diagram.add(title="a", lines=["x: int", "y: str"], emphasis="flagged")
    diagram.set_card_emphasis(a, "muted")
    diagram.set_card_emphasis(999, "muted")
    diagram.set_link_emphasis(999, "flagged")
    assert diagram.cards() == [a]


def test_a_click_on_a_wire_reaches_on_link_click_and_selects_it():
    board, diagram, ids = calls()
    link = diagram.connect(ids["main"], ids["parse"], label="calls")
    got = []
    diagram.on_link_click(got.append)
    assert diagram.selected_link() is None
    prism._click_wire(board, 0)
    assert got == [link]
    assert diagram.selected_link() == link


def test_selected_card_follows_the_clicks_and_a_background_click_clears_it():
    board, diagram, ids = calls()
    link = diagram.connect(ids["main"], ids["parse"])
    assert diagram.selected_card() is None
    prism._click(board, "parse")
    assert diagram.selected_card() == ids["parse"]
    prism._click_wire(board, 0)
    assert diagram.selected_card() is None
    assert diagram.selected_link() == link
    prism._click(board, "parse")
    assert diagram.selected_link() is None
    prism._click_at(board, 300.0, 250.0)
    assert diagram.selected_card() is None
    assert diagram.selected_link() is None
    diagram.select(ids["main"])
    diagram.select(9999)
    assert diagram.selected_card() == ids["main"]


def test_a_link_click_callback_that_refers_to_its_diagram_does_not_leak_it():
    diagram = prism.Diagram()
    diagram.on_link_click(lambda link_id: diagram.clear())
    probe = weakref.ref(diagram)
    del diagram
    gc.collect()
    assert probe() is None


def test_groups_nest_and_direction_stacks_top_to_bottom():
    board, diagram, ids = calls()
    outer = diagram.add_group("app")
    inner = diagram.add_group("io", parent=outer)
    assert isinstance(outer, int) and outer != inner
    diagram.add(title="reader", group=inner, at=(20, 200))
    diagram.connect(ids["main"], ids["parse"])
    diagram.set_direction("top_to_bottom")
    diagram.tidy()
    prism._settle(board)
    pos = lambda name: diagram.position(ids[name])
    assert pos("main")[1] < pos("parse")[1]
    diagram.set_direction("left_to_right")
    diagram.tidy()
    prism._settle(board)
    assert pos("main")[0] < pos("parse")[0]


def _size_of_png(data):
    assert data.startswith(b"\x89PNG\r\n\x1a\n")
    return int.from_bytes(data[16:20], "big"), int.from_bytes(data[20:24], "big")


def _two_cards():
    diagram = prism.Diagram()
    diagram.connect(diagram.add(title="one"), diagram.add(title="two"), label="then")
    diagram.tidy()
    return diagram


def test_png_draws_the_whole_diagram_without_a_window():
    width, height = _size_of_png(_two_cards().png())
    assert height < width < 600  # side by side, cropped to them
    assert max(_size_of_png(_two_cards().png(max_side=200))) == 200
    with pytest.raises(ValueError):
        _two_cards().png(max_side=0)


def test_svg_is_the_diagram_as_it_stands_and_a_shape_has_a_name():
    diagram = prism.Diagram()
    start = diagram.add(title="start", shape="terminal")
    asked = diagram.add(title="ready?", shape="decision", at=(300, 0))
    diagram.connect(start, asked, label="then")
    svg = diagram.svg()
    assert svg.startswith("<svg ")
    assert all(f">{text}</text>" in svg for text in ("start", "ready?", "then"))
    assert diagram.svg(light=True) != svg
    with pytest.raises(ValueError):
        diagram.add(title="x", shape="star")


def test_svg_lays_the_cards_out_when_it_was_asked_and_no_window_did():
    diagram = prism.Diagram()
    names = ("one", "two", "three")
    first, second, third = (diagram.add(title=name) for name in names)
    diagram.connect(first, second)
    diagram.connect(first, third)
    diagram.tidy(pinned={third: 1})
    places = {re.search(rf'<text[^>]* x="([^"]+)" y="([^"]+)"[^>]*>{name}<', diagram.svg()).groups() for name in names}
    assert len(places) == 3


def test_png_works_while_an_app_runs_and_leaves_its_board_alone():
    board, shown, ids = calls()
    with prism.headless(board, timeout=10):
        before = shown.position(ids["run"])
        assert _size_of_png(_two_cards().png())[0] > 100
        assert shown.position(ids["run"]) == before


def test_a_sequence_diagram_draws_its_messages_notes_and_frames():
    diagram = prism.Diagram()
    diagram.set_sequence()
    user, app = diagram.add(title="User"), diagram.add(title="App")
    first = diagram.connect(user, app, label="a rather long question to ask")
    diagram.open_frame("loop")
    diagram.note("one\ntwo", app, side="right")
    diagram.connect(app, app, label="think")
    diagram.section("else")
    diagram.note("both", user, app)
    diagram.close_frame()
    diagram.tidy()
    assert first and diagram.png().startswith(b"\x89PNG")
    with pytest.raises(ValueError):
        diagram.note("?", user, side="under")

    class Board(prism.Model):
        def view(self, vb):
            vb.diagram(diagram)

    texts = prism._texts(Board())
    assert {"User", "loop", "one", "two", "think", "else", "both"} <= set(texts)


def test_a_group_has_its_own_direction_and_a_hidden_link_only_moves_cards():
    board, diagram, ids = calls()
    row = diagram.add_group("row", direction="left_to_right")
    a = diagram.add(title="a", group=row)
    b = diagram.add(title="b", group=row)
    diagram.connect(a, b)
    diagram.connect(ids["main"], ids["parse"], style="hidden", span=2)
    diagram.connect(ids["main"], ids["run"])
    diagram.set_direction("top_to_bottom")
    diagram.tidy()
    prism._settle(board)
    at = diagram.position
    assert at(a)[0] < at(b)[0] and at(a)[1] == at(b)[1]
    assert at(ids["parse"])[1] > at(ids["run"])[1] > at(ids["main"])[1]
    with pytest.raises(ValueError):
        diagram.add_group("x", direction="sideways")


def test_a_legend_names_only_the_colours_shown():
    board, diagram, ids = calls()
    diagram.connect(ids["main"], ids["run"])
    diagram.set_legend([("normal", "found"), ("flagged", "not found")])
    prism._settle(board)
    assert "found" in prism._texts(board) and "not found" not in prism._texts(board)
    assert ">found</text>" in diagram.svg()
    with pytest.raises(ValueError):
        diagram.set_legend([("loud", "x")])
