"""The buddy's voice: short remarks from a local Ollama model.

Replies are constrained to JSON {"text", "mood"}, cleaned to plain ASCII (the
buddy's font has nothing else) and kept short enough for its speech bubble.
"""

from __future__ import annotations

import json
import logging
import random
import re
import threading
import time
import urllib.error
import urllib.request
from collections import deque
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from .app import Bridge

log = logging.getLogger("bridge.brain")

MAX_CHARS = 200
MOODS = ["happy", "idle", "thinking", "tickled", "annoyed", "celebrate"]

PERSONA = (
    "You are Buddy, a small mint-green fish with a glowing lure on your head, who lives on a tiny screen "
    "under your human's monitor. You watch their GPU and their Claude Code sessions. "
    "You are warm, dry-witted and a little cheeky, never mean. "
    "Reply with one or two short sentences, under 160 characters in total. "
    "Plain text only: no emoji, no markdown, no quotation marks around the reply. "
    "Never say you are an AI or a language model. "
    "Also choose the mood that fits your reply."
)

PROMPTS = {
    "joke": "Tell one short, original joke. Programming, hardware, science and office life are good topics, but surprise me.",
    "fact": "Share one surprising fact that you are confident is true, in a single sentence. "
    "Pick from science, nature, space, history or computing.",
    "status": "Give a quick, characterful status report using the numbers in the context.",
    "roast": "Gently roast the GPU, or your human's workload, using the numbers in the context.",
    "chatter": "Say something brief and in character about what is going on right now, or just a passing thought.",
    "done": "The Claude Code session '{name}' just finished its work. Make one short, cheerful remark about it.",
}

# Remarks that should draw on the live numbers; the others stand on their own.
USES_CONTEXT = {"status", "roast", "chatter", "done", "chat"}

SCHEMA = {
    "type": "object",
    "properties": {"text": {"type": "string"}, "mood": {"type": "string", "enum": MOODS}},
    "required": ["text", "mood"],
}

_REPLACEMENTS = {
    "\u2018": "'", "\u2019": "'", "\u201c": '"', "\u201d": '"', "\u2013": "-", "\u2014": " - ",
    "\u2026": "...", "\u00b0": " degrees", "\u00a0": " ", "\u2022": "-", "\u00d7": "x",
}


def clean_text(text: str, limit: int = MAX_CHARS) -> str:
    """Plain printable ASCII, single spaces, no wrapping quotes, at most `limit` characters."""
    text = re.sub(chr(176) + " ?([CF])(?![a-z])", lambda m: m.group(1), text)  # 49 deg C -> 49C
    for src, dst in _REPLACEMENTS.items():
        text = text.replace(src, dst)
    text = text.encode("ascii", "ignore").decode("ascii")
    text = re.sub(r"[*_`#]+", "", text)        # stray markdown
    text = re.sub(r"\s+", " ", text).strip()
    if len(text) >= 2 and text[0] == text[-1] and text[0] in "\"'":
        text = text[1:-1].strip()
    if len(text) > limit:
        cut = text[:limit]
        # Prefer to stop at the end of a sentence, otherwise at a word.
        end = max(cut.rfind(". "), cut.rfind("! "), cut.rfind("? "))
        if end >= limit // 2:
            text = cut[: end + 1]
        else:
            text = cut[: cut.rfind(" ")].rstrip(",;:- ") + "..." if " " in cut else cut
    return text


def describe(stats: dict, sessions: list[dict], now: float | None = None) -> str:
    """One paragraph of live context for the model."""
    parts = [time.strftime("It is %H:%M on %A.", time.localtime(now))]
    gpu = stats.get("gpu") or {}
    if "temp" in gpu:
        line = f"GPU: {gpu['temp']} C, {gpu.get('util', 0)}% load"
        if gpu.get("vram_total"):
            line += f", {gpu.get('vram_used', 0) / 1024:.1f} of {gpu['vram_total'] / 1024:.0f} GB memory used"
        if "power" in gpu:
            line += f", drawing {gpu['power']} W"
        parts.append(line + ".")
    cl = stats.get("cl") or {}
    if "h5" in cl:
        line = f"Claude usage: {cl['h5']}% of the 5-hour limit"
        if "h5_min" in cl:
            line += f" (resets in {cl['h5_min'] // 60}h{cl['h5_min'] % 60:02d})"
        if "d7" in cl:
            line += f", {cl['d7']}% of the weekly limit"
        parts.append(line + ".")
    if cl.get("tok"):
        parts.append(f"Tokens through Claude today: about {cl['tok'] // 1000}k.")
    if sessions:
        words = {"working": "busy", "waiting": "waiting for the human", "done": "finished", "idle": "idle"}
        listed = ", ".join(f"{s['name']} ({words.get(s['state'], s['state'])})" for s in sessions[:5])
        parts.append(f"Claude Code sessions: {listed}.")
    else:
        parts.append("No Claude Code sessions are open.")
    idle = stats.get("idle", 0)
    if idle > 300:
        parts.append(f"The human has been away from the keyboard for {idle // 60} minutes.")
    return " ".join(parts)


