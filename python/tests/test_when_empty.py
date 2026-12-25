"""What a list with nothing in it says."""

import prism


class _Page(prism.Model):
    names = prism.list_field([])
    note = prism.label("Looking for them…")

    def __init__(self, words=None):
        super().__init__()
        self.words = words if words is not None else self.note

    def view(self, vb):
        vb.list(self.names)
        vb.when_empty(self.words)


def test_a_sentence():
    page = _Page("No name yet")
    assert "No name yet" in prism._texts(page)
    page.names.replace_all(["ada"])
    assert "No name yet" not in prism._texts(page)


def test_a_label_is_read_as_it_changes():
    page = _Page()
    assert "Looking for them…" in prism._texts(page)
    page.note.value = "None found"
    said = prism._texts(page)
    assert "None found" in said and "Looking for them…" not in said


def test_anything_else_is_refused():
    errors = []
    prism.on_error(errors.append)
    try:
        prism._texts(_Page(3))
    finally:
        prism.on_error(None)
    assert [type(error) for error in errors] == [TypeError] and "words must be text" in str(errors[0])
