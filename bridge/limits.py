"""Claude subscription usage limits, as reported to the Claude Code status line."""

from __future__ import annotations

import datetime as dt
import threading
import time


def _epoch(value) -> float | None:
    """`resets_at` may be epoch seconds, epoch milliseconds or an ISO string."""
    if isinstance(value, (int, float)) and value > 0:
        return value / 1000.0 if value > 1e11 else float(value)
    if isinstance(value, str) and value:
        try:
            return dt.datetime.fromisoformat(value.replace("Z", "+00:00")).timestamp()
        except ValueError:
            return None
    return None


class RateLimits:
    """Latest five-hour and seven-day usage percentages."""

    WINDOWS = {"h5": "five_hour", "d7": "seven_day"}

    def __init__(self, clock=time.time) -> None:
        self._clock = clock
        self._lock = threading.Lock()
        self._data: dict[str, dict] = {}  # key -> {"pct": float, "resets": float | None}
        self.updated_at = 0.0

    def update(self, statusline_payload: dict) -> bool:
        """Feed the JSON Claude Code passes to a status line command."""
        limits = statusline_payload.get("rate_limits")
        if not isinstance(limits, dict):
            return False
        changed = False
        with self._lock:
            for key, field in self.WINDOWS.items():
                window = limits.get(field)
                if not isinstance(window, dict):
                    continue
                pct = window.get("used_percentage")
                if not isinstance(pct, (int, float)):
                    continue
                self._data[key] = {"pct": float(pct), "resets": _epoch(window.get("resets_at"))}
                changed = True
            if changed:
                self.updated_at = self._clock()
        return changed

    def snapshot(self) -> dict:
        """{"h5": 34, "h5_min": 127, "d7": 12, "d7_min": 5000} - only known values.
        A window whose reset time has passed reads 0 until Claude Code reports again."""
        now = self._clock()
        out: dict[str, int] = {}
        with self._lock:
            for key, entry in self._data.items():
                resets = entry["resets"]
                if resets is not None and now >= resets:
                    out[key] = 0
                    continue
                out[key] = max(0, min(100, round(entry["pct"])))
                if resets is not None:
                    out[f"{key}_min"] = int((resets - now) // 60)
        return out
