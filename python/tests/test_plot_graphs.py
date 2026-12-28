"""The graphs of a plot from Python: set_spans, set_timeline, set_flame_graph, set_grid, set_bars, set_histogram."""

import array
import struct
import threading
import zlib

import pytest

import prism


class Board(prism.Model):
    plot = prism.plot_field()

    def view(self, vb):
        vb.canvas(self.plot)


@pytest.fixture
def board():
    return Board()


# In the helpers' 400 x 300 window the plot leaves its margins; rows are 20 px tall from y = 10.
def row(n):
    return 10 + 20 * n + 10


MIDDLE = 220


def test_a_click_on_a_span_gives_its_place_in_the_lists(board):
    hits = []
    board.plot.observe_click(hits.append)
    board.plot.set_spans([5, 0], [10, 10], lanes=[1, 0], labels=["b.cpp", "a.cpp"])
    prism._click_at(board, 390 - 40, row(1))
    [hit] = hits
    assert isinstance(hit, prism.SpanHit)
    assert (hit.index, hit.label, hit.lane, hit.start, hit.end) == (0, "b.cpp", 1, 5.0, 10.0)
    assert "b.cpp" in repr(hit)


def test_hover_tells_each_span_once_and_none_when_the_pointer_leaves(board):
    seen = []
    under = []
    board.plot.observe_hover(lambda hit: (seen.append(hit), under.append(board.plot.pointer)))
    board.plot.set_spans([0], [10], labels=["load"])
    texts = prism._hover_at(board, MIDDLE, row(0))
    assert under[0] is not None
    assert board.plot.pointer is None   # the pointer left the window
    assert "load — 10 s" in texts
    assert [s and s.label for s in seen] == ["load", None]


def test_a_span_has_its_own_colour_and_tooltip(board):
    board.plot.set_spans([0], [10], labels=["load"], colors=["#ff0000"], tips=["a tile"])
    assert "a tile" in prism._hover_at(board, MIDDLE, row(0))
    board.plot.set_spans([0], [10], labels=["load"], colors="#ff0000")
    assert "load — 10 s" in prism._hover_at(board, MIDDLE, row(0))
    with pytest.raises(ValueError, match="colors has 2 values and starts has 1"):
        board.plot.set_spans([0], [10], colors=["#ff0000", None])
    with pytest.raises(ValueError, match="tips has 0 values and starts has 1"):
        board.plot.set_spans([0], [10], tips=[])


def test_spans_take_any_sequence_of_numbers(board):
    board.plot.set_spans(array.array("d", [0.0]), (1.0,), lanes=range(1), labels=("x",))
    assert "x" in prism._texts(board)


def test_spans_and_grids_take_numpy_arrays(board):
    np = pytest.importorskip("numpy")
    hits = []
    board.plot.observe_click(hits.append)
    starts = np.array([0, 5], dtype=np.int32)
    board.plot.set_spans(starts, starts + 5.0, lanes=np.zeros(2, dtype=np.int64), labels=["a", "b"])
    prism._click_at(board, 350, row(0))
    assert hits.pop().index == 1
    values = np.arange(12, dtype=np.float64).reshape(4, 3)
    board.plot.set_grid(values.T, rows=np.array([0.0, 1.0, 2.0]))   # a transposed array is not contiguous
    prism._click_at(board, MIDDLE - 30, 150)
    cell = hits.pop()
    assert cell.value == values.T[cell.row, cell.column]
    board.plot.replace_series(starts, starts)
    assert board.plot.series_len(0) == 2


@pytest.mark.parametrize(
    "arguments, error, says",
    [
        (([0, 1], [1]), ValueError, "starts has 2 values and ends has 1"),
        (([1], [0]), ValueError, "span 0: ends before it starts"),
        (([float("nan")], [0]), ValueError, "span 0"),
        ((["a"], [0]), TypeError, "starts[0] is not a number"),
        (("abc", [0]), TypeError, "starts must be a list"),
        ((3, [0]), TypeError, "starts must be a list"),
    ],
)
def test_bad_spans_raise_where_they_are_given(board, arguments, error, says):
    with pytest.raises(error) as raised:
        board.plot.set_spans(*arguments)
    assert says in str(raised.value)


@pytest.mark.parametrize("lanes", [[-1], [0.5], [1 << 30], [0, 1]])
def test_bad_lanes_raise(board, lanes):
    with pytest.raises(ValueError, match="lanes"):
        board.plot.set_spans([0], [1], lanes=lanes)


