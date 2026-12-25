"""prism.post: a call run on the logic thread, after what the thread that posts it did before."""

import threading

import pytest

import prism


class _M(prism.Model):
    text = prism.field("")
    clicks = prism.field(0)

    def view(self, vb):
        vb.widget(self.text)


def test_it_runs_on_the_logic_thread_after_the_values_set_before_it():
    m, seen = _M(), []
    with prism.headless(m, timeout=30) as app:
        for n in range(300):
            m.text.value = f"value {n}"
            assert prism.post(lambda n=n: seen.append((n, m.text.value, prism.is_logic_thread())))
        app.wait_until(lambda: len(seen) == 300, 20)
    assert [each[0] for each in seen] == list(range(300))
    assert all(on_logic for _n, _text, on_logic in seen)
    assert all(int(text.split()[1]) >= n for n, text, _ in seen)   # never a value from before


def test_each_thread_keeps_its_order_while_others_post():
    m, wrong = _M(), []
    models = [_M() for _ in range(4)]

    def work(mine):
        for n in range(1, 200):
            mine.clicks.value = n
            prism.post(lambda n=n: mine.clicks.value >= n or wrong.append(n))

    with prism.headless(m, timeout=30) as app:
        threads = [threading.Thread(target=work, args=(each,)) for each in models]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        done = []
        prism.post(lambda: done.append(True))
        app.wait_until(lambda: done, 20)
    assert wrong == []


def test_from_the_logic_thread_it_runs_later_not_inside_the_caller():
    m, order = _M(), []

    def clicked(_n):
        prism.post(lambda: order.append("posted"))
        order.append("caller")

    m.clicks.observe(clicked)
    with prism.headless(m, timeout=30) as app:
        m.clicks.value = 1
        app.wait_until(lambda: len(order) == 2, 20)
    assert order == ["caller", "posted"]


def test_in_a_transaction_it_comes_after_what_the_transaction_sets():
    m, seen = _M(), []
    with prism.headless(m, timeout=30) as app:
        with prism.transaction():
            m.text.value = "one"
            prism.post(lambda: seen.append((m.text.value, m.clicks.value)))
            m.clicks.value = 2
        app.wait_until(lambda: seen, 20)
    assert seen == [("one", 2)]


def test_an_error_is_told_and_the_next_calls_run(monkeypatch):
    m, errors, done = _M(), [], []
    prism.set_error_handler(lambda *error: errors.append(error))
    try:
        with prism.headless(m, timeout=30) as app:
            prism.post(lambda: 1 / 0)
            prism.post(lambda: done.append(True))
            app.wait_until(lambda: done and errors, 20)
    finally:
        prism.set_error_handler(None)


def test_without_an_app_nothing_runs_and_it_says_so():
    ran = []
    assert prism.post(lambda: ran.append(True)) is False
    m = _M()
    with prism.headless(m, timeout=30):
        pass
    assert prism.post(lambda: ran.append(True)) is False
    assert ran == []
    with pytest.raises(TypeError):
        prism.post("text")
