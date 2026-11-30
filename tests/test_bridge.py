import base64
import datetime as dt
import json

import pytest

from bridge.claude_usage import TranscriptWatcher, UsageTracker
from bridge.gpu import parse_line
from bridge.sessions import SessionTracker, project_name
from bridge.shot import ShotCollector, decode_band, png_bytes, scale_rgb

# ---------------------------------------------------------------- gpu


def test_gpu_parse_line():
    s = parse_line("43, 0, 1305, 32607, 27.23, 0\n")
    assert (s.temp, s.util, s.vram_used, s.vram_total, s.power, s.fan) == (43, 0, 1305, 32607, 27, 0)


def test_gpu_parse_line_handles_na_and_junk():
    s = parse_line("51, 12, 2000, 32607, [N/A], [N/A]")
    assert s.temp == 51 and s.power is None and s.fan is None
    assert "fan" not in s.as_dict()
    assert parse_line("") is None
    assert parse_line("Unable to determine the device handle") is None
    assert parse_line("[N/A], 1, 2, 3, 4, 5") is None


# ---------------------------------------------------------------- usage

TODAY = dt.date(2026, 11, 30)


def local_iso(day: dt.date, hour: int = 12) -> str:
    """An ISO timestamp (UTC, as Claude Code writes them) that falls on `day` locally."""
    local = dt.datetime.combine(day, dt.time(hour)).astimezone()
    return local.astimezone(dt.timezone.utc).isoformat().replace("+00:00", "Z")


def assistant_line(msg_id, ts, inp=2, out=100, cw=10, cr=1000, model="claude-fable-5-2", session="s1", cwd="C:\\proj\\demo"):
    return json.dumps(
        {
            "type": "assistant",
            "timestamp": ts,
            "sessionId": session,
            "cwd": cwd,
            "message": {
                "id": msg_id,
                "model": model,
                "usage": {
                    "input_tokens": inp,
                    "output_tokens": out,
                    "cache_creation_input_tokens": cw,
                    "cache_read_input_tokens": cr,
                },
            },
        }
    )


def test_usage_dedupes_by_message_id():
    t = UsageTracker(today=lambda: TODAY)
    line = assistant_line("msg_1", local_iso(TODAY))
    assert t.feed(line) is not None
    assert t.feed(line) is None  # same message, second content block
    assert t.feed(line.encode()) is None
    assert (t.totals.input, t.totals.output, t.totals.cache_write, t.totals.cache_read) == (2, 100, 10, 1000)
    assert t.totals.messages == 1
    assert t.totals.fresh == 112
    assert t.totals.as_dict() == {"in": 12, "out": 100, "cache": 1000, "total": 112, "msgs": 1}


def test_usage_ignores_other_days_and_non_assistant_lines():
    t = UsageTracker(today=lambda: TODAY)
    t.feed(assistant_line("old", local_iso(TODAY - dt.timedelta(days=1))))
    t.feed(json.dumps({"type": "user", "message": {"usage": {"input_tokens": 5}}}))
    t.feed("not json but mentions \"usage\"")
    t.feed(json.dumps({"type": "ai-title", "title": "x"}))
    assert t.totals.messages == 0 and t.totals.fresh == 0


def test_usage_rolls_over_at_midnight():
    day = [TODAY]
    t = UsageTracker(today=lambda: day[0])
    t.feed(assistant_line("a", local_iso(TODAY)))
    assert t.roll_day() is False
    day[0] = TODAY + dt.timedelta(days=1)
    assert t.roll_day() is True
    assert t.totals.messages == 0
    t.feed(assistant_line("b", local_iso(day[0]), out=7))
    assert t.totals.output == 7


def test_usage_by_model():
    t = UsageTracker(today=lambda: TODAY)
    t.feed(assistant_line("a", local_iso(TODAY), model="m1"))
    t.feed(assistant_line("b", local_iso(TODAY), model="m2", out=1, inp=1, cw=0))
    assert t.totals.by_model == {"m1": 112, "m2": 2}