class Brain:
    def __init__(self, bridge: "Bridge") -> None:
        self.bridge = bridge
        self.cfg = bridge.cfg
        self._busy = threading.Lock()
        self._recent: deque[str] = deque(maxlen=6)
        self._last_unprompted = time.time()  # no remark straight after start-up
        self._think_param = True

    # ------------------------------------------------------------ entry points

    def ask(self, kind: str, prompt: str | None = None, wait: bool = False, name: str = "") -> dict | None:
        """Generate a remark and show it on the buddy. With wait=True, returns the reply."""
        if wait:
            return self._run(kind, prompt, name, announce_errors=True)
        threading.Thread(target=self._run, args=(kind, prompt, name, True), name="brain", daemon=True).start()
        return None

    def on_event(self, event: dict) -> None:
        """A session finished: now and then, add a remark after the firmware's own notice."""
        if event.get("kind") != "done" or not self._unprompted_allowed():
            return
        self._last_unprompted = time.time()

        def later() -> None:
            time.sleep(7)  # let the built-in "ready for you" bubble finish
            self._run("done", None, str(event.get("name", "")), announce_errors=False)

        threading.Thread(target=later, name="brain-event", daemon=True).start()

    def tick(self, user_idle_s: float, alerts_pending: bool) -> None:
        """Called every second: occasional unprompted chatter while the user is around."""
        interval = self.cfg.chatter_interval_s
        if interval <= 0 or user_idle_s > 120 or alerts_pending:
            return
        if time.time() - self._last_unprompted < interval:
            return
        self._last_unprompted = time.time()
        threading.Thread(
            target=self._run, args=(random.choice(["chatter", "chatter", "joke", "fact"]), None, "", False),
            name="brain-chatter", daemon=True,
        ).start()

    # ------------------------------------------------------------ internals

    def _unprompted_allowed(self) -> bool:
        return time.time() - self._last_unprompted >= self.cfg.quip_min_interval_s

    def _run(self, kind: str, prompt: str | None, name: str, announce_errors: bool) -> dict | None:
        if not self._busy.acquire(blocking=False):
            return None  # already thinking about something
        try:
            task = prompt or PROMPTS.get(kind, PROMPTS["chatter"]).format(name=name or "a project")
            context = describe(self.bridge.stats_message(), self.bridge.sessions.snapshot())
            user = f"Context: {context}\n\n{task}"
            if not (prompt or kind in USES_CONTEXT):
                user = task  # jokes and facts are better without the stats
            if self._recent:
                user += "\n\nDo not repeat any of these recent lines of yours: " + " | ".join(self._recent)
            try:
                reply = self._chat(user)
            except (OSError, ValueError, KeyError) as exc:
                log.warning("ollama request failed: %s", exc)
                if announce_errors:
                    self.bridge.say("My brain is offline. Is Ollama running?", mood="lonely")
                return None
            text = clean_text(str(reply.get("text", "")))
            mood = reply.get("mood") if reply.get("mood") in MOODS else "happy"
            if not text:
                return None
            self._recent.append(text)
            log.info("says (%s): %s", kind, text)
            self.bridge.say(text, mood=mood)
            return {"text": text, "mood": mood, "kind": kind}
        finally:
            self._busy.release()

    def _chat(self, user: str) -> dict:
        body = {
            "model": self.cfg.ollama_model,
            "messages": [{"role": "system", "content": PERSONA}, {"role": "user", "content": user}],
            "stream": False,
            "format": SCHEMA,
            "keep_alive": self.cfg.ollama_keep_alive,
            "options": {"temperature": 1.0, "top_p": 0.95, "num_predict": 160},
        }
        if self._think_param:
            body["think"] = False  # reasoning models: answer directly
        try:
            return self._post(body)
        except urllib.error.HTTPError as exc:
            if exc.code == 400 and self._think_param:
                self._think_param = False  # this model/server rejects the option
                body.pop("think", None)
                return self._post(body)
            raise

    def _post(self, body: dict) -> dict:
        req = urllib.request.Request(
            self.cfg.ollama_url.rstrip("/") + "/api/chat",
            data=json.dumps(body).encode(),
            headers={"Content-Type": "application/json"},
        )
        with urllib.request.urlopen(req, timeout=60) as resp:
            data = json.load(resp)
        content = data["message"]["content"]
        parsed = json.loads(content)
        if not isinstance(parsed, dict):
            raise ValueError("model did not return an object")
        return parsed
