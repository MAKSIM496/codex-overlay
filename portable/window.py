import sys
import time
from collections import deque


def gap(editor, controls):
    ex, ey, ew, eh = editor
    buttons = [(x, y, w, h) for x, y, w, h, button in controls
               if button and ey + eh - 8 <= y + h / 2 <= ey + eh + 100
               and ex - 100 <= x <= ex + ew + 100 and 6 <= h <= 64]
    if len(buttons) < 2:
        return None
    center = max(y + h // 2 for x, y, w, h in buttons)
    ranges = sorted((x, x + w) for x, y, w, h, _ in controls
                    if y - 6 <= center <= y + h + 6 and w > 0
                    and ex - 100 <= x <= ex + ew + 100)
    right = ranges[0][1]
    best = None
    for start, end in ranges[1:]:
        width = start - right - 18
        if width >= 130 and (not best or width > best[2]):
            best = (right + 9, center - 10, width, 20)
        right = max(right, end)
    return best


def controls_gap(tree, parent, editor):
    controls = []
    scan = deque([parent])
    for _ in range(120):
        if not scan:
            break
        item = scan.popleft()
        kind = tree.role(item)
        if kind in ("button", "image"):
            rect = tree.box(item)
            if rect:
                controls.append((*rect, kind == "button"))
        elif kind == "group":
            scan.extend(tree.children(item))
    return gap(editor, controls)


def inspect(tree):
    root = tree.focus()
    if root is None:
        tree.cached = None
        return None
    cached = getattr(tree, "cached", None)
    if cached:
        tree.cached = None
        previous, doc, node, parent, until = cached
        if root == previous and time.monotonic() < until:
            editor = tree.box(node)
            if editor:
                area = controls_gap(tree, parent, editor)
                if area:
                    tree.cached = cached
                    return tree.name(doc) or "", area
    queue = deque([(root, root, ())])
    for _ in range(1200):
        if not queue:
            return None
        node, doc, parents = queue.popleft()
        role = tree.role(node)
        if role == "document":
            doc = node
        if role == "editor":
            editor = tree.box(node)
            if not editor or editor[2] < 130 or editor[3] <= 0:
                continue
            for parent in parents[:5]:
                area = controls_gap(tree, parent, editor)
                if area:
                    tree.cached = (root, doc, node, parent, time.monotonic() + 10)
                    return tree.name(doc) or "", area
        if role in ("group", "document"):
            for child in reversed(tree.children(node)):
                queue.append((child, doc, (node,) + parents[:4]))


class Mac:
    def __init__(self):
        import AppKit
        import ApplicationServices as ax
        self.ax = ax
        self.workspace = AppKit.NSWorkspace.sharedWorkspace()

    def attr(self, node, key):
        err, value = self.ax.AXUIElementCopyAttributeValue(node, key, None)
        return value if not err else None

    def focus(self):
        app = self.workspace.frontmostApplication()
        if not app or app.localizedName().lower() != "codex":
            return None
        ref = self.ax.AXUIElementCreateApplication(app.processIdentifier())
        if getattr(self, "pid", None) != app.processIdentifier():
            self.pid = app.processIdentifier()
            self.ax.AXUIElementSetAttributeValue(ref, "AXManualAccessibility", True)
        return self.attr(ref, "AXFocusedWindow")

    def box(self, node):
        pos, size = self.attr(node, "AXPosition"), self.attr(node, "AXSize")
        if not pos or not size:
            return None
        ok, p = self.ax.AXValueGetValue(pos, self.ax.kAXValueCGPointType, None)
        valid, s = self.ax.AXValueGetValue(size, self.ax.kAXValueCGSizeType, None)
        if ok and valid:
            return tuple(map(round, (p.x, p.y, s.width, s.height)))

    def name(self, node):
        return self.attr(node, "AXTitle")

    def role(self, node):
        role = self.attr(node, "AXRole")
        if role in ("AXTextArea", "AXTextField"):
            classes = self.attr(node, "AXDOMClassList") or ()
            if "ProseMirror" in classes or role == "AXTextArea" and not classes:
                return "editor"
            return "skip"
        return {"AXButton": "button", "AXPopUpButton": "button", "AXImage": "image",
                "AXStaticText": "skip", "AXWebArea": "document"}.get(role, "group")

    def children(self, node):
        return list(self.attr(node, "AXChildren") or ())[-100:]


class Linux:
    def __init__(self):
        import gi
        gi.require_version("Atspi", "2.0")
        from gi.repository import Atspi
        self.a = Atspi
        Atspi.init()
        Atspi.set_timeout(350, 800)

    def focus(self):
        for app in self.children(self.a.get_desktop(0)):
            if (app.get_name() or "").lower() not in ("codex", "com.openai.codex"):
                continue
            for win in self.children(app):
                if win.get_state_set().contains(self.a.StateType.ACTIVE):
                    return win

    def box(self, node):
        r = node.get_extents(self.a.CoordType.SCREEN)
        if r and r.width > 0 and r.height > 0:
            return r.x, r.y, r.width, r.height

    def name(self, node):
        return node.get_name()

    def role(self, node):
        role = node.get_role_name()
        if role in ("entry", "text", "paragraph") and node.get_state_set().contains(self.a.StateType.EDITABLE):
            attrs = node.get_attributes() or {}
            if "ProseMirror" in attrs.get("class", "") or (
                    "class" not in attrs and node.get_state_set().contains(self.a.StateType.MULTI_LINE)):
                return "editor"
            return "skip"
        return {"push button": "button", "button": "button", "toggle button": "button",
                "image": "image", "document web": "document", "static": "skip",
                "paragraph": "skip", "label": "skip"}.get(role, "group")

    def children(self, node):
        n = node.get_child_count()
        return [v for i in range(max(0, n - 100), n) if (v := node.get_child_at_index(i))]


def tracker():
    return Mac() if sys.platform == "darwin" else Linux()