def test_a_timeline_names_its_tracks_and_traces_a_click_back(board):
    hits = []
    board.plot.observe_click(hits.append)
    board.plot.set_timeline(
        {"main": [(0, 10, "frame"), (2, 8, "update")], "disk": [(0, 10, "read")]}
    )
    texts = prism._texts(board)
    assert {"main", "disk", "frame", "update", "read"} <= set(texts)
    prism._click_at(board, MIDDLE, row(1))
    prism._click_at(board, MIDDLE, row(2))
    assert [(h.track, h.track_index, h.index, h.label) for h in hits] == [
        ("main", 0, 1, "update"),
        ("disk", 1, 0, "read"),
    ]


def test_a_timeline_is_also_a_list_of_pairs_and_a_label_may_be_left_out(board):
    board.plot.set_timeline([("a", [(0, 1)]), ("a", [])])
    assert prism._texts(board).count("a") == 2


@pytest.mark.parametrize(
    "tracks, error, says",
    [
        ({"a": [(0,)]}, TypeError, "interval 0 of 'a' must be (start, end)"),
        ({"a": [(3, 1, "x")]}, ValueError, "interval 0 of 'a': ends before"),
        ({"a": [(0, 1, 5)]}, TypeError, "label"),
        ({"a": [("0", "z")]}, TypeError, "must be numbers"),
        ([("a",)], TypeError, "tracks must be"),
        ({3: []}, TypeError, "name"),
        ("abc", TypeError, "tracks must be"),
    ],
)
def test_bad_tracks_raise(board, tracks, error, says):
    with pytest.raises(error) as raised:
        board.plot.set_timeline(tracks)
    assert says in str(raised.value)


FOLDED = "main;load;read 40\nmain;load;decode 50\nmain;solve 10\n"


@pytest.mark.parametrize(
    "stacks",
    [
        FOLDED,
        {("main", "load", "read"): 40, ("main", "load", "decode"): 50, ("main", "solve"): 10},
        [(["main", "load", "read"], 40), (["main", "load", "decode"], 50), (["main", "solve"], 10)],
    ],
    ids=["text", "dict", "list"],
)
def test_a_click_on_a_flame_graph_gives_the_whole_path(board, stacks):
    hits = []
    board.plot.observe_click(hits.append)
    board.plot.set_flame_graph(stacks, unit="samples")
    prism._click_at(board, 60, row(1))
    [hit] = hits
    assert isinstance(hit, prism.FrameHit)
    assert (hit.path, hit.name, hit.total, hit.own, hit.share) == (("main", "load"), "load", 90, 0, 0.9)
    prism._click_at(board, 60, row(2))   # the click zoomed to "load": its first callee is at the left
    assert hits[-1].path == ("main", "load", "decode")


def test_a_flame_graph_prints_its_unit_and_can_have_its_roots_at_the_bottom(board):
    board.plot.set_flame_graph(FOLDED, unit="samples", roots="bottom")
    texts = prism._hover_at(board, MIDDLE, 262)
    assert any(t.startswith("main — 100 samples (100.0%)") for t in texts)
    with pytest.raises(ValueError, match="roots must be one of 'top', 'bottom', got 'up'"):
        board.plot.set_flame_graph(FOLDED, roots="up")


@pytest.mark.parametrize(
    "stacks, error",
    [
        ("no number here", ValueError),
        ([("main;load", 3)], TypeError),
        ([([], 3)], ValueError),
        ([(["a"], -1)], ValueError),
        ([(["a"], "1")], TypeError),
        ([(["a"], float("inf"))], ValueError),
    ],
)
def test_bad_stacks_raise(board, stacks, error):
    with pytest.raises(error):
        board.plot.set_flame_graph(stacks)


def test_no_stack_shows_an_empty_graph(board):
    board.plot.set_flame_graph("")
    board.plot.set_flame_graph({})
    assert prism._texts(board)


def test_a_click_on_a_grid_gives_the_cell(board):
    hits, seen = [], []
    board.plot.observe_click(hits.append)
    board.plot.observe_hover(seen.append)
    board.plot.set_grid([[1, 2], [3, 4]], rows=[10, 20], columns=[0, 5, 6], unit="mW")
    prism._click_at(board, 60, 270 - 20)
    [cell] = hits
    assert isinstance(cell, prism.CellHit)
    assert (cell.row, cell.column, cell.value, cell.x, cell.y) == (0, 0, 1.0, (10, 20), (0, 5))
    texts = prism._hover_at(board, 60, 20)
    assert any(t.endswith("2 mW") for t in texts)
    assert [s and (s.row, s.column) for s in seen] == [(0, 1), None]


