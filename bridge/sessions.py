"""Tracks Claude Code sessions from hook events and transcript activity.

States:
    idle     session open, nothing asked yet
    working  Claude is busy
    waiting  Claude needs the user (permission prompt, question)
    done     Claude finished its turn and is ready for the user
"""

from __future__ import annotations

import os
import threading
import time
from dataclasses import dataclass
from typing import Callable

NEEDS_USER = {"permission_prompt", "elicitation_dialog", "elicitation_url_dialog", "agent_needs_input"}
STALE_AFTER_S = 6 * 3600  # forget sessions that have been silent this long
ACTIVITY_MARGIN_S = 1.0   # transcript lines this close to a state change are part of it
DONE_GRACE_S = 1.5        # a session that ends this soon after finishing was a one-shot run (claude -p)
RECENT_S = 20.0           # transcript lines older than this never create a session


@dataclass
class Session:
    id: str
    name: str
    cwd: str
    state: str = "idle"
    since: float = 0.0    # when the state last changed
    touched: float = 0.0  # last sign of life
    alert: bool = False   # done / waiting and not yet acknowledged


def project_name(cwd: str) -> str:
    name = os.path.basename(cwd.rstrip("/\\")) if cwd else ""
    return name or "claude"


class SessionTracker:
    def __init__(
        self,
        on_event: Callable[[dict], None] | None = None,
        on_change: Callable[[], None] | None = None,
        clock: Callable[[], float] = time.time,
    ) -> None:
        self._sessions: dict[str, Session] = {}
        self._ended: dict[str, float] = {}         # session id -> when it ended
        self._pending_done: dict[str, float] = {}  # session id -> when to announce "done"
        self._on_event = on_event
        self._on_change = on_change
        self._clock = clock
        self._lock = threading.RLock()

    # ------------------------------------------------------------ inputs

    def handle_hook(self, payload: dict) -> None:
        """Process a Claude Code hook payload (the JSON a hook receives)."""
        sid = payload.get("session_id")
        event = payload.get("hook_event_name")
        if not sid or not event:
            return
        if payload.get("agent_id"):
            return  # fired inside a sub-agent; the parent session is what we show

        with self._lock:
            if event == "SessionEnd":
                self._ended[sid] = self._clock()
                self._pending_done.pop(sid, None)  # one-shot run: nobody is waiting on it
                if self._sessions.pop(sid, None) is not None:
                    self._changed()
                return
            self._ended.pop(sid, None)

            s = self._get(sid, payload.get("cwd") or "")
            if event == "SessionStart":
                self._changed()
            elif event == "UserPromptSubmit":
                self._pending_done.pop(sid, None)
                self._set_state(s, "working")
            elif event == "Stop":
                if self._set_state(s, "done"):
                    self._pending_done[sid] = self._clock() + DONE_GRACE_S
            elif event == "Notification":
                if payload.get("notification_type") in NEEDS_USER:
                    if self._set_state(s, "waiting"):
                        self._emit("needs_input", s, payload.get("message") or "")

    def note_activity(self, session_id: str, cwd: str, timestamp: float) -> None:
        """A new assistant message appeared in a session's transcript."""
        with self._lock:
            now = self._clock()
            if session_id not in self._sessions:
                # Late lines from a session that has ended, or old history, are not a new session.
                if session_id in self._ended or timestamp < now - RECENT_S:
                    return
            s = self._get(session_id, cwd)
            if s.state != "working" and timestamp > s.since + ACTIVITY_MARGIN_S:
                self._pending_done.pop(session_id, None)
                self._set_state(s, "working")

    def tick(self) -> float | None:
        """Announce sessions whose grace period has passed. Returns seconds until
        the next announcement is due, or None if nothing is pending."""
        with self._lock:
            now = self._clock()
            for sid in [sid for sid, due in self._pending_done.items() if due <= now]:
                del self._pending_done[sid]
                s = self._sessions.get(sid)
                if s is not None and s.state == "done":
                    self._emit("done", s)
            if not self._pending_done:
                return None
            return max(0.0, min(self._pending_done.values()) - now)

    def acknowledge(self) -> None:
        """The user has seen the alerts (tapped the buddy)."""
        with self._lock:
            if any(s.alert for s in self._sessions.values()):
                for s in self._sessions.values():
                    s.alert = False
                self._changed()

    def prune(self) -> None:
        with self._lock:
            now = self._clock()
            stale = [sid for sid, s in self._sessions.items() if now - s.touched > STALE_AFTER_S]
            for sid in stale:
                del self._sessions[sid]
            self._ended = {sid: t for sid, t in self._ended.items() if now - t < 600}
            if stale:
                self._changed()

    # ------------------------------------------------------------ outputs

    def snapshot(self) -> list[dict]:
        """Sessions for the buddy: needs-you first, then done, working, idle; newest first."""
        order = {"waiting": 0, "done": 1, "working": 2, "idle": 3}
        with self._lock:
            sessions = sorted(self._sessions.values(), key=lambda s: (order.get(s.state, 9), -s.since))
            return [{"id": s.id[:8], "name": s.name, "state": s.state, "alert": s.alert} for s in sessions]

    def counts(self) -> dict[str, int]:
        with self._lock:
            out: dict[str, int] = {}
            for s in self._sessions.values():
                out[s.state] = out.get(s.state, 0) + 1
            return out

    # ------------------------------------------------------------ internals

    def _get(self, sid: str, cwd: str) -> Session:
        now = self._clock()
        s = self._sessions.get(sid)
        if s is None:
            s = Session(id=sid, name=project_name(cwd), cwd=cwd, since=now, touched=now)
            self._sessions[sid] = s
        else:
            s.touched = now
            if cwd and not s.cwd:
                s.cwd = cwd
                s.name = project_name(cwd)
        return s

    def _set_state(self, s: Session, state: str) -> bool:
        if s.state == state:
            return False
        s.state = state
        s.since = self._clock()
        s.alert = state in ("done", "waiting")
        self._changed()
        return True

    def _emit(self, kind: str, s: Session, text: str = "") -> None:
        if self._on_event:
            self._on_event({"kind": kind, "name": s.name, "id": s.id[:8], "text": text})

    def _changed(self) -> None:
        if self._on_change:
            self._on_change()
