"""Capture a contact sheet of the buddy's moods and panels (development aid).

    python tools/gallery.py shots/gallery.png

Talks to the buddy directly, so stop the bridge first. Sends fake stats so the
screens have data, forces each mood in turn and stitches the screenshots.
"""

from __future__ import annotations

import queue
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from bridge.serial_link import SerialLink  # noqa: E402
from bridge.shot import ShotCollector, png_bytes  # noqa: E402

W, H = 240, 320

STATS = {
    "t": "stats",
    "gpu": {"temp": 43, "util": 12, "vram_used": 1391, "vram_total": 32607, "power": 27, "fan": 0},
    "cl": {"h5": 34, "h5_min": 127, "d7": 12, "d7_min": 5900, "tok": 226158, "out": 83571},
    "idle": 3,
    "clk": "10:42",
}
SESSIONS = {
    "t": "sessions",
    "list": [
        {"id": "a", "name": "desktop-buddy", "state": "working", "alert": False},
        {"id": "b", "name": "website-redesign", "state": "done", "alert": False},
        {"id": "c", "name": "api-server", "state": "idle", "alert": False},
    ],
}

# (label, messages to send, seconds to let the animation settle)
SCENES = [
    ("idle", [{"t": "mood", "m": "idle", "ms": 4000}], 1.0),
    ("happy", [{"t": "mood", "m": "happy", "ms": 4000}], 1.0),
    ("thinking", [{"t": "mood", "m": "thinking", "ms": 4000}], 1.0),
    ("working", [{"t": "mood", "m": "working", "ms": 4000}], 1.0),
    ("celebrate", [{"t": "mood", "m": "celebrate", "ms": 4000}], 1.3),
    ("needsyou", [{"t": "mood", "m": "needsyou", "ms": 4000}], 1.0),
    ("hot", [{"t": "mood", "m": "hot", "ms": 5000}], 2.2),
    ("asleep", [{"t": "mood", "m": "asleep", "ms": 5000}], 2.0),
    ("tickled", [{"t": "mood", "m": "tickled", "ms": 4000}], 0.5),
    ("annoyed", [{"t": "mood", "m": "annoyed", "ms": 4000}], 1.0),
    ("lonely", [{"t": "mood", "m": "lonely", "ms": 4000}], 1.0),
    ("bubble", [{"t": "say", "text": "Your GPU is idling at 43 degrees. I have seen warmer cups of tea. Shall we give it something to do?"}], 3.5),
    ("menu", [{"t": "mood", "m": "idle", "ms": 3000}, {"t": "panel", "p": 2}], 0.6),
    ("sessions", [{"t": "panel", "p": 3}], 0.6),
    ("settings", [{"t": "panel", "p": 4}], 0.6),
    ("home", [{"t": "panel", "p": 0}], 0.6),
]


def main() -> None:
    out = Path(sys.argv[1] if len(sys.argv) > 1 else "shots/gallery.png")
    only = set(sys.argv[2:])
    scenes = [s for s in SCENES if not only or s[0] in only]

    inbox: "queue.Queue[dict]" = queue.Queue()
    link = SerialLink(on_message=inbox.put)
    link.start()
    deadline = time.time() + 5
    while not link.connected:
        if time.time() > deadline:
            sys.exit("buddy not found (is the bridge holding the port?)")
        time.sleep(0.05)
    time.sleep(0.3)

    def feed() -> None:
        link.send(STATS)
        link.send(SESSIONS)

    def wait(seconds: float) -> None:
        end = time.time() + seconds
        while time.time() < end:
            feed()  # keep the link "alive" so the buddy is not lonely
            time.sleep(min(0.5, max(0.0, end - time.time())))

    def shot() -> bytes:
        while not inbox.empty():
            inbox.get_nowait()
        collector = ShotCollector()
        link.send({"t": "shot"})
        end = time.time() + 15
        while time.time() < end:
            try:
                msg = inbox.get(timeout=0.2)
            except queue.Empty:
                continue
            if msg.get("t") == "shot" and collector.add(msg):
                return collector.rgb()
        sys.exit("timed out waiting for a screenshot")

    feed()
    frames = []
    for label, messages, settle in scenes:
        for m in messages:
            link.send(m)
        wait(settle)
        frames.append(shot())
        print("captured", label)
    link.send({"t": "mood", "m": ""})
    link.send({"t": "panel", "p": 0})
    link.send({"t": "ping"})
    time.sleep(0.3)
    while not inbox.empty():
        msg = inbox.get_nowait()
        if msg.get("t") == "pong":
            print("pong:", msg)
    link.stop()

    # Stitch into a grid, 4 across, with a 6 px gutter.
    cols = min(4, len(frames))
    rows = (len(frames) + cols - 1) // cols
    gut = 6
    sheet_w, sheet_h = cols * W + (cols + 1) * gut, rows * H + (rows + 1) * gut
    sheet = bytearray(bytes((40, 44, 52)) * (sheet_w * sheet_h))
    for i, rgb in enumerate(frames):
        ox = gut + (i % cols) * (W + gut)
        oy = gut + (i // cols) * (H + gut)
        for y in range(H):
            start = ((oy + y) * sheet_w + ox) * 3
            sheet[start : start + W * 3] = rgb[y * W * 3 : (y + 1) * W * 3]
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(png_bytes(bytes(sheet), sheet_w, sheet_h))
    print(f"saved {out} ({sheet_w}x{sheet_h})")


if __name__ == "__main__":
    main()
