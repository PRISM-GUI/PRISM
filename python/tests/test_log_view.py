import pytest

import prism
from prism import Model


def test_decoder_returns_text_and_named_spans():
    assert prism.AnsiDecoder().line("\x1b[31mred\x1b[0m") == ("red", [(0, 3, "ansi_red")])


def test_decoder_returns_link_spans_with_target():
    text, spans = prism.AnsiDecoder().line("\x1b]8;;file:///a.c\x1b\\a.c\x1b]8;;\x1b\\")
    assert text == "a.c"
    assert spans == [(0, 3, "link", "file:///a.c")]


def test_an_escape_before_a_multibyte_character_leaves_valid_text():
    assert prism.AnsiDecoder().line("a\x1b\ufffdb") == ("ab", [])


def make_model():
    class M(Model):
        doc = prism.document()

        def view(self, vb):
            vb.log_view(self.doc, rows=5)

    return M()


def test_append_then_text():
    m = make_model()
    m.doc.append(["a", ("b", [(0, 1, "ansi_green")])])
    assert m.doc.text == "a\nb"


def test_append_rejects_unknown_style():
    m = make_model()
    with pytest.raises(ValueError, match="nope"):
        m.doc.append([("a", [(0, 1, "nope")])])
    assert m.doc.text == ""


def test_append_rejects_bad_offsets():
    m = make_model()
    with pytest.raises(ValueError):
        m.doc.append([("ab", [(0, 3, "ansi_red")])])
    with pytest.raises(ValueError):
        m.doc.append([("ab", [(2, 1, "ansi_red")])])
    with pytest.raises(ValueError):
        m.doc.append([("ab", [(0, 1, "link")])])


def test_append_caps():
    m = make_model()
    m.doc.append([str(i) for i in range(10)], max_lines=3)
    assert m.doc.text == "7\n8\n9"


def test_clear():
    m = make_model()
    m.doc.append(["a", "b"])
    m.doc.clear()
    assert m.doc.text == ""


def test_link_click_reaches_python():
    got = []
    m = make_model()
    m.doc.set_link_click(got.append)
    m.doc.append([prism.AnsiDecoder().line("see \x1b]8;;a.c:7\x1b\\a.c:7\x1b]8;;\x1b\\")])
    prism._click(m, "a.c:7")
    assert got == ["a.c:7"]


def test_spans_reads_back_what_append_stored():
    m = make_model()
    spans = [(0, 3, "ansi_red"), (4, 7, "link", "a.c:1")]
    m.doc.append([("red abc", spans)])
    assert m.doc.spans(0) == spans
    with pytest.raises(IndexError):
        m.doc.spans(1)


def test_non_ascii_spans_are_byte_offsets():
    line = prism.AnsiDecoder().line("\x1b[31mé\x1b[0m")
    assert line == ("é", [(0, 2, "ansi_red")])
    m = make_model()
    m.doc.append([line])
    assert m.doc.spans(0) == [(0, 2, "ansi_red")]


def test_append_from_another_thread():
    import threading

    m = make_model()
    t = threading.Thread(target=lambda: m.doc.append(["from a thread"]))
    t.start()
    t.join()
    assert m.doc.text == "from a thread"


def test_a_wrongly_typed_span_names_its_line_and_span():
    m = make_model()
    with pytest.raises(ValueError, match=r"line 1, span 0.*start"):
        m.doc.append(["ok", ("ab", [("x", 1, "ansi_red")])])
    with pytest.raises(ValueError, match=r"line 0, span 1.*style"):
        m.doc.append([("ab", [(0, 1, "ansi_red"), (0, 1, 7)])])
    assert m.doc.text == ""


def test_a_fourth_element_on_a_plain_span_is_an_error():
    m = make_model()
    with pytest.raises(ValueError, match=r"line 0, span 0.*fourth"):
        m.doc.append([("ab", [(0, 1, "ansi_red", "target")])])


def test_a_link_callback_may_clear_the_document():
    got = []
    m = make_model()

    def on_link(target):
        got.append(target)
        m.doc.clear()

    m.doc.set_link_click(on_link)
    m.doc.append([prism.AnsiDecoder().line("see \x1b]8;;a.c:7\x1b\\a.c:7\x1b]8;;\x1b\\")])
    prism._click(m, "a.c:7")
    assert got == ["a.c:7"]
    assert m.doc.text == ""


def test_link_click_reaches_python_from_a_docked_panel():
    class Ide(prism.Model):
        files = prism.field("FILES")
        doc = prism.document()
        layout = prism.dock_layout(prism.dock_split(prism.dock_group("files"), prism.dock_group("log")))

        def view(self, vb):
            vb.dock(
                self.layout,
                [
                    ("files", "Files", lambda p: p.widget(self.files)),
                    ("log", "Log", lambda p: p.log_view(self.doc)),
                ],
            )

    got = []
    m = Ide()
    m.doc.set_link_click(got.append)
    m.doc.append([prism.AnsiDecoder().line("see \x1b]8;;a.c:7\x1b\\a.c:7\x1b]8;;\x1b\\")])
    prism._click(m, "a.c:7")
    assert got == ["a.c:7"]