def test_a_hot_cell_does_not_stretch_the_colours_unless_asked(board):
    values = [[(r * c) % 10 for c in range(40)] for r in range(40)]
    values[7][7] = 100_000
    labels = lambda: {t for t in prism._texts(board) if t.startswith("1e+05") or t.endswith("e+04")}
    board.plot.set_grid(values)
    assert not labels()
    board.plot.set_grid(values, range="full")
    assert labels()


def test_a_waterfall_puts_its_columns_along_x(board):
    hits = []
    board.plot.observe_click(hits.append)
    board.plot.set_grid([[1, 2, 3], [4, 5, 6]], waterfall=True)
    prism._click_at(board, 60, 20)   # top left: the newest row, the first column
    assert (hits[0].row, hits[0].column) == (1, 0)


@pytest.mark.parametrize(
    "arguments, error, says",
    [
        (dict(values=[[1, 2], [3]]), ValueError, "values[1] has 1 values, the rows before it 2"),
        (dict(values=[1, 2]), TypeError, "values[0]"),
        (dict(values=[]), ValueError, "empty"),
        (dict(values=[[1, 2]], columns=[0, 1, 2, 3]), ValueError, "columns has 4 values for 2 cells"),
        (dict(values=[[1, 2]], columns=[1, 0]), ValueError, "columns must increase"),
        (dict(values=[[1, 2]], colors="pink"), ValueError, "'viridis'"),
        (dict(values=[[1, 2]], scale="dB"), ValueError, "'db'"),
        (dict(values=[[1, 2]], range=(1, 1)), ValueError, "range"),
        (dict(values=[[1, 2]], range=(1, 2, 3)), ValueError, "range"),
        (dict(values=[[1, 2]], range="all"), ValueError, "'full'"),
    ],
)
def test_bad_grids_raise(board, arguments, error, says):
    with pytest.raises(error) as raised:
        board.plot.set_grid(**arguments)
    assert says in str(raised.value)


FILES = ["src/widgets/plot.cpp", "src/app/a_file_with_quite_a_long_name_for_an_axis.cpp", "src/core/fields.cpp"]


@pytest.mark.parametrize("horizontal", [False, True])
def test_a_bar_names_its_file_in_the_tooltip_and_in_a_click(board, horizontal):
    hits, seen = [], []
    board.plot.observe_click(hits.append)
    board.plot.observe_hover(seen.append)
    board.plot.set_bars(FILES, [12.5, 31.0, 2.0], unit="s", horizontal=horizontal)
    at = (300, row(1)) if horizontal else (MIDDLE, 150)
    texts = prism._hover_at(board, *at)
    assert "31 s" in texts
    assert FILES[1] in "".join(texts)   # whole, though it may take two lines
    assert [s and s.name for s in seen] == [FILES[1], None]
    prism._click_at(board, *at)
    [hit] = hits
    assert isinstance(hit, prism.BarHit)
    assert (hit.index, hit.name, hit.value) == (1, FILES[1], 31.0)


def test_a_histogram_counts_and_names_its_intervals(board):
    hits = []
    board.plot.observe_click(hits.append)
    board.plot.set_histogram([0.0, 0.1, 0.1, 1.0, float("nan")], bins=2, unit="s")
    texts = prism._hover_at(board, 80, 200)
    assert {"0 s – 500 ms", "3"} <= set(texts)
    prism._click_at(board, 380, 200)
    assert [(h.index, h.value, h.start, h.end) for h in hits] == [(1, 1.0, 0.5, 1.0)]
    board.plot.set_histogram([])
    board.plot.set_histogram(range(1000), range=(0, 10))


@pytest.mark.parametrize(
    "arguments, error, says",
    [
        (dict(names=["a"], values=[1, 2]), ValueError, "names has 1 values and values has 2"),
        (dict(names="ab", values=[1, 2]), TypeError, "names must be a list"),
        (dict(names=["a", 2], values=[1, 2]), TypeError, "names[1] must be a str"),
        (dict(names=["a"], values=[1], colors=["red"]), ValueError, "#rrggbb"),
        (dict(names=["a"], values=[1], colors=[]), ValueError, "colors has 0"),
    ],
)
def test_bad_bars_raise(board, arguments, error, says):
    with pytest.raises(error) as raised:
        board.plot.set_bars(**arguments)
    assert says in str(raised.value)


