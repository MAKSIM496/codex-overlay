import os
import sys
import time
from pathlib import Path

from PySide6.QtCore import Qt, QTimer, QRect, QPropertyAnimation, QLockFile, QObject, Signal, QThread
from PySide6.QtGui import QColor, QCursor, QPainter, QFont, QFontMetrics, QPalette
from PySide6.QtWidgets import QApplication, QWidget

from labels import label, rows, NAMES, number, cache
from stats import Library
from window import inspect, tracker


class Surface(QWidget):
    def __init__(self):
        super().__init__(None, Qt.ToolTip | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint |
                         Qt.WindowTransparentForInput | Qt.WindowDoesNotAcceptFocus)
        self.setAttribute(Qt.WA_TranslucentBackground)
        self.setAttribute(Qt.WA_ShowWithoutActivating)
        self.setAttribute(Qt.WA_NoSystemBackground)
        self.dark = True

    def font_for(self, size, bold=False):
        font = QFont(QApplication.font())
        font.setPixelSize(size)
        if bold:
            font.setWeight(QFont.DemiBold)
        return font


class Bar(Surface):
    def set_stats(self, area, stats):
        self.setGeometry(*area)
        self.dark = QApplication.palette().color(QPalette.Window).lightness() < 150
        theme = os.getenv("CODEX_OVERLAY_THEME")
        if theme in ("light", "dark"):
            self.dark = theme == "dark"
        text = label(stats, time.time())
        compact = text.replace("Вызовы", "Выз.").replace("Токены  ", "").replace("    ·    ", " · ")
        for variant in (text, compact, f"{number(stats.total)} ток. · {cache(stats.last)}",
                        f"{number(stats.total)} ток."):
            for size in (13, 12, 11):
                font = self.font_for(size)
                if QFontMetrics(font).horizontalAdvance(variant) <= self.width():
                    self.text, self.style = variant, font
                    self.update()
                    self.show()
                    return
        self.hide()

    def paintEvent(self, event):
        with QPainter(self) as p:
            p.setPen(QColor("#b2b2b2" if self.dark else "#696969"))
            p.setFont(self.style)
            p.drawText(self.rect(), Qt.AlignCenter, self.text)


