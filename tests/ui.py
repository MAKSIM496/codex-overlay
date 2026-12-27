import sys
from test_stats import TestStats, KEY, log, usage
from overlay import QApplication, Overlay, Library, cache, tracker
from window import inspect, gap

case = TestStats()
case.setUp()
case.path.write_text(log(usage(120), {"type": "web_search_call"}, usage(160)))
app = QApplication([])
if sys.platform != "win32":
    native = tracker()
    native.focus()


class Tree:
    def focus(self):
        return "document"

    def children(self, n):
        return {"document": ["group"], "group": ["editor", "button1", "button2"]}.get(n, [])

    def role(self, n):
        return n.rstrip("12")

    def name(self, n):
        return "Demo"

    def box(self, n):
        return {"editor": (50, 500, 700, 60), "button1": (60, 570, 40, 30),
                "button2": (650, 570, 40, 30)}[n]


tree = Tree()
title, area = inspect(tree)
assert title == "Demo" and area == (109, 575, 532, 20)
assert inspect(tree) == (title, area)
tree.focus = lambda: None
assert inspect(tree) is None and not tree.cached
assert gap((0, 0, 500, 40), [(0, 44, 80, 20, True), (100, 44, 40, 20, True)]) is None
lib = Library(case.home)
lib.scan()
s, limits = lib.refresh(KEY)
assert cache(s.last) == "80,0%"
ui = Overlay()
ui.display((area, s, limits))
ui.card.arrange(ui.bar, s, limits)
ui.card.toggle(True)
app.processEvents()
assert ui.bar.isVisible() and ui.card.isVisible()
assert not ui.card.grab().isNull() and not ui.bar.grab().isNull()
ui.display(None)
assert not ui.bar.isVisible() and not ui.card.isVisible()
case.doCleanups()
print("UI OK")