@pytest.mark.parametrize("options", [dict(bins=0), dict(bins=10**9), dict(range=(1, 0)), dict(range=(1,))])
def test_bad_histograms_raise(board, options):
    with pytest.raises(ValueError):
        board.plot.set_histogram([1.0, 2.0], **options)


def test_each_graph_replaces_the_one_before_and_the_series_stay(board):
    board.plot.replace_series([0, 1], [0, 1])
    board.plot.set_timeline({"track": [(0, 1, "job")]})
    board.plot.set_flame_graph(FOLDED)
    texts = prism._texts(board)
    assert "track" not in texts and "main" in texts
    board.plot.set_spans([0], [1], labels=["alone"])
    board.plot.clear_graph()
    assert not {"main", "alone"} & set(prism._texts(board))
    assert board.plot.series_count() == 1


def test_a_click_may_show_another_graph(board):
    """The hook runs last: what it shows is not zoomed by the click that asked for it."""
    paths = []

    def drill(hit):
        paths.append(hit.path)
        board.plot.set_flame_graph({("inner", "left"): 1, ("inner", "right"): 1})

    board.plot.observe_click(drill)
    board.plot.set_flame_graph(FOLDED)
    prism._click_at(board, 60, row(1))
    assert paths == [("main", "load")]
    assert {"left", "right"} <= set(prism._texts(board))


def test_an_error_in_a_callback_is_reported(board):
    seen = []

    def boom(hit):
        raise RuntimeError("nope")

    board.plot.observe_click(boom)
    board.plot.set_spans([0], [1])
    prism.on_error(seen.append)
    try:
        prism._click_at(board, MIDDLE, row(0))
    finally:
        prism.on_error(None)
    assert "nope" in str(seen[0])


def test_series_of_unequal_lengths_raise():
    plot = prism.PlotHandle()
    with pytest.raises(ValueError, match="xs has 2 values and ys has 1"):
        plot.add_series([0, 1], [0])
    with pytest.raises(ValueError):
        plot.replace_series([([0], [0, 1])])


def test_graphs_are_set_from_any_thread(board):
    def storm(show):
        for _ in range(50):
            show()

    shows = [
        lambda: board.plot.set_spans([0, 1], [1, 2], labels=["a", "b"]),
        lambda: board.plot.set_timeline({"t": [(0, 1, "x")]}),
        lambda: board.plot.set_flame_graph(FOLDED),
        lambda: board.plot.set_grid([[1, 2], [3, 4]]),
    ]
    with prism.headless(board, timeout=20) as app:
        threads = [threading.Thread(target=storm, args=(show,)) for show in shows]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        board.plot.set_labels(x="done")
        app.wait_until(lambda: board.plot.x_label == "done", 10)


WAVES = [("clk", [0, 10, 20, 30], "0101"), ("data", [0, 20], ["xx", "A5"])]


def test_waves_give_the_signal_and_the_time_of_a_click(board):
    hits, cursors = [], []
    board.plot.observe_click(hits.append)
    board.plot.observe_cursors(lambda first, second: cursors.append((first, second)))
    board.plot.set_waves(WAVES, end=40, tick=1e-9)
    assert {"clk", "data", "A5"} <= set(prism._texts(board))
    prism._click_at(board, 380, row(1))
    [hit] = hits
    assert isinstance(hit, prism.WaveHit)
    assert (hit.index, hit.name, hit.value, hit.start, hit.end) == (1, "data", "A5", 20.0, 40.0)
    assert hit.time == round(hit.time)
    assert cursors == [(hit.time, None)]
    assert board.plot.cursors == (hit.time, None)
    assert board.plot.picked_row == 1


def test_cursors_are_set_and_say_the_time_between_them(board):
    board.plot.set_waves(WAVES, end=40, tick=1e-9)
    board.plot.cursors = (30, 10)
    assert "30 ns  \u0394 20 ns" in prism._texts(board)
    board.plot.cursors = 5
    assert board.plot.cursors == (5.0, None)
    board.plot.cursors = None
    assert board.plot.cursors == (None, None)
    with pytest.raises(TypeError, match="cursors"):
        board.plot.cursors = "10"
    with pytest.raises(ValueError, match="cursors"):
        board.plot.cursors = (1, 2, 3)