def test_watcher_tails_files_and_reports_activity(tmp_path):
    today = dt.date.today()
    proj = tmp_path / "C--proj-demo"
    sub = proj / "sess-1" / "subagents"
    sub.mkdir(parents=True)
    main = proj / "sess-1.jsonl"
    main.write_text(assistant_line("m1", local_iso(today), session="sess-1") + "\n", encoding="utf-8")
    (sub / "agent-a.jsonl").write_text(assistant_line("m2", local_iso(today), out=5) + "\n", encoding="utf-8")

    activity = []
    w = TranscriptWatcher(root=tmp_path, on_activity=lambda sid, cwd, ts: activity.append((sid, cwd)))
    w.scan()
    w.ready = True
    assert w.totals().messages == 2
    assert w.totals().output == 105
    assert activity == []  # history found on the first scan is not "activity"

    # Append one complete line and one partial line: only the complete one counts.
    with main.open("a", encoding="utf-8") as fh:
        fh.write(assistant_line("m3", local_iso(today), out=1, session="sess-1") + "\n")
        fh.write(assistant_line("m4", local_iso(today), out=1000)[:40])
    w.scan()
    assert w.totals().messages == 3
    assert activity == [("sess-1", "C:\\proj\\demo")]

    # Nothing new -> nothing changes.
    w.scan()
    assert w.totals().messages == 3


# ---------------------------------------------------------------- sessions


class Clock:
    def __init__(self):
        self.t = 1000.0

    def __call__(self):
        return self.t


def hook(event, sid="abc12345-0000", cwd="C:\\Users\\me\\GitHub\\demo-app", **extra):
    return {"hook_event_name": event, "session_id": sid, "cwd": cwd, **extra}


def test_project_name():
    assert project_name("C:\\Users\\me\\GitHub\\demo-app") == "demo-app"
    assert project_name("/home/me/code/thing/") == "thing"
    assert project_name("") == "claude"


def test_session_lifecycle_and_events():
    events, clock = [], Clock()
    t = SessionTracker(on_event=events.append, clock=clock)

    t.handle_hook(hook("SessionStart"))
    assert t.snapshot() == [{"id": "abc12345", "name": "demo-app", "state": "idle", "alert": False}]

    t.handle_hook(hook("UserPromptSubmit"))
    assert t.snapshot()[0]["state"] == "working"

    t.handle_hook(hook("Notification", notification_type="permission_prompt", message="Claude needs your permission"))
    assert t.snapshot()[0] == {"id": "abc12345", "name": "demo-app", "state": "waiting", "alert": True}
    assert events[-1] == {"kind": "needs_input", "name": "demo-app", "id": "abc12345", "text": "Claude needs your permission"}

    # The user approves; Claude carries on writing to the transcript.
    clock.t += 5
    t.note_activity("abc12345-0000", "", clock.t)
    assert t.snapshot()[0]["state"] == "working"
    assert t.snapshot()[0]["alert"] is False

    clock.t += 5
    t.handle_hook(hook("Stop"))
    assert t.snapshot()[0]["state"] == "done"
    assert len(events) == 1  # not announced yet: it might be a one-shot run
    assert 0 < t.tick() <= 1.5
    clock.t += 2
    assert t.tick() is None
    assert events[-1]["kind"] == "done"
    assert len(events) == 2

    t.acknowledge()
    assert t.snapshot()[0] == {"id": "abc12345", "name": "demo-app", "state": "done", "alert": False}

    t.handle_hook(hook("SessionEnd"))
    assert t.snapshot() == []


def test_transcript_lines_written_around_stop_do_not_undo_done():
    clock = Clock()
    t = SessionTracker(clock=clock)
    t.handle_hook(hook("UserPromptSubmit"))
    clock.t += 10
    t.handle_hook(hook("Stop"))
    # The tailer catches up two seconds later with the final message, stamped before Stop.
    t.note_activity("abc12345-0000", "", clock.t - 0.2)
    assert t.snapshot()[0]["state"] == "done"


