import copy
import json
import re
import sqlite3
import time
from collections import Counter
from datetime import datetime
from pathlib import Path

CALLS = {"function_call", "custom_tool_call", "web_search_call",
         "image_generation_call", "local_shell_call", "tool_search_call"}


def records(path, offset=0, events=False):
    with path.open("rb") as stream:
        stream.seek(offset)
        while line := stream.readline(1024 * 1024):
            if len(line) == 1024 * 1024 and not line.endswith(b"\n"):
                while line and not line.endswith(b"\n"):
                    line = stream.readline(65536)
                if not line:
                    break
                offset = stream.tell()
                yield offset, {}
                continue
            if not line.endswith(b"\n"):
                break
            offset += len(line)
            if events and b'"token_count"' not in line[:512] and b'"task_started"' not in line[:512] and b'call"' not in line[:512]:
                yield offset, {}
                continue
            try:
                obj = json.loads(line)
            except (ValueError, RecursionError):
                obj = None
            yield offset, obj if isinstance(obj, dict) else {}


class Stats:
    def __init__(self):
        self.offset = self.total = self.base = self.before = 0
        self.calls = Counter()
        self.cost = Counter()
        self.pending = set()
        self.usage = {}
        self.last = {}
        self.stamp = None
        self.samples = []

    def read(self, path, now):
        if path.stat().st_size < self.offset:
            self.__init__()
        for self.offset, event in records(path, self.offset, events=True):
            p = event.get("payload") or {}
            if not isinstance(p, dict):
                continue
            kind = p.get("type")
            if kind == "task_started":
                self.base = self.total
                self.before = self.calls.total()
                self.pending.clear()
            elif kind in CALLS and event.get("type") == "response_item":
                name = p.get("name") or kind
                if name == "exec":
                    names = set(re.findall(r"tools\.(\w+)\(", str(p.get("arguments"))))
                    if names:
                        name = names.pop() if len(names) == 1 else "shared"
                self.calls[name] += 1
                self.pending.add(name)
            elif kind == "token_count":
                self.update(p, event.get("timestamp", ""), now)
        self.samples = [s for s in self.samples if s[1] > now]

    def update(self, p, timestamp, now):
        try:
            stamp = datetime.fromisoformat(timestamp.replace("Z", "+00:00")).timestamp()
        except (ValueError, TypeError, AttributeError):
            return
        limits = p.get("rate_limits") or {}
        slot = limits.get("primary") or {}
        reset = slot.get("resets_at") or 0
        if (limits.get("limit_id") == "codex" and slot.get("window_minutes") == 300
                and reset > now and slot.get("used_percent") is not None):
            self.samples.append((stamp, reset, slot["used_percent"]))
        info = p.get("info") or {}
        usage = info.get("total_token_usage") or {}
        total = usage.get("total_tokens", 0)
        if not total or total == self.total:
            return
        if self.pending and total > self.total:
            key = next(iter(self.pending)) if len(self.pending) == 1 else "shared"
            self.cost[key] += total - self.total
        self.pending.clear()
        self.usage, self.total = usage, total
        self.last, self.stamp = info.get("last_token_usage") or {}, stamp


def quota(chats, selected, now):
    samples = sorted((*s, key) for key, chat in chats.items()
                     for s in chat.samples if s[1] > now)
    if not samples:
        return None, None
    _, reset, used, _ = samples[-1]
    high = None
    part = 0
    known = False
    for _, end, value, key in samples:
        if abs(reset - end) > 15:
            continue
        if high is not None and key == selected:
            part += max(0, value - high)
            known = True
        high = max(value, high or 0)
    return part if known else None, 100 - used


def query(path, sql):
    if path.is_file():
        try:
            db = sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True, timeout=0.1)
            try:
                return db.execute(sql).fetchall()
            finally:
                db.close()
        except sqlite3.Error:
            pass
    return []


class Library:
    def __init__(self, home):
        self.home = Path(home)
        self.paths, self.titles, self.chats = {}, {}, {}
        self.scan_at = 0

    def scan(self):
        if time.monotonic() < self.scan_at:
            return
        self.scan_at = time.monotonic() + 10
        files = (self.home / "sessions").glob("*/*/*/rollout-*.jsonl")
        self.paths = {p.stem[-36:]: p for p in files if not p.is_symlink()}
        self.chats = {k: v for k, v in self.chats.items() if k in self.paths}
        self.titles = dict(query(self.home / "state_5.sqlite",
                                 "SELECT id, title FROM threads WHERE archived=0"))
        try:
            for _, row in records(self.home / "session_index.jsonl"):
                if row.get("thread_name"):
                    self.titles[row.get("id")] = row["thread_name"]
        except OSError:
            pass

    def resolve(self, title):
        matches = [k for k in self.paths if self.titles.get(k) and
                   (title == self.titles[k] or title.startswith(
                       (self.titles[k] + " - ", self.titles[k] + " — ")))]
        if len(matches) == 1:
            return matches[0]
        rows = query(self.home / ".codex-global-state.sqlite",
                     "SELECT value FROM settings WHERE key='desktop-last-route-v1'")
        if rows:
            match = re.search(r"/local/([\da-f-]{36})", str(rows[0][0]))
            if match and match[1] in (matches or self.paths):
                return match[1]
        return None

    def refresh(self, selected):
        now = time.time()
        for key, path in self.paths.items():
            try:
                if key != selected and path.stat().st_mtime < now - 18000:
                    self.chats.pop(key, None)
                    continue
                if key not in self.chats:
                    self.chats[key] = Stats()
                self.chats[key].read(path, now)
            except OSError:
                self.chats.pop(key, None)
        snapshot = copy.copy(self.chats.get(selected))
        if snapshot:
            snapshot.calls = snapshot.calls.copy()
            snapshot.cost = snapshot.cost.copy()
            snapshot.samples = []
        return snapshot, quota(self.chats, selected, now)