def test_the_x_range_is_read_set_and_told(board):
    seen = []
    board.plot.observe_x_range(lambda low, high: seen.append((low, high)))
    board.plot.set_waves(WAVES, end=40)
    assert board.plot.x_range == (0.0, 40.0)
    board.plot.x_range = (10, 20)
    assert board.plot.x_range == (10.0, 20.0)
    assert seen[-1] == (10.0, 20.0)
    board.plot.set_waves(WAVES[:1], end=40)   # the same kind of graph again: the zoom stays
    assert board.plot.x_range == (10.0, 20.0)
    board.plot.x_range = None
    assert board.plot.x_range == (0.0, 40.0)
    with pytest.raises(ValueError, match="range"):
        board.plot.x_range = (20, 10)


def test_the_y_range_is_read_and_set_rows_going_down_from_0(board):
    board.plot.set_spans([0, 0, 0], [10, 10, 10], lanes=[0, 1, 2], row_height=0)
    assert board.plot.y_range == (-3.0, 0.0)
    board.plot.y_range = (-3, -2)
    assert board.plot.y_range == (-3.0, -2.0) and board.plot.x_range == (0.0, 10.0)
    hits = []
    board.plot.observe_click(hits.append)
    prism._click_at(board, MIDDLE, 120)   # the one row left fills the plot
    assert hits[0].lane == 2
    board.plot.y_range = None
    assert board.plot.y_range == (-3.0, 0.0)


def test_a_wave_says_how_it_is_written_and_drawn(board):
    board.plot.set_waves(
        [
            {"name": "dut", "heading": True},
            {"name": "level", "times": [0, 20], "values": ["11111110", "101"], "width": 8, "radix": "signed", "color": "#102030"},
            {"name": "sine", "times": [0, 10, 20], "values": ["0", "1.5", "-1"], "curve": True, "rows": 3, "marks": [(5, 10)]},
            ("clk", [0, 10], "01"),
        ],
        end=40,
    )
    assert {"dut", "level", "sine", "clk", "-2", "5"} <= set(prism._texts(board))


def test_the_changes_of_a_wave_are_kept_once_and_shown_in_several_ways(board):
    changes = prism.WaveChanges(array.array("q", [0, 10, 20]), ["1010", "1010", "1111"])
    assert len(changes) == 2
    for radix, text in (("hex", "A"), ("decimal", "10")):
        board.plot.set_waves([{"name": "bus", "changes": changes, "width": 4, "radix": radix}], end=30)
        assert text in prism._texts(board)
    with pytest.raises(ValueError, match="the times of 'a wave' has 1 values"):
        prism.WaveChanges([0], "01")
    with pytest.raises(TypeError):
        board.plot.set_waves([{"name": "bus", "changes": [1]}])


def test_the_rows_of_waves_are_picked_and_moved(board):
    picked, named, moved = [], [], []
    board.plot.observe_picked_row(picked.append)
    board.plot.observe_row_name_click(named.append)
    board.plot.observe_row_moved(lambda row, to: moved.append((row, to)))
    board.plot.set_waves([{"name": "top", "heading": True, "rows": 1}, *WAVES], end=40)
    board.plot.picked_row = 2
    prism._click_at(board, 10, row(1))
    assert picked[-2:] == [2, 1]
    assert named == [1]
    assert board.plot.picked_row == 1
    assert moved == []
    assert board.plot.pointer is None
    board.plot.right_click_resets = False
    assert board.plot.right_click_resets is False


@pytest.mark.parametrize(
    "waves, error, says",
    [
        ([("a", [0, 1], "0")], ValueError, "the times of 'a' has 2 values and the values of 'a' has 1"),
        ([("a", [1, 0], "01")], ValueError, "before the one it follows"),
        ([("a", [0], [1])], TypeError, "the values of 'a'[0] must be a str"),
        ([("a", [0])], TypeError, "waves[0] must be (name, times, values)"),
        ("clk", TypeError, "waves must be a list"),
        ([{"times": [0]}], ValueError, "waves[0] has no name"),
        ([{"name": "a", "radix": "roman"}], ValueError, "the radix of 'a'"),
        ([{"name": "a", "colour": "#fff"}], ValueError, "does not know: 'colour'"),
        ([{"name": "a", "rows": 0}], ValueError, "the rows of 'a'"),
        ([{"name": "a", "width": -1}], ValueError, "the width of 'a'"),
    ],
)
def test_bad_waves_raise(board, waves, error, says):
    with pytest.raises(error) as raised:
        board.plot.set_waves(waves)
    assert says in str(raised.value)


