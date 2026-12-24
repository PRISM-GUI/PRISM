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