class Card(Surface):
    def __init__(self):
        super().__init__()
        self.fade = QPropertyAnimation(self, b"windowOpacity", self)
        self.fade.setDuration(145)
        self.fade.finished.connect(self.finish)

    def finish(self):
        if self.windowOpacity() < .01:
            self.hide()

    def toggle(self, visible):
        self.fade.stop()
        if visible:
            self.setWindowOpacity(0)
            self.show()
        self.fade.setStartValue(self.windowOpacity())
        self.fade.setEndValue(1.0 if visible else 0.0)
        self.fade.start()

    def arrange(self, bar, stats, limits):
        self.dark = bar.dark
        screen = bar.screen().availableGeometry()
        self.lines = list(rows(stats, limits))
        keys = sorted(stats.calls.keys() | stats.cost.keys(), key=lambda k: -stats.cost[k])
        tools = [(NAMES.get(k, k), stats.calls[k], stats.cost[k]) for k in keys]
        count = max(1, (screen.height() - 416) // 21)
        if len(tools) > count:
            rest = tools[count - 1:]
            tools = tools[:count - 1] + [("Остальные", sum(t[1] for t in rest), sum(t[2] for t in rest))]
        self.tools = tools
        height = 385 + 21 * len(tools)
        width = min(390, screen.width())
        rect = bar.geometry()
        x = max(screen.left(), min(rect.center().x() - width // 2, screen.right() - width))
        y = max(screen.top(), min(rect.top() - height - 5, screen.bottom() - height))
        self.setGeometry(x, y, width, height)
        self.update()

    def paintEvent(self, event):
        with QPainter(self) as p:
            p.setRenderHint(QPainter.Antialiasing)
            edge = QColor("#484848" if self.dark else "#d7d7d7")
            p.setPen(edge)
            p.setBrush(QColor("#2d2d2d" if self.dark else "#fafafa"))
            p.drawRoundedRect(self.rect().adjusted(1, 1, -1, -1), 15, 15)
            w = self.width() - 32

            def cell(x, width, value, bold=False, right=False, size=13):
                p.setFont(self.font_for(size + int(bold), bold))
                p.setPen(QColor(("#fafafa" if bold else "#c5c5c5") if self.dark else
                                ("#191919" if bold else "#505050")))
                txt = p.fontMetrics().elidedText(value, Qt.ElideRight, width)
                p.drawText(QRect(16 + x, y, width, 21), Qt.AlignVCenter |
                           (Qt.AlignRight if right else Qt.AlignLeft), txt)

            y = 12
            for key, value, bold in self.lines:
                if bold and y > 12:
                    p.setPen(edge)
                    p.drawLine(16, y + 7, w + 16, y + 7)
                    y += 16
                cell(0, w - 98, key, bold)
                cell(w - 96, 96, value, bold, True)
                y += 21
            cell(0, w - 169, "Инструмент")
            cell(w - 168, 60, "Вызовы", right=True)
            cell(w - 105, 105, "Токены шагов", right=True)
            y += 21
            for name, calls, cost in self.tools:
                cell(0, w - 169, name)
                cell(w - 168, 60, str(calls) if calls else "—", right=True)
                cell(w - 105, 105, number(cost), right=True)
                y += 21
            y += 7
            cell(0, w, "Таймер идёт с последнего шага. Срок кеша неизвестен.", size=12)
            y += 17
            cell(0, w, "Доля лимита приблизительная. Токены включают контекст.", size=12)


class Reader(QObject):
    ready = Signal(object)

    def run(self):
        self.lib = Library(os.environ.get("CODEX_HOME") or Path.home() / ".codex")
        self.tree = tracker()
        self.timer = QTimer(self)
        self.timer.timeout.connect(self.poll)
        self.timer.start(750)
        self.poll()

    def poll(self):
        try:
            if sys.platform == "darwin":
                import objc
                with objc.autorelease_pool():
                    found = inspect(self.tree)
            else:
                found = inspect(self.tree)
            if found:
                title, area = found
                self.lib.scan()
                key = self.lib.resolve(title)
                if key:
                    stats, limits = self.lib.refresh(key)
                    if stats and stats.total:
                        self.ready.emit((area, stats, limits))
                        return
        except Exception as exc:
            if not getattr(self, "warned", False):
                print("Codex Overlay:", type(exc).__name__, file=sys.stderr)
                self.warned = True
        self.ready.emit(None)


class Overlay(QObject):
    def __init__(self):
        super().__init__()
        self.bar, self.card = Bar(), Card()
        self.hover = False
        self.last = 0
        self.timer = QTimer(self)
        self.timer.timeout.connect(self.check)
        self.timer.start(90)

    def display(self, frame):
        if not frame:
            self.bar.hide()
            self.card.fade.stop()
            self.card.hide()
            self.hover = False
            return
        self.last = time.monotonic()
        area, self.stats, self.limits = frame
        self.bar.set_stats(area, self.stats)
        if self.hover:
            self.card.arrange(self.bar, self.stats, self.limits)

    def check(self):
        if not self.bar.isVisible():
            return
        if time.monotonic() - self.last > 3:
            self.display(None)
            return
        over = self.bar.geometry().adjusted(0, -3, 0, 3).contains(QCursor.pos())
        if self.hover != over:
            self.hover = over
            if over:
                self.card.arrange(self.bar, self.stats, self.limits)
            self.card.toggle(over)


def main():
    if sys.platform == "linux":
        if os.getenv("XDG_SESSION_TYPE") == "wayland" or os.getenv("WAYLAND_DISPLAY"):
            sys.exit("Codex Overlay requires an X11 session for global positioning.")
        os.environ["QT_QPA_PLATFORM"] = "xcb"
        os.environ.setdefault("QT_ENABLE_HIGHDPI_SCALING", "0")
    app = QApplication(sys.argv)
    app.setQuitOnLastWindowClosed(False)
    lock = QLockFile(str(Path.home() / ".codex-overlay.lock"))
    if not lock.tryLock(0):
        return
    if sys.platform == "darwin":
        import AppKit
        AppKit.NSApplication.sharedApplication().setActivationPolicy_(
            AppKit.NSApplicationActivationPolicyAccessory)
    overlay = Overlay()
    thread = QThread()
    reader = Reader()
    reader.moveToThread(thread)
    reader.ready.connect(overlay.display)
    thread.started.connect(reader.run)
    thread.finished.connect(reader.deleteLater)
    thread.start()
    app.exec()
    thread.quit()
    thread.wait()


if __name__ == "__main__":
    main()
