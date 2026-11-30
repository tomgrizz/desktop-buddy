"""The bridge: gathers data on this PC and keeps the buddy up to date over USB."""

from __future__ import annotations

import logging
import threading
import time

from . import config as config_mod
from .brain import Brain
from .claude_usage import TranscriptWatcher
from .gpu import GpuMonitor
from .idle import idle_seconds
from .limits import RateLimits
from .serial_link import SerialLink
from .sessions import SessionTracker
from .shot import ShotCollector, png_bytes, scale_rgb

log = logging.getLogger("bridge")


class Bridge:
    def __init__(self, cfg: config_mod.Config) -> None:
        self.cfg = cfg
        self.link = SerialLink(
            on_message=self._on_buddy_message,
            on_connect=self._on_connect,
            on_disconnect=lambda: log.info("buddy disconnected"),
            port=cfg.serial_port or None,
        )
        self.gpu = GpuMonitor(gpu_index=cfg.gpu_index)
        self.limits = RateLimits()
        self.sessions = SessionTracker(on_event=self._on_session_event, on_change=self._sessions_changed)
        self.transcripts = TranscriptWatcher(on_activity=self.sessions.note_activity)
        self.buddy_info: dict = {}
        self._gpu_hot = False
        self._limit_warned: set[str] = set()

        self._stop = threading.Event()
        self._sessions_dirty = threading.Event()
        self._override: dict = {}
        self._override_until = 0.0
        self._shot = ShotCollector()
        self._shot_lock = threading.Lock()
        self._shot_done = threading.Event()
        # The brain is optional: without a model the buddy still shows stats and alerts.
        self.brain: Brain | None = Brain(self) if cfg.ollama_model else None

    # ------------------------------------------------------------ lifecycle

    def start(self) -> None:
        self.gpu.start()
        self.transcripts.start()
        self.link.start()

    def run_forever(self) -> None:
        """1 Hz heartbeat with the latest stats; session list on change and every 10 s."""
        last_sessions = 0.0
        next_tick = time.monotonic()
        while not self._stop.is_set():
            now = time.monotonic()
            if self.link.connected:
                stats = self.stats_message()
                self.link.send(stats)
                self._check_thresholds(stats)
                if self.brain:
                    alerts = any(s["alert"] for s in self.sessions.snapshot())
                    self.brain.tick(stats.get("idle", 0), alerts)
                if self._sessions_dirty.is_set() or now - last_sessions > 10:
                    self._sessions_dirty.clear()
                    last_sessions = now
                    self.sessions.prune()
                    self.link.send({"t": "sessions", "list": self.sessions.snapshot()})
                    self.link.send({"t": "ping"})  # refreshes buddy_info for GET /state
            next_tick += 1.0
            # Until the next heartbeat: push session changes straight away, and
            # announce sessions that have just finished.
            while not self._stop.is_set():
                due = self.sessions.tick()
                remaining = next_tick - time.monotonic()
                if remaining <= 0:
                    break
                changed = self._sessions_dirty.wait(remaining if due is None else min(remaining, due + 0.01))
                if changed and self.link.connected:
                    self._sessions_dirty.clear()
                    last_sessions = time.monotonic()
                    self.link.send({"t": "sessions", "list": self.sessions.snapshot()})
            if next_tick < time.monotonic() - 5:
                next_tick = time.monotonic()  # the PC slept; do not burst to catch up

    def stop(self) -> None:
        self._stop.set()
        self._sessions_dirty.set()
        self.gpu.stop()
        self.transcripts.stop()
        self.link.stop()

    def _check_thresholds(self, stats: dict) -> None:
        """Speak up once when the GPU gets hot or a Claude limit runs high."""
        temp = (stats.get("gpu") or {}).get("temp")
        if temp is not None:
            if not self._gpu_hot and temp >= self.cfg.gpu_hot_c:
                self._gpu_hot = True
                self.say(f"Phew. The GPU just hit {temp} degrees.", mood="hot")
            elif self._gpu_hot and temp <= self.cfg.gpu_hot_c - 5:
                self._gpu_hot = False  # re-arm once it has cooled a little

        claude = stats.get("cl") or {}
        for key, label in (("h5", "5-hour"), ("d7", "weekly")):
            pct = claude.get(key)
            if pct is None:
                continue
            if key not in self._limit_warned and pct >= self.cfg.limit_warn_pct:
                self._limit_warned.add(key)
                self.say(f"Heads up: you have used {pct}% of your {label} Claude limit.", mood="thinking")
            elif key in self._limit_warned and pct < self.cfg.limit_warn_pct - 10:
                self._limit_warned.discard(key)  # the window reset

    # ------------------------------------------------------------ outgoing data

    def stats_message(self) -> dict:
        msg: dict = {"t": "stats"}
        gpu = self.gpu.fresh()
        if gpu:
            msg["gpu"] = gpu.as_dict()

        claude = self.limits.snapshot()
        totals = self.transcripts.totals()
        claude["tok"] = totals.fresh
        claude["out"] = totals.output
        msg["cl"] = claude

        msg["idle"] = int(idle_seconds())
        msg["clk"] = time.strftime("%H:%M")

        if time.time() < self._override_until:
            for key, value in self._override.items():
                if isinstance(value, dict) and isinstance(msg.get(key), dict):
                    msg[key].update(value)
                else:
                    msg[key] = value
        return msg

    def state(self) -> dict:
        """Everything the bridge knows (GET /state)."""
        return {
            "buddy": {"connected": self.link.connected, "port": self.link.port_name, **self.buddy_info},
            "stats": self.stats_message(),
            "sessions": self.sessions.snapshot(),
            "usage_by_model": self.transcripts.totals().by_model,
            "brain": bool(self.brain),
        }

    def say(self, text: str, mood: str = "", ttl: int = 0) -> bool:
        msg: dict = {"t": "say", "text": text}
        if mood:
            msg["mood"] = mood
        if ttl:
            msg["ttl"] = ttl
        return self.link.send(msg)

    def set_override(self, values: dict, seconds: float = 30.0) -> None:
        """Temporarily force stats fields (testing, e.g. a fake hot GPU)."""
        self._override = values
        self._override_until = time.time() + seconds

    def screenshot(self, scale: int = 1, timeout: float = 15.0) -> bytes | None:
        """PNG of what the buddy is currently drawing."""
        with self._shot_lock:
            self._shot.reset()
            self._shot_done.clear()
            if not self.link.send({"t": "shot"}):
                return None
            if not self._shot_done.wait(timeout):
                return None
            rgb, w, h = scale_rgb(self._shot.rgb(), self._shot.width, self._shot.height, scale)
            return png_bytes(rgb, w, h)

    # ------------------------------------------------------------ callbacks

    def _on_connect(self) -> None:
        log.info("buddy connected on %s", self.link.port_name)
        self.link.send({"t": "hello"})
        self._sessions_dirty.set()

    def _on_buddy_message(self, msg: dict) -> None:
        kind = msg.get("t")
        if kind == "shot":
            try:
                if self._shot.add(msg):
                    self._shot_done.set()
            except (KeyError, ValueError) as exc:
                log.warning("bad screenshot band: %s", exc)
        elif kind == "pong":
            self.buddy_info = {k: v for k, v in msg.items() if k != "t"}
        elif kind == "hello":
            self.buddy_info = {k: v for k, v in msg.items() if k != "t"}
            log.info("buddy says hello: firmware %s", msg.get("fw"))
            self.link.send(
                {
                    "t": "cfg",
                    "hot": self.cfg.gpu_hot_c,
                    "busy": self.cfg.gpu_busy_util,
                    "warn": self.cfg.limit_warn_pct,
                    "nap": self.cfg.idle_dim_s,
                }
            )
            self._sessions_dirty.set()
        elif kind == "ack":
            self.sessions.acknowledge()
        elif kind == "ask":
            if self.brain:
                self.brain.ask(str(msg.get("kind") or "chat"))
            else:
                self.say("My brain is not plugged in yet.", mood="sleepy")
        elif kind == "error":
            log.error("buddy error: %s", msg.get("msg"))

    def _on_session_event(self, event: dict) -> None:
        log.info("session %s: %s %s", event.get("name"), event.get("kind"), event.get("text", ""))
        self.link.send({"t": "event", **event})
        if self.brain:
            self.brain.on_event(event)

    def _sessions_changed(self) -> None:
        self._sessions_dirty.set()