def test_idle_notification_and_subagent_hooks_are_ignored():
    events, clock = [], Clock()
    t = SessionTracker(on_event=events.append, clock=clock)
    t.handle_hook(hook("UserPromptSubmit"))
    t.handle_hook(hook("Stop", agent_id="agent-1"))
    assert t.snapshot()[0]["state"] == "working"
    t.handle_hook(hook("Stop"))
    t.handle_hook(hook("Notification", notification_type="idle_prompt", message="waiting"))
    assert t.snapshot()[0]["state"] == "done"
    clock.t += 2
    t.tick()
    assert [e["kind"] for e in events] == ["done"]


def test_unknown_session_is_created_from_any_signal_and_ordering():
    clock = Clock()
    t = SessionTracker(clock=clock)
    t.note_activity("s-working", "C:\\a\\alpha", clock.t + 2)
    clock.t += 1
    t.handle_hook(hook("Stop", sid="s-done", cwd="C:\\a\\beta"))
    clock.t += 1
    t.handle_hook(hook("Notification", sid="s-wait", cwd="C:\\a\\gamma", notification_type="agent_needs_input"))
    assert [s["name"] for s in t.snapshot()] == ["gamma", "beta", "alpha"]
    assert t.counts() == {"working": 1, "done": 1, "waiting": 1}


def test_stale_sessions_are_pruned():
    clock = Clock()
    t = SessionTracker(clock=clock)
    t.handle_hook(hook("SessionStart"))
    clock.t += 7 * 3600
    t.handle_hook(hook("SessionStart", sid="fresh", cwd="C:\\a\\fresh"))
    t.prune()
    assert [s["name"] for s in t.snapshot()] == ["fresh"]


def test_malformed_hooks_do_not_raise():
    t = SessionTracker()
    t.handle_hook({})
    t.handle_hook({"hook_event_name": "Stop"})
    t.handle_hook({"session_id": "x"})
    assert t.snapshot() == []


# ---------------------------------------------------------------- screenshots


def rle(*runs):
    """runs: (count, rgb565)"""
    return base64.b64encode(b"".join(bytes((n, c >> 8, c & 0xFF)) for n, c in runs)).decode()


def test_decode_band_and_colour_expansion():
    rgb = decode_band(rle((2, 0xF800), (1, 0x07E0), (1, 0xFFFF)), 2, 2)
    assert rgb == bytes([255, 0, 0, 255, 0, 0, 0, 255, 0, 255, 255, 255])


def test_decode_band_rejects_wrong_size():
    with pytest.raises(ValueError):
        decode_band(rle((3, 0x0000)), 2, 2)


def test_shot_collector_assembles_bands_in_order():
    c = ShotCollector()
    band1 = {"t": "shot", "band": 1, "of": 2, "w": 2, "h": 1, "data": rle((2, 0x001F))}
    band0 = {"t": "shot", "band": 0, "of": 2, "w": 2, "h": 1, "data": rle((2, 0xF800))}
    assert c.add(band0) is False
    assert c.add(band1) is True
    assert (c.width, c.height) == (2, 2)
    assert c.rgb() == bytes([255, 0, 0] * 2 + [0, 0, 255] * 2)


def test_scale_and_png():
    rgb = bytes([255, 0, 0, 0, 0, 255])  # 2x1
    big, w, h = scale_rgb(rgb, 2, 1, 2)
    assert (w, h) == (4, 2)
    assert big == bytes([255, 0, 0] * 2 + [0, 0, 255] * 2) * 2
    png = png_bytes(big, w, h)
    assert png.startswith(b"\x89PNG\r\n\x1a\n") and png.endswith(b"IEND\xaeB`\x82")


# ---------------------------------------------------------------- limits, brain, hook installer

from bridge.brain import clean_text, describe  # noqa: E402
from bridge.install_hooks import EVENTS, install, is_ours, uninstall  # noqa: E402
from bridge.limits import RateLimits  # noqa: E402


