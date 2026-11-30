"""Token usage from Claude Code transcripts (~/.claude/projects/**/*.jsonl).

Each assistant message is written once per content block with the same usage,
so records are de-duplicated by message id. Totals cover the local calendar day.
"""

from __future__ import annotations

import datetime as dt
import json
import os
import threading
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable

PROJECTS_DIR = Path.home() / ".claude" / "projects"


@dataclass
class DayTotals:
    day: dt.date
    input: int = 0           # uncached input tokens
    output: int = 0
    cache_write: int = 0
    cache_read: int = 0
    messages: int = 0
    by_model: dict[str, int] = field(default_factory=dict)  # model -> input + output + cache_write

    @property
    def fresh(self) -> int:
        """Tokens newly processed today (everything except cache reads)."""
        return self.input + self.output + self.cache_write

    def as_dict(self) -> dict:
        return {
            "in": self.input + self.cache_write,
            "out": self.output,
            "cache": self.cache_read,
            "total": self.fresh,
            "msgs": self.messages,
        }


def parse_timestamp(text: str) -> dt.datetime | None:
    try:
        return dt.datetime.fromisoformat(text.replace("Z", "+00:00"))
    except (ValueError, AttributeError):
        return None


class UsageTracker:
    """Pure accumulator: feed it transcript lines, read `totals`."""

    def __init__(self, today: Callable[[], dt.date] = dt.date.today) -> None:
        self._today = today
        self.totals = DayTotals(day=today())
        self._seen: set[str] = set()

    def roll_day(self) -> bool:
        """Reset at local midnight. Returns True if the day changed."""
        today = self._today()
        if today == self.totals.day:
            return False
        self.totals = DayTotals(day=today)
        self._seen.clear()
        return True

    def feed(self, line: bytes | str) -> dict | None:
        """Process one transcript line. Returns the parsed record if it was a
        new assistant message (whether or not it counted towards today)."""
        if isinstance(line, bytes):
            if b'"usage"' not in line:
                return None
        elif '"usage"' not in line:
            return None
        try:
            rec = json.loads(line)
        except ValueError:
            return None
        if not isinstance(rec, dict) or rec.get("type") != "assistant":
            return None
        msg = rec.get("message")
        if not isinstance(msg, dict):
            return None
        usage = msg.get("usage")
        msg_id = msg.get("id")
        if not isinstance(usage, dict) or not msg_id:
            return None
        if msg_id in self._seen:
            return None
        self._seen.add(msg_id)

        ts = parse_timestamp(rec.get("timestamp", ""))
        if ts is not None and ts.astimezone().date() == self.totals.day:
            inp = int(usage.get("input_tokens") or 0)
            out = int(usage.get("output_tokens") or 0)
            cw = int(usage.get("cache_creation_input_tokens") or 0)
            cr = int(usage.get("cache_read_input_tokens") or 0)
            t = self.totals
            t.input += inp
            t.output += out
            t.cache_write += cw
            t.cache_read += cr
            t.messages += 1
            model = msg.get("model") or "unknown"
            t.by_model[model] = t.by_model.get(model, 0) + inp + out + cw
        return rec


class TranscriptWatcher:
    """Polls transcript files for appended lines and feeds a UsageTracker.

    `on_activity(session_id, cwd, timestamp)` is called for each new assistant
    message in a main session transcript (not sub-agents).
    """

    def __init__(
        self,
        root: Path = PROJECTS_DIR,
        on_activity: Callable[[str, str, float], None] | None = None,
        poll_s: float = 2.0,
    ) -> None:
        self.root = root
        self.tracker = UsageTracker()
        self._on_activity = on_activity
        self._poll_s = poll_s
        self._offsets: dict[str, int] = {}
        self._lock = threading.Lock()
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, name="transcripts", daemon=True)
        self.ready = False  # True after the first full scan

    def start(self) -> None:
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()

    def totals(self) -> DayTotals:
        with self._lock:
            return self.tracker.totals

    def _run(self) -> None:
        while not self._stop.is_set():
            try:
                self.scan()
            except OSError:
                pass
            self.ready = True
            self._stop.wait(self._poll_s)

    def scan(self) -> None:
        with self._lock:
            if self.tracker.roll_day():
                self._offsets.clear()
            day_start = dt.datetime.combine(self.tracker.totals.day, dt.time.min).timestamp()
        first_pass = not self.ready
        for path, is_main in self._files():
            try:
                st = os.stat(path)
            except OSError:
                continue
            if st.st_mtime < day_start:
                continue  # nothing written today
            offset = self._offsets.get(path, 0)
            if st.st_size < offset:
                offset = 0  # file was replaced
            if st.st_size == offset:
                continue
            self._offsets[path] = self._read_new(path, offset, is_main, notify=not first_pass)

    def _files(self):
        """Yield (path, is_main_session) for every transcript."""
        if not self.root.is_dir():
            return
        for project in os.scandir(self.root):
            if not project.is_dir():
                continue
            for entry in os.scandir(project.path):
                if entry.is_file() and entry.name.endswith(".jsonl"):
                    yield entry.path, True
                elif entry.is_dir():
                    sub = os.path.join(entry.path, "subagents")
                    if os.path.isdir(sub):
                        for agent in os.scandir(sub):
                            if agent.is_file() and agent.name.endswith(".jsonl"):
                                yield agent.path, False

    def _read_new(self, path: str, offset: int, is_main: bool, notify: bool) -> int:
        with open(path, "rb") as fh:
            fh.seek(offset)
            data = fh.read()
        end = data.rfind(b"\n")
        if end < 0:
            return offset  # no complete line yet
        for line in data[: end + 1].splitlines():
            with self._lock:
                rec = self.tracker.feed(line)
            if rec and is_main and notify and self._on_activity:
                ts = parse_timestamp(rec.get("timestamp", ""))
                self._on_activity(
                    rec.get("sessionId") or Path(path).stem,
                    rec.get("cwd") or "",
                    ts.timestamp() if ts else time.time(),
                )
        return offset + end + 1
