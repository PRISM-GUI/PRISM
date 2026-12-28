"""What other threads still ask while the window closes."""

import subprocess
import sys

_DRAWN_UNTIL_THE_END = """
import threading, time
import prism

class Page(prism.Model):
    name = prism.label("page")
    def view(self, vb): vb.widget(self.name)

diagram = prism.Diagram()
diagram.add("a", "A")
drawn, over = [], threading.Event()

def draw():
    while not over.is_set():
        drawn.append(diagram.svg())

for _ in range(10):
    over.clear()
    with prism.headless(Page(), timeout=20):
        workers = [threading.Thread(target=draw) for _ in range(4)]
        for worker in workers: worker.start()
        time.sleep(0.02)
        prism.post(lambda: time.sleep(0.05))
    over.set()
    for worker in workers: worker.join()
assert drawn and all("A" in picture for picture in drawn)
print("closed")
"""


def test_a_diagram_drawn_by_other_threads_while_the_window_closes():
    done = subprocess.run([sys.executable, "-c", _DRAWN_UNTIL_THE_END], capture_output=True, text=True, timeout=60)
    assert (done.returncode, done.stdout.strip()) == (0, "closed"), done.stderr[-2000:]
    assert "Traceback" not in done.stderr, done.stderr[-2000:]   # a thread's exception does not end the program


_POSTS_ITSELF = """
import time
import prism

class Page(prism.Model):
    name = prism.label("page")
    def view(self, vb): vb.widget(self.name)

calls = []
def again():
    calls.append(1)
    prism.post(again)

started = time.monotonic()
with prism.headless(Page(), timeout=20) as app:
    prism.post(again)
    app.wait_until(lambda: len(calls) > 100, 5)
assert time.monotonic() - started < 10
print("closed")
"""


def test_the_window_closes_while_a_function_posts_itself_again():
    done = subprocess.run([sys.executable, "-c", _POSTS_ITSELF], capture_output=True, text=True, timeout=60)
    assert (done.returncode, done.stdout.strip()) == (0, "closed"), done.stderr[-2000:]
