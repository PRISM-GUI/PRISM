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
    m.a.text = "foo\nbar foo\n"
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