def test_a_tick_must_last(board):
    with pytest.raises(ValueError, match="tick"):
        board.plot.set_waves(WAVES, tick=0)


JAN_3 = 1735862400  # 2025-01-03 00:00 UTC


def test_an_axis_of_dates_shows_round_times_and_the_day_they_share(board):
    board.plot.replace_series([JAN_3, JAN_3 + 6 * 3600], [0, 1])
    board.plot.x_range = (JAN_3 + 3600, JAN_3 + 5 * 3600)
    assert "2025-01-03" not in prism._texts(board)
    board.plot.set_date_axis()
    texts = prism._texts(board)
    assert {"02:00", "03:00", "04:00", "2025-01-03"} <= set(texts)
    board.plot.set_labels(x="Epoch")
    assert "Epoch, 2025-01-03" in prism._texts(board)
    board.plot.cursors = (JAN_3 + 7200, JAN_3 + 9000)
    assert any(text.startswith("2025-01-03 02:00") and text.endswith("\u0394 30 min") for text in prism._texts(board))
    board.plot.set_date_axis(False)
    assert "Epoch" in prism._texts(board)


def test_an_axis_of_logarithms_writes_the_values(board):
    board.plot.replace_series([1, 2, 3], [2, 3, 4])
    board.plot.set_log10_axes(y=True)
    assert "10³" in prism._texts(board)
    board.plot.set_log10_axes()
    assert "10³" not in prism._texts(board)


def test_colours_by_the_logarithm_write_powers_of_ten(board):
    board.plot.set_grid([[1, 100], [10_000, 0]], scale="log10")
    assert {"10⁰", "10⁴"} <= set(prism._texts(board))
    with pytest.raises(ValueError, match="above zero"):
        board.plot.set_grid([[1, 2]], scale="log10", range=(0, 10))


def test_series_with_a_name_are_in_the_legend(board):
    board.plot.replace_series([([0, 1], [0, 1], "#ff0000", "Bx"), ([0, 1], [1, 0], None, "By"), ([0, 1], [1, 1])])
    assert [text for text in prism._texts(board) if text.startswith("B")] == ["Bx", "By"]
    board.plot.replace_series([([0, 1], [i, i], None, f"line {i}") for i in range(40)])
    assert "+ " in " ".join(prism._texts(board))
    assert "line 39" not in prism._texts(board)
    board.plot.replace_series([0, 1], [0, 1])
    board.plot.add_series([0, 1], [1, 0], name="Bz")
    assert "Bz" in prism._texts(board)


class Look(prism.Model):
    picture = prism.image_view()

    def view(self, vb):
        vb.canvas(self.picture)


def test_a_picture_is_zoomed():
    look = Look()
    assert (look.picture.size, look.picture.zoom) == (None, None)
    look.picture.set_image(b'<svg xmlns="http://www.w3.org/2000/svg" width="40" height="20"/>')
    assert look.picture.size == (40, 20)
    prism._texts(look)
    look.picture.zoom = 2
    assert look.picture.zoom == 2.0
    look.picture.zoom = None
    assert look.picture.zoom is None
    look.picture.set_image(None)
    assert look.picture.size is None
    with pytest.raises(ValueError, match="set_image"):
        look.picture.set_image(b"no picture")
    with pytest.raises(ValueError, match="zoom"):
        look.picture.zoom = -1


class Book(prism.Model):
    pages = prism.page_view()

    def view(self, vb):
        vb.canvas(self.pages)


def test_the_pages_in_sight_are_asked_for_and_the_others_not():
    book, asked, read = Book(), [], []
    kept = [book.pages.on_wanted(lambda pages, scale: asked.append((pages, scale))), book.pages.on_page(read.append)]
    with prism.headless(book, timeout=20) as app:
        book.pages.show([(100, 1000)] * 10)
        app.wait_until(lambda: asked and asked[-1][0] == [0, 1], 10)
        scale = asked[-1][1]
        for page in (0, 1):
            book.pages.set_picture(page, bytes(4 * 6), 2, 3, scale)
        book.pages.go_to(7)
        app.wait_until(lambda: asked[-1][0][0] == 7, 10)
        assert book.pages.page == 7 and read[-1] == 7
        book.pages.zoom = 0.5
        app.wait_until(lambda: asked[-1][1] == 0.5, 10)
        book.pages.set_marks(7, [(1, 2, 3, 4)])
        book.pages.clear_marks()
        book.pages.zoom = None
        app.wait_until(lambda: asked[-1][1] == scale, 10)
    del kept


