import prism
import pytest


class Page(prism.Model):
    title = prism.label("Files")

    def view(self, vb):
        vb.vstack(self.title, *[self.kept(name) for name in ("a.py", "b.py")])

    def kept(self, name):
        return self.new_field(prism.checkbox(name == "a.py", name), f"kept_{name}")


def test_a_field_made_at_run_time_is_the_same_one_for_the_same_name():
    page = Page()
    assert page.kept("a.py").value and not page.kept("b.py").value
    page.kept("b.py").value = True
    assert page.kept("b.py").value
    assert not Page().kept("b.py").value


def test_it_shows_and_is_heard():
    page, heard = Page(), []
    page.kept("b.py").observe(heard.append)
    with prism.headless(page, timeout=20) as app:
        page.kept("b.py").value = True
        app.wait_until(lambda: heard == [True], 5)
    assert "b.py" in " ".join(prism._texts(page))


def test_it_cannot_take_the_name_of_what_the_class_has():
    with pytest.raises(ValueError, match="title"):
        Page().new_field(prism.label("x"), "title")


def test_its_tooltip_shows_even_when_it_is_made_after_the_window():
    class Late(prism.Model):
        names = prism.list_field([])

        def view(self, vb):
            vb.each(self.names, lambda vb, name: vb.widget(self.made(name)))

        def made(self, name):
            return self.new_field(prism.checkbox(False, name, tooltip=f"Keep {name}"), f"keep_{name}")

    page = Late()
    assert prism._tooltips(page) == []
    page.names.replace_all(["a.py"])
    assert prism._tooltips(page) == ["Keep a.py"]


def test_a_field_a_class_defines_again_is_its_own():
    class Road(prism.Model):
        name = prism.field("road")
        lanes = prism.field(2)
        text = prism.document("a road")

    class Motorway(Road):
        lanes = prism.field(6)
        text = prism.document("a motorway")

    class Path(Motorway):
        text = None

    way = Motorway()
    assert (way.name.value, way.lanes.value, way.text.text) == ("road", 6, "a motorway")
    assert (Road().lanes.value, Road().text.text) == (2, "a road")
    assert Path().text is None and Path().lanes.value == 6


def test_a_row_button_says_which_row_it_acts_on_and_follows_the_data():
    class Agents(prism.Model):
        names = prism.list_field([])
        busy = prism.field("PRSIM")

        def view(self, vb):
            vb.each(self.names, lambda vb, name: vb.widget(self.stop(name)))

        def stop(self, name):
            states = {"PRSIM": "running", "Candide": "idle"}
            return self.new_field(
                prism.button("Stop", tooltip=lambda: f"Stop {name}'s agent ({states[name]})"
                             if self.busy.value == name else None),
                f"stop_{name}",
            )

    page = Agents()
    page.names.replace_all(["PRSIM", "Candide"])
    assert prism._tooltips(page) == ["Stop PRSIM's agent (running)"]
    page.busy.value = "Candide"
    assert prism._tooltips(page) == ["Stop Candide's agent (idle)"]


def test_a_tooltip_can_be_a_str_field_or_be_set_again():
    class Page(prism.Model):
        says = prism.field("Save the file")
        save = prism.button("Save")
        quit = prism.button("Quit", tooltip="Close")

    page = Page()
    page.set_tooltip(page.save, page.says)
    assert prism._tooltips(page) == ["Save the file", "Close"]
    page.says.value = "Save a.py"
    page.set_tooltip(page.quit, "Close the window")
    assert prism._tooltips(page) == ["Save a.py", "Close the window"]
    with pytest.raises(TypeError, match="callable"):
        page.set_tooltip(page.save, 3)
