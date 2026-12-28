import threading

import pytest

import prism
from prism import Model


class Code(Model):
    doc = prism.document("a = 1\nb = 2\nc = 3")

    def view(self, vb):
        vb.code_editor(self.doc, "python", rows=5)


def test_edit_lines_edits_what_is_selected():
    m = Code()
    with prism.headless(m) as app:
        m.doc.set_caret(1, 0)
        app.wait_until(lambda: m.doc.caret == (1, 0), timeout=5)
        m.doc.edit_lines("comment")
        app.wait_until(lambda: m.doc.text == "a = 1\n# b = 2\nc = 3", timeout=5)
        m.doc.edit_lines("comment")
        m.doc.set_indent(2)
        m.doc.edit_lines("indent")
        app.wait_until(lambda: m.doc.text == "a = 1\n  b = 2\nc = 3", timeout=5)


def test_wrong_words_and_widths_are_refused():
    m = Code()
    with pytest.raises(ValueError, match="move_up"):
        m.doc.edit_lines("sideways")
    with pytest.raises(ValueError, match="16"):
        m.doc.set_indent(0)


def test_a_document_says_whether_brackets_are_closed():
    m = Code()
    with prism.headless(m) as app:
        m.doc.focus()
        m.doc.set_caret(2, 5)
        app.wait_until(lambda: m.doc.caret == (2, 5), timeout=5)
        app.type_text("(")
        app.wait_until(lambda: m.doc.text.endswith("c = 3()"), timeout=5)
        m.doc.set_close_pairs(False)
        app.type_text("[")
        app.wait_until(lambda: m.doc.text.endswith("c = 3([)"), timeout=5)


class Two(Model):
    query = prism.text_field("")
    second = prism.field(False)
    a = prism.document("a")
    b = prism.document("b")

    def view(self, vb):
        vb.vstack(
            lambda: (
                vb.widget(self.query),
                vb.code_editor(self.a, "python", rows=5),
                vb.visible_if(self.second, lambda: vb.code_editor(self.b, "python", rows=5)),
            )
        )


def test_focus_gives_the_keyboard_to_the_editor_even_one_shown_just_now():
    m = Two()
    with prism.headless(m) as app:
        m.query.focus()
        app.type_text("q")
        app.wait_until(lambda: m.query.value == "q", timeout=5)
        m.a.focus()
        app.type_text("1")
        app.wait_until(lambda: "1" in m.a.text, timeout=5)
        m.second.value = True
        m.b.focus()
        app.type_text("2")
        app.wait_until(lambda: "2" in m.b.text, timeout=5)
        assert m.query.value == "q" and "2" not in m.a.text


def test_typing_goes_to_every_caret():
    m = Two()
    m.a.set_text("foo\nbar foo\n")
    with prism.headless(m) as app:
        m.a.focus()
        m.a.set_caret(0, 1)
        m.a.add_carets("next_match")
        m.a.add_carets("next_match")
        app.wait_until(lambda: len(m.a.selections) == 2, timeout=5)
        assert m.a.selections == [((0, 0), (0, 3)), ((1, 4), (1, 7))]
        app.type_text("x")
        app.wait_until(lambda: m.a.text == "x\nbar x\n", timeout=5)
        m.a.undo()
        app.wait_until(lambda: m.a.text == "foo\nbar foo\n", timeout=5)
        with pytest.raises(ValueError):
            m.a.add_carets("sideways")


def test_a_key_handler_takes_what_it_wants_before_the_editor():
    m = Two()
    m.a.set_text("abc\n")
    told = []

    def handler(kind, value):
        told.append((kind, value))
        return value != "z"

    with prism.headless(m) as app:
        m.a.set_key_handler(handler)
        m.a.focus()
        app.press_keys(["Esc", "Ctrl+D"])
        app.type_text("j")
        app.type_text("z")
        app.wait_until(lambda: m.a.text == "zabc\n", timeout=5)
        assert told == [("key", "Esc"), ("key", "Ctrl+D"), ("text", "j"), ("text", "z")]
        m.a.set_key_handler(None)
        app.type_text("k")
        app.wait_until(lambda: m.a.text == "zkabc\n", timeout=5)
        assert len(told) == 4


def test_a_picture_pasted_in_an_editor_and_a_markdown_list():
    m = Two()
    m.a.set_text("- a")
    m.a.set_language("markdown")
    pasted = []
    m.a.set_paste_image(lambda mime, data: pasted.append((mime, data)))
    with prism.headless(m) as app:
        m.a.focus()
        m.a.set_caret(0, 3)
        app.press_keys(["Enter"])
        app.wait_until(lambda: m.a.text == "- a\n- ", timeout=5)
        prism._set_clipboard_image("image/png", b"\x89PNG\0")
        prism.paste()
        app.wait_until(lambda: pasted == [("image/png", b"\x89PNG\0")], timeout=5)
        m.a.set_paste_image(None)
        prism.paste()
        prism._set_clipboard_text("b")
        prism.paste()
        app.wait_until(lambda: m.a.text.endswith("b"), timeout=5)
        assert len(pasted) == 1


