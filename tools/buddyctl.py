"""Talk to the buddy directly over USB (the bridge must not be holding the port).

    python tools/buddyctl.py ports
    python tools/buddyctl.py listen --seconds 5
    python tools/buddyctl.py send '{"t":"ping"}'
    python tools/buddyctl.py tap 120 200
    python tools/buddyctl.py shot shots/home.png --scale 2
"""

from __future__ import annotations

import argparse
import json
import queue
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from serial.tools import list_ports  # noqa: E402

from bridge.serial_link import SerialLink  # noqa: E402
from bridge.shot import ShotCollector, png_bytes, scale_rgb  # noqa: E402


def connect(port: str | None, timeout: float = 5.0) -> tuple[SerialLink, "queue.Queue[dict]"]:
    inbox: "queue.Queue[dict]" = queue.Queue()
    link = SerialLink(on_message=inbox.put, port=port)
    link.start()
    deadline = time.time() + timeout
    while not link.connected:
        if time.time() > deadline:
            sys.exit("buddy not found: is it plugged in, and is the bridge stopped?")
        time.sleep(0.05)
    time.sleep(0.3)  # let a possible reset finish booting
    return link, inbox


def summarise(msg: dict) -> str:
    if msg.get("t") == "shot":
        return json.dumps({**msg, "data": f"<{len(msg.get('data', ''))} chars>"})
    return json.dumps(msg)


def cmd_ports(_args: argparse.Namespace) -> None:
    for p in list_ports.comports():
        vidpid = f"{p.vid:04X}:{p.pid:04X}" if p.vid is not None else "-"
        print(f"{p.device}  {vidpid}  {p.description}")


def cmd_listen(args: argparse.Namespace) -> None:
    link, inbox = connect(args.port)
    link.send({"t": "hello"})
    deadline = time.time() + args.seconds
    while time.time() < deadline:
        try:
            print(summarise(inbox.get(timeout=0.2)))
        except queue.Empty:
            pass
    link.stop()


def cmd_send(args: argparse.Namespace) -> None:
    link, inbox = connect(args.port)
    link.send(json.loads(args.json))
    deadline = time.time() + args.wait
    while time.time() < deadline:
        try:
            print(summarise(inbox.get(timeout=0.1)))
        except queue.Empty:
            pass
    link.stop()


def cmd_tap(args: argparse.Namespace) -> None:
    link, _ = connect(args.port)
    link.send({"t": "tap", "x": args.x, "y": args.y})
    time.sleep(0.3)
    link.stop()


def cmd_shot(args: argparse.Namespace) -> None:
    link, inbox = connect(args.port)
    for pre in args.pre or []:
        link.send(json.loads(pre))
        time.sleep(args.settle)
    link.send({"t": "shot"})
    collector = ShotCollector()
    deadline = time.time() + 20
    while time.time() < deadline:
        try:
            msg = inbox.get(timeout=0.2)
        except queue.Empty:
            continue
        if msg.get("t") == "shot" and collector.add(msg):
            rgb, w, h = scale_rgb(collector.rgb(), collector.width, collector.height, args.scale)
            out = Path(args.path)
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(png_bytes(rgb, w, h))
            print(f"saved {out} ({w}x{h})")
            link.stop()
            return
    link.stop()
    sys.exit("timed out waiting for the screenshot")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", help="COM port (default: auto-detect the CH340)")
    sub = parser.add_subparsers(dest="cmd", required=True)

    sub.add_parser("ports").set_defaults(fn=cmd_ports)

    p = sub.add_parser("listen")
    p.add_argument("--seconds", type=float, default=5)
    p.set_defaults(fn=cmd_listen)

    p = sub.add_parser("send")
    p.add_argument("json")
    p.add_argument("--wait", type=float, default=1.0)
    p.set_defaults(fn=cmd_send)

    p = sub.add_parser("tap")
    p.add_argument("x", type=int)
    p.add_argument("y", type=int)
    p.set_defaults(fn=cmd_tap)

    p = sub.add_parser("shot")
    p.add_argument("path")
    p.add_argument("--scale", type=int, default=1)
    p.add_argument("--pre", action="append", help="JSON message to send first (repeatable)")
    p.add_argument("--settle", type=float, default=0.4, help="seconds to wait after each --pre message")
    p.set_defaults(fn=cmd_shot)

    args = parser.parse_args()
    args.fn(args)


if __name__ == "__main__":
    main()