def test_rate_limits_formats_and_reset():
    clock = Clock()
    r = RateLimits(clock=clock)
    assert r.update({}) is False and r.snapshot() == {}
    assert r.update(
        {
            "rate_limits": {
                "five_hour": {"used_percentage": 33.6, "resets_at": clock.t + 7620},
                "seven_day": {"used_percentage": 12, "resets_at": "2099-01-01T00:00:00Z"},
            }
        }
    )
    snap = r.snapshot()
    assert snap["h5"] == 34 and snap["h5_min"] == 127
    assert snap["d7"] == 12 and snap["d7_min"] > 1000
    clock.t += 8000  # the five-hour window has rolled over
    assert r.snapshot()["h5"] == 0 and "h5_min" not in r.snapshot()


def test_rate_limits_accepts_milliseconds_and_ignores_junk():
    clock = Clock()
    clock.t = 1_800_000_000.0  # a realistic epoch, so milliseconds are distinguishable
    r = RateLimits(clock=clock)
    r.update({"rate_limits": {"five_hour": {"used_percentage": 150, "resets_at": (clock.t + 600) * 1000}}})
    assert r.snapshot() == {"h5": 100, "h5_min": 10}
    r.update({"rate_limits": {"five_hour": {"used_percentage": "lots"}, "seven_day": None}})
    assert r.snapshot() == {"h5": 100, "h5_min": 10}


def test_clean_text_makes_plain_ascii():
    assert clean_text("\u201cIt\u2019s 43\u00b0 \u2014 cosy!\u201d \U0001f600") == "It's 43 degrees - cosy!"
    assert clean_text("  **Bold**   and\n`code`  ") == "Bold and code"
    assert clean_text("'quoted'") == "quoted"
    assert clean_text("A cosy 49" + chr(176) + "C, or 120" + chr(176) + " F. Turn 90" + chr(176) + ".") == (
        "A cosy 49C, or 120F. Turn 90 degrees."
    )


def test_clean_text_trims_at_a_sentence_or_word():
    long = "First sentence is here. " + "word " * 60
    assert clean_text(long, limit=40) == "First sentence is here."
    out = clean_text("word " * 60, limit=42)
    assert out.endswith("...") and len(out) <= 45 and "  " not in out


def test_describe_mentions_the_numbers():
    text = describe(
        {
            "gpu": {"temp": 43, "util": 12, "vram_used": 1391, "vram_total": 32607, "power": 27},
            "cl": {"h5": 34, "h5_min": 127, "d7": 12, "tok": 226158},
            "idle": 900,
        },
        [{"name": "demo", "state": "done"}],
        now=0,
    )
    assert "43 C" in text and "12% load" in text and "1.4 of 32 GB" in text
    assert "34% of the 5-hour limit (resets in 2h07)" in text and "226k" in text
    assert "demo (finished)" in text and "15 minutes" in text
    assert "No Claude Code sessions" in describe({}, [], now=0)


EXISTING = {
    "model": "fable",
    "hooks": {"Stop": [{"hooks": [{"type": "command", "command": "other-tool hook", "timeout": 30}]}]},
}


def test_install_hooks_keeps_existing_and_is_idempotent():
    new, notes = install(EXISTING)
    assert EXISTING["hooks"]["Stop"] == [{"hooks": [{"type": "command", "command": "other-tool hook", "timeout": 30}]}]
    assert new["model"] == "fable"
    assert new["hooks"]["Stop"][0]["hooks"][0]["command"] == "other-tool hook"
    for event in EVENTS:
        assert sum(is_ours(e) for e in new["hooks"][event]) == 1
    assert new["hooks"]["Stop"][1]["hooks"][0]["async"] is True
    assert "statusline.py" in new["statusLine"]["command"]
    assert len(notes) == len(EVENTS) + 1
    again, notes2 = install(new)
    assert again == new and notes2 == []


def test_install_hooks_leaves_a_foreign_status_line_alone():
    settings = {"statusLine": {"type": "command", "command": "my-own-line.sh"}}
    new, notes = install(settings)
    assert new["statusLine"] == settings["statusLine"]
    assert any("KEEP" in n for n in notes)
    back, _ = uninstall(new)
    assert back == settings