def test_the_text_of_a_page_is_given_and_nothing_selected_at_first():
    book = Book()
    with prism.headless(book, timeout=20):
        book.pages.show([(100, 100)])
        book.pages.set_text(0, [(10.0 * n, 10, 10, 10, letter) for n, letter in enumerate("Hello")])
        book.pages.clear_selection()
        assert book.pages.selection == ""


def test_a_page_that_makes_no_sense_is_refused():
    book = Book()
    with pytest.raises(ValueError, match="show"):
        book.pages.show([(100, 0)])
    with pytest.raises(ValueError, match="four bytes"):
        book.pages.set_picture(0, b"abc", 1, 1, 1.0)
    with pytest.raises(ValueError, match="zoom"):
        book.pages.zoom = 0


# A pixel of two colours, one after the other every 20 ms.
_GIF = (
    b"GIF89a\x01\0\x01\0\x80\0\0\xff\0\0\0\0\xff!\xff\x0bNETSCAPE2.0\x03\x01\0\0\0"
    + b"".join(b"!\xf9\x04\x04\x02\0\0\0,\0\0\0\0\x01\0\x01\0\0\x02\x02" + pixel + b"\x01\0" for pixel in (b"D", b"L"))
    + b";"
)


def _png_chunk(name, data):
    return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))


# The same, as an animated PNG.
_PNG = (
    b"\x89PNG\r\n\x1a\n"
    + _png_chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 2, 0, 0, 0))
    + _png_chunk(b"acTL", struct.pack(">II", 2, 0))
    + _png_chunk(b"fcTL", struct.pack(">IIIIIHHBB", 0, 1, 1, 0, 0, 2, 100, 0, 0))
    + _png_chunk(b"IDAT", zlib.compress(b"\0\xff\0\0"))
    + _png_chunk(b"fcTL", struct.pack(">IIIIIHHBB", 1, 1, 1, 0, 0, 2, 100, 0, 0))
    + _png_chunk(b"fdAT", struct.pack(">I", 2) + zlib.compress(b"\0\0\0\xff"))
    + _png_chunk(b"IEND", b"")
)


@pytest.mark.skipif(not prism.has_markdown, reason="no Markdown in this build")
@pytest.mark.parametrize("moving", [_GIF, _PNG], ids=["gif", "png"])
def test_a_moving_picture_is_taken_by_the_view_and_by_a_page(moving):
    class Page(prism.Model):
        doc = prism.document("![](a.picture)", markdown=True)

    look, page = Look(), Page()
    look.picture.set_image(moving)
    page.doc.set_image("a.picture", moving)
    assert look.picture.size == (1, 1) and page.doc.images() == ["a.picture"]
    prism._texts(look)
    prism._texts(page)


class Stack(prism.Model):
    top = prism.plot_field()
    bottom = prism.plot_field()

    def view(self, vb):
        vb.canvas(self.top)
        vb.canvas(self.bottom)


def test_linked_plots_show_the_same_x():
    stack = Stack()
    stack.top.replace_series([0, 10], [0, 1])
    stack.bottom.replace_series([5, 30], [0, 1_000_000])
    stack.top.link(stack.bottom)
    prism._texts(stack)  # drawn once: they agree
    low, high = stack.top.x_range
    assert low <= 0 and high >= 30
    assert stack.bottom.x_range == (low, high)
    stack.bottom.x_range = (6, 8)
    assert stack.top.x_range == (6.0, 8.0)
    stack.top.x_range = None
    assert stack.bottom.x_range == (low, high)
    stack.top.link()
    stack.bottom.x_range = (6, 8)
    assert stack.top.x_range != (6.0, 8.0)
    with pytest.raises(TypeError, match="needs plots"):
        stack.top.link("bottom")


def test_a_link_outlives_its_plots():
    first, second = Stack(), prism.PlotHandle()
    second.replace_series([0, 100], [0, 1])
    first.top.link(first.bottom, second)
    del second
    first.top.x_range = (1, 2)
    assert first.bottom.x_range == (1.0, 2.0)