def test_selections_shape_and_place_are_set_from_python():
    m = Two()
    m.a.set_text("line\n" * 300)
    with prism.headless(m) as app:
        m.a.focus()
        m.a.set_selections([((1, 0), (1, 2)), ((2, 3), (2, 1))])
        app.wait_until(lambda: m.a.selections == [((1, 0), (1, 2)), ((2, 3), (2, 1))], timeout=5)
        m.a.set_caret_shape("block")
        m.a.scroll_to_line(100, "top")
        app.wait_until(lambda: m.a.visible_lines[0] == 100, timeout=5)
        assert m.a.visible_lines[1] >= 1
        for call in (lambda: m.a.set_caret_shape("round"), lambda: m.a.scroll_to_line(1, "left"), lambda: m.a.set_selections([])):
            with pytest.raises(ValueError):
                call()


def test_the_wrapping_of_long_lines_is_chosen_while_it_runs():
    m = Code()
    assert m.doc.wrap is None
    with prism.headless(m) as app:
        m.doc.set_wrap(True)
        app.wait_until(lambda: m.doc.wrap is True, 5)
        m.doc.set_wrap(False)
        app.wait_until(lambda: m.doc.wrap is False, 5)


def test_lines_an_app_lights():
    m = Code()
    with prism.headless(m) as app:
        m.doc.set_lit_lines([1])
        assert m.doc.lit_lines == [1]
        m.doc.replace((0, 0), (0, 0), "first\n")
        app.wait_until(lambda: m.doc.lit_lines == [2], 5)
        m.doc.set_lit_lines([])
        assert m.doc.lit_lines == []


def test_a_calls_hint_and_a_names_uses():
    m = Code()
    with prism.headless(m) as app:
        assert m.doc.call_hint is None
        m.doc.set_uses([(0, 0, 1), (2, 0, 1)])
        app.wait_until(lambda: m.doc.uses == [(0, 0, 1), (2, 0, 1)], 5)
        m.doc.set_call_hint((0, 1), "f(a, b)", lit=(2, 3), note="Adds.")
        app.wait_until(lambda: m.doc.call_hint == "f(a, b)", 5)
        m.doc.end_call_hint()
        app.wait_until(lambda: m.doc.call_hint is None, 5)


class Cells(Model):
    names = prism.list_field(["a", "b"])

    def __init__(self):
        super().__init__()
        self.docs = {name: self.new_document(f"{name}1\n{name}2") for name in "abc"}

    def view(self, vb):
        vb.scroll(lambda: vb.each(self.names, self.cell))

    def cell(self, vb, name):
        vb.code_editor(self.docs[name], "python", grows=True)


def test_a_part_for_each_name_of_a_list():
    m = Cells()
    assert {"a1", "b2"} <= set(prism._texts(m))
    m.names.push("c")
    assert "c2" in prism._texts(m)
    with prism.headless(m) as app:
        app.wait_until(lambda: app.is_running, 5)
        m.names.erase(0)


class Parts(Cells):
    chosen = prism.field(True)
    note = prism.field("[1]")
    tool = prism.button("Up", flat=True)

    def __init__(self):
        super().__init__()
        self.presses = []

    def view(self, vb):
        vb.scroll(lambda: vb.each(self.names, self.cell), scrollbar="always")

    def cell(self, vb, name):
        content = lambda: vb.code_editor(self.docs[name], "python", grows=True, minimap=False, tinted=True)
        vb.with_corner(
            lambda: vb.part(content, chosen=self.chosen, note=self.note, on_press=self.presses.append),
            lambda: vb.visible_if(self.chosen, lambda: vb.card(lambda: vb.hstack(self.tool))),
        )


def test_a_part_has_its_note_and_its_tools_while_chosen():
    m = Parts()
    m.names.erase(1)
    assert {"[1]", "a1", "Up"} <= set(prism._texts(m))
    m.chosen.value, m.note.value = False, "[2]"
    texts = prism._texts(m)
    assert "[2]" in texts and "Up" not in texts