def test_uninstall_restores_the_original():
    new, _ = install(EXISTING)
    back, notes = uninstall(new)
    assert back == EXISTING
    assert "remove status line" in notes


def test_one_shot_runs_do_not_alert_or_linger():
    events, clock = [], Clock()
    t = SessionTracker(on_event=events.append, clock=clock)
    t.handle_hook(hook("SessionStart"))
    t.handle_hook(hook("UserPromptSubmit"))
    clock.t += 3
    t.handle_hook(hook("Stop"))
    clock.t += 0.2
    t.handle_hook(hook("SessionEnd"))  # a one-shot run exits straight after answering
    clock.t += 5
    assert t.tick() is None and events == []
    # The transcript tailer then reports the run's last message: it must not bring the session back.
    t.note_activity("abc12345-0000", "", clock.t)
    assert t.snapshot() == []


def test_old_transcript_lines_do_not_create_sessions():
    clock = Clock()
    t = SessionTracker(clock=clock)
    t.note_activity("old-session", "/a/old", clock.t - 3600)
    assert t.snapshot() == []
    t.note_activity("live-session", "/a/live", clock.t - 2)
    assert [s["name"] for s in t.snapshot()] == ["live"]


def test_new_prompt_cancels_a_pending_done():
    events, clock = [], Clock()
    t = SessionTracker(on_event=events.append, clock=clock)
    t.handle_hook(hook("UserPromptSubmit"))
    clock.t += 3
    t.handle_hook(hook("Stop"))
    clock.t += 0.5
    t.handle_hook(hook("UserPromptSubmit"))  # the user was quicker than the grace period
    clock.t += 5
    t.tick()
    assert events == [] and t.snapshot()[0]["state"] == "working"


# ---------------------------------------------------------------- brain (with a fake model)

from bridge.brain import Brain  # noqa: E402
from bridge.config import Config  # noqa: E402


class FakeBridge:
    def __init__(self):
        self.cfg = Config()
        self.said = []
        self.sessions = SessionTracker()

    def stats_message(self):
        return {"gpu": {"temp": 50, "util": 5}, "cl": {}, "idle": 0}

    def say(self, text, mood="", ttl=0):
        self.said.append((text, mood))
        return True


def test_brain_cleans_reply_and_remembers_it():
    bridge = FakeBridge()
    brain = Brain(bridge)
    prompts = []

    def fake_chat(user):
        prompts.append(user)
        return {"text": "\u201cWhy did the GPU blush? It saw the frame buffer.\u201d", "mood": "tickled"}

    brain._chat = fake_chat
    reply = brain.ask("joke", wait=True)
    assert reply == {"text": "Why did the GPU blush? It saw the frame buffer.", "mood": "tickled", "kind": "joke"}
    assert bridge.said == [("Why did the GPU blush? It saw the frame buffer.", "tickled")]
    assert "joke" in prompts[0] and "GPU:" not in prompts[0]  # jokes do not need the stats
    brain.ask("joke", wait=True)
    assert "Do not repeat" in prompts[1] and "frame buffer" in prompts[1]
    brain.ask("status", wait=True)
    assert "GPU: 50 C" in prompts[2]


def test_brain_reports_when_ollama_is_down_and_fixes_bad_moods():
    bridge = FakeBridge()
    brain = Brain(bridge)

    def broken(user):
        raise OSError("connection refused")

    brain._chat = broken
    assert brain.ask("fact", wait=True) is None
    assert bridge.said == [("My brain is offline. Is Ollama running?", "lonely")]

    brain._chat = lambda user: {"text": "Hello there.", "mood": "furious"}
    assert brain.ask("chatter", wait=True)["mood"] == "happy"


def test_brain_only_remarks_on_finished_sessions_occasionally():
    bridge = FakeBridge()
    brain = Brain(bridge)
    assert brain._unprompted_allowed() is False  # quiet right after start-up
    brain._last_unprompted -= bridge.cfg.quip_min_interval_s + 1
    assert brain._unprompted_allowed() is True
