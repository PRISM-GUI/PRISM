"""The size prism.run opens a window with, and the file that remembers how it was left."""

import json
import os
import struct
import subprocess
import sys
import zlib

import pytest

import prism

APP = """\
import sys
import prism

class Lab(prism.Model):
    name = prism.field("PRISM")

prism.run(Lab(), width=480, height=320, remember=sys.argv[1] if len(sys.argv) > 1 else None)
"""


def _run(tmp_path, *arguments, **asked):
    (tmp_path / "app.py").write_text(APP)
    env = {**os.environ, "SDL_VIDEO_DRIVER": "offscreen", "SDL_VIDEODRIVER": "offscreen", **asked}
    subprocess.run([sys.executable, str(tmp_path / "app.py"), *arguments], env=env, check=True, timeout=60)


def _png(width, height):
    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

    head = struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", head) + chunk(b"IDAT", zlib.compress(bytes(width + 1) * height)) + chunk(b"IEND", b"")


def _png_size(path):
    return struct.unpack(">II", path.read_bytes()[16:24])


def test_the_picture_of_a_window_has_the_size_asked_for(tmp_path):
    _run(tmp_path, PRISM_SCREENSHOT=str(tmp_path / "window.png"))
    assert _png_size(tmp_path / "window.png") == (480, 320)


def test_a_window_opens_again_as_it_was_left(tmp_path):
    kept = tmp_path / "made" / "window.json"
    _run(tmp_path, str(kept), PRISM_QUIT_AFTER_MS="300")
    left = json.loads(kept.read_text())
    assert (left["width"], left["height"], left["maximized"]) == (480, 320, False)
    kept.write_text('{"width": 640, "height": 400}')
    _run(tmp_path, str(kept), PRISM_SCREENSHOT=str(tmp_path / "window.png"))
    assert _png_size(tmp_path / "window.png") == (640, 400)
    assert json.loads(kept.read_text()) == {"width": 640, "height": 400}  # a picture of it changes nothing


def test_the_place_is_kept_only_where_it_is_known(tmp_path):
    kept = tmp_path / "window.json"
    prism._keep_window(kept, (900, 700, -40, 12, True, True))
    assert prism._kept_window(kept, 1, 1, False) == (900, 700, -40, 12, True, True)
    prism._keep_window(kept, (900, 700, 0, 0, False, False))
    assert prism._kept_window(kept, 1, 1, True) == (900, 700, 0, 0, False, False)
    assert [entry.name for entry in tmp_path.iterdir()] == ["window.json"]


@pytest.mark.parametrize(
    "text",
    ["", "[]", "3", '{"width": 900}', '{"width": -1, "height": 5}', '{"width": true, "height": true}', '{"width": 1e9, "height": 5}', "[" * 100_000],
    ids=range(8),
)
def test_a_file_it_did_not_write_is_not_followed(tmp_path, text):
    (tmp_path / "window.json").write_text(text)
    assert prism._kept_window(tmp_path / "window.json", 480, 320, True) == (480, 320, 0, 0, False, True)
    assert prism._kept_window(tmp_path / "none.json", 480, 320, False)[:2] == (480, 320)


@pytest.mark.skipif(os.name == "nt", reason="links need a right there")
def test_a_link_is_replaced_and_what_it_names_is_left_alone(tmp_path):
    (tmp_path / "mine").write_text("mine")
    (tmp_path / "window.json").symlink_to(tmp_path / "mine")
    prism._keep_window(tmp_path / "window.json", (900, 700, 0, 0, False, False))
    assert (tmp_path / "mine").read_text() == "mine" and prism._kept_window(tmp_path / "window.json", 1, 1, False)[0] == 900


@pytest.mark.parametrize("size", [0, -5, 1.5, "800", True, 10**9])
def test_a_size_that_is_none_is_refused(size):
    with pytest.raises(ValueError, match="width"):
        prism.run(prism.Model(), width=size)


def test_the_picture_can_have_another_size_and_the_other_theme(tmp_path):
    _run(tmp_path, PRISM_SCREENSHOT=str(tmp_path / "dark.png"), PRISM_SCREENSHOT_SIZE="700x500")
    _run(tmp_path, PRISM_SCREENSHOT=str(tmp_path / "light.png"), PRISM_SCREENSHOT_SIZE="700x500", PRISM_SCREENSHOT_THEME="light")
    dark, light = ((tmp_path / name).read_bytes() for name in ("dark.png", "light.png"))
    assert _png_size(tmp_path / "light.png") == (700, 500) and dark != light


WIDGETS = """\
import prism

class Part(prism.Model):
    rate = prism.field(0.5)

class Lab(Part):
    name = prism.field("PRISM")
    curve = prism.plot_field()
    notes = prism.document("a text")
    unseen = prism.field(3)

    def view(self, vb):
        vb.widget(self.name)
        vb.widget(self.rate)
        vb.widget(self.new_field(prism.checkbox(False, "One"), 'made "here"'))
        vb.canvas(self.curve)
        vb.text_view(self.notes)

prism.run(Lab(), width=480, height=420)
"""


def test_the_widgets_of_the_picture_are_listed_with_their_names_in_the_code(tmp_path):
    (tmp_path / "app.py").write_text(WIDGETS)
    env = {**os.environ, "SDL_VIDEO_DRIVER": "offscreen", "SDL_VIDEODRIVER": "offscreen"}
    env |= {"PRISM_SCREENSHOT": str(tmp_path / "window.png"), "PRISM_SCREENSHOT_WIDGETS": str(tmp_path / "widgets.json")}
    subprocess.run([sys.executable, str(tmp_path / "app.py")], env=env, check=True, timeout=60)
    said = json.loads((tmp_path / "widgets.json").read_text())
    assert (said["width"], said["height"]) == (480, 420)
    assert [each["code"] for each in said["widgets"]] == ["Lab", "Lab.name", "Part.rate", 'Lab.made "here"', "Lab.curve", "Lab.notes"]
    tops = [each["y"] for each in said["widgets"][1:]]
    assert tops == sorted(tops) and all(0 <= each["x"] and each["x"] + each["width"] <= 480 for each in said["widgets"])


def test_a_place_in_a_picture_tells_that_it_is_clicked():
    class Look(prism.Model):
        picture = prism.image_view()

        def view(self, vb):
            vb.canvas(self.picture)

    look, clicked = Look(), []
    look.picture.set_image(_png(200, 100))
    look.picture.set_spots([(0, 0, 200, 100, "all of it"), (10, 10, 50, 40, "a button")])
    look.picture.observe_spot_click(clicked.append)
    prism._click_at(look, 200, 150)  # the middle of the window, and of the picture
    assert clicked == [0]
    look.picture.show_spot(1)
    look.picture.show_spot(None)