def test_a_part_is_brought_into_sight_by_a_count(capfd):
    class Page(Parts):
        asked = prism.field(0)

        def cell(self, vb, name):
            vb.part(lambda: vb.code_editor(self.docs[name], grows=True), reveal=self.asked)

    page = Page()
    with prism.headless(page) as app:
        app.wait_until(lambda: app.is_running, 5)
        page.asked.value += 1
    assert capfd.readouterr().err == ""

    class Wrong(Page):
        def cell(self, vb, name):
            vb.part(lambda: None, reveal=self.note)

    prism._texts(Wrong())
    assert "a field of an int" in capfd.readouterr().err


def test_an_unknown_place_for_a_scrollbar_is_refused(capfd):
    class Wrong(Cells):
        def view(self, vb):
            vb.scroll(lambda: None, scrollbar="left")

    prism._texts(Wrong())
    assert "always" in capfd.readouterr().err


def test_a_text_has_one_height(capfd):
    class Two(Code):
        def view(self, vb):
            vb.code_editor(self.doc, rows=3, grows=True)

    prism._texts(Two())
    assert "one height" in capfd.readouterr().err


def test_a_document_says_when_the_keyboard_comes_to_it():
    m = Two()
    told = []
    m.a.observe_focus(lambda: told.append("a"))
    m.b.observe_focus(lambda: told.append("b"))
    with prism.headless(m) as app:
        m.second.value = True
        m.b.set_text("new")
        m.b.set_caret(0, 2)
        m.a.focus()
        app.wait_until(lambda: "a" in told, timeout=5)
        assert "b" not in told
        m.b.focus()
        app.wait_until(lambda: told[-1] == "b", timeout=5)


def test_an_edit_of_the_app_is_undone_apart_from_what_was_typed():
    m = Two()
    m.a.set_text("one\n")
    with prism.headless(m) as app:
        m.a.focus()
        m.a.set_caret(0, 3)
        app.type_text("x")
        app.wait_until(lambda: m.a.text == "onex\n", timeout=5)
        m.a.break_undo_group()
        m.a.replace((0, 0), (0, 4), "formatted")
        m.a.break_undo_group()
        app.type_text("y")
        app.wait_until(lambda: "y" in m.a.text, timeout=5)
        for before in ("formatted\n", "onex\n", "one\n"):
            assert m.a.undo()
            assert m.a.text == before

def test_a_snippet_is_filled_with_tab_put_in_by_a_call_or_by_a_completion():
    m = Two()
    m.a.set_text("")
    m.a.set_completer(lambda block, byte: [("def", "def ${1:name}():\n\t$0", "keyword", True)])
    with prism.headless(m) as app:
        m.a.focus()
        m.a.insert_snippet("for ${1:x} in ${2:xs}: $1$0")
        app.wait_until(lambda: m.a.text == "for x in xs: x", timeout=5)
        app.type_text("1")
        app.press_keys(["Tab"])
        app.type_text("2")
        app.press_keys(["Tab"])
        app.wait_until(lambda: m.a.text == "for 1 in 2: 1", timeout=5)
        m.a.set_text("")
        app.press_keys(["Ctrl+Space", "Enter"])
        app.type_text("2")
        app.wait_until(lambda: m.a.text == "def 2():\n    ", timeout=5)


def test_a_completion_taken_is_told_and_its_import_undoes_with_it():
    m = Two()
    m.a.set_text("x = 1\nsq")
    m.a.set_completer(lambda block, byte: [("sqrt", "sqrt", "function")])
    taken = []
    heard = m.a.observe_completing(lambda item: (taken.append(item), m.a.replace((0, 0), (0, 0), "from math import sqrt\n")))
    with prism.headless(m) as app:
        m.a.set_caret(1, 2)
        m.a.focus()
        app.press_keys(["Ctrl+Space", "Enter"])
        app.wait_until(lambda: m.a.text == "from math import sqrt\nx = 1\nsqrt", timeout=5)
        assert taken == [("sqrt", "sqrt", "function", False)]
        app.type_text("(")
        app.wait_until(lambda: m.a.text.endswith("sqrt()") or m.a.text.endswith("sqrt("), timeout=5)
        assert m.a.undo() and m.a.undo()
        assert m.a.text == "x = 1\nsq"
    del heard


def test_a_completion_may_replace_more_than_the_word():
    m = Two()
    m.a.set_text('d["é-k"]')
    m.a.set_completer(lambda block, byte: [('"é-key"', '"é-key"', "str", False, (byte - 2, 1))])
    with prism.headless(m) as app:
        m.a.set_caret(0, 7)
        m.a.focus()
        app.press_keys(["Ctrl+Space", "Enter"])
        app.wait_until(lambda: m.a.text == 'd["é-key"]', timeout=5)


def test_the_list_opens_after_what_is_named_and_has_a_name_typed_whole():
    m = Two()
    m.a.set_text("os")
    m.a.set_completer(lambda block, byte: [("path", "path", "", False, None, True)])
    m.a.set_completes_after(["."])
    with prism.headless(m) as app:
        m.a.set_caret(0, 2)
        m.a.focus()
        app.type_text(".")
        app.press_keys(["Enter"])
        app.wait_until(lambda: m.a.text == "os.path", timeout=5)
        taken = []
        heard = m.a.observe_completing(taken.append)
        app.press_keys(["Ctrl+Space", "Enter"])
        app.wait_until(lambda: taken, timeout=5)
        assert m.a.text == "os.path"
        del heard


def test_what_is_known_of_the_completion_picked_is_asked_for_and_asked_again():
    m = Two()
    m.a.set_text("os.")
    m.a.set_completer(lambda block, byte: [("path", "path", "module"), "name"])
    asked = []
    m.a.set_completion_about(lambda item: asked.append(item) or "**a module**", markdown=prism.has_markdown)
    with prism.headless(m) as app:
        m.a.set_caret(0, 3)
        m.a.focus()
        app.press_keys(["Ctrl+Space"])
        app.wait_until(lambda: asked == [("path", "path", "module", False)], timeout=5)
        m.a.refresh_completion_about()
        app.wait_until(lambda: len(asked) == 2, timeout=5)
        app.press_keys(["Down"])
        app.wait_until(lambda: asked[-1][0] == "name", timeout=5)


def test_the_caret_goes_to_the_matching_bracket():
    class Brackets(Code):
        doc = prism.document("f(a, [b], c)")

    m = Brackets()
    with prism.headless(m, timeout=20) as app:
        m.doc.set_indent_guides(True)
        m.doc.set_spaces_shown(True)
        app.wait_until(lambda: m.doc.indent_guides and m.doc.spaces_shown, timeout=5)
        m.doc.set_caret(0, 1)
        m.doc.go_to_bracket()
        app.wait_until(lambda: m.doc.caret == (0, 11), timeout=5)
        m.doc.set_caret(0, 6)
        m.doc.go_to_bracket(select=True)
        app.wait_until(lambda: m.doc.selection == ((0, 5), (0, 8)), timeout=5)


def test_a_suggested_text_is_taken_with_tab():
    m = Code()
    with prism.headless(m, timeout=20) as app:
        m.doc.set_caret(2, 5)
        m.doc.focus()
        app.wait_until(lambda: m.doc.caret == (2, 5), timeout=5)
        m.doc.suggest(2, 5, " + a\nd = b")
        app.wait_until(lambda: m.doc.suggestion == (2, 5, " + a\nd = b"), timeout=5)
        app.type_text(" ")
        app.wait_until(lambda: m.doc.suggestion == (2, 6, "+ a\nd = b"), timeout=5)
        app.press_keys(["Tab"])
        app.wait_until(lambda: m.doc.text.endswith("c = 3 + a\nd = b") and m.doc.suggestion is None, timeout=5)


class Barred(prism.Model):
    bar = prism.floating_bar(shown=False)
    under = prism.label("under")
    step = prism.button("Step", flat=True)

    def view(self, vb):
        vb.with_bar(self.bar, lambda: vb.widget(self.under), lambda: vb.widget(self.step))


def test_a_floating_bar_shows_and_keeps_its_place():
    m = Barred()
    assert "Step" not in prism._texts(m)
    m.bar.value = True
    assert {"under", "Step"} <= set(prism._texts(m))
    assert m.bar.place == (0.5, 0.0)
    m.bar.place = (0.25, 7)
    assert m.bar.place == (0.25, 1.0)


class _Prompt(prism.Model):
    line = prism.document("x")

    def __init__(self, numbered):
        super().__init__()
        self.numbered = numbered

    def view(self, vb):
        vb.code_editor(self.line, "python", grows=True, minimap=False, line_numbers=self.numbered)


def test_a_line_to_type_a_command_in_needs_no_number():
    assert "1" in prism._texts(_Prompt(True))
    assert "1" not in prism._texts(_Prompt(False))


def test_a_paste_asked_after_a_caret_move_comes_after_it():
    """The move is posted while the app is busy with an earlier call, the paste is input: the call must not lose its place."""
    m = Two()
    m.a.set_text("one")
    busy, free = threading.Event(), threading.Event()
    with prism.headless(m) as app:
        m.a.focus()
        m.a.set_caret(0, 0)
        app.wait_until(lambda: m.a.selection == ((0, 0), (0, 0)), timeout=5)
        prism._set_clipboard_text("X")
        prism.post(lambda: (busy.set(), free.wait(5)))
        assert busy.wait(5)
        m.a.set_caret(0, 3)
        prism.paste()
        free.set()
        app.wait_until(lambda: "X" in m.a.text, timeout=5)
        assert m.a.text == "oneX"
