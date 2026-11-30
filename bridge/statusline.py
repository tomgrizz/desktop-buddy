"""Claude Code status line command.

Claude Code pipes session JSON to this script after each reply. It forwards the
usage-limit numbers to the bridge (nothing else leaves the process) and prints
one compact line for the terminal. Standard library only, and it must stay
fast and silent if the bridge is not running.
"""

from __future__ import annotations

import http.client
import json
import os
import sys

BRIDGE_PORT = int(os.environ.get("BUDDY_PORT", "8765"))


def main() -> None:
    try:
        data = json.loads(sys.stdin.buffer.read() or b"{}")
    except ValueError:
        data = {}
    if not isinstance(data, dict):
        data = {}

    limits = data.get("rate_limits")
    if isinstance(limits, dict):
        try:
            conn = http.client.HTTPConnection("127.0.0.1", BRIDGE_PORT, timeout=0.3)
            conn.request(
                "POST", "/statusline", body=json.dumps({"rate_limits": limits}),
                headers={"Content-Type": "application/json"},
            )
            conn.getresponse().read()
            conn.close()
        except OSError:
            pass  # bridge not running

    parts = []
    model = (data.get("model") or {}).get("display_name")
    if model:
        parts.append(str(model))
    ctx = (data.get("context_window") or {}).get("used_percentage")
    if isinstance(ctx, (int, float)):
        parts.append(f"ctx {round(ctx)}%")
    if isinstance(limits, dict):
        for key, label in (("five_hour", "5h"), ("seven_day", "7d")):
            pct = (limits.get(key) or {}).get("used_percentage")
            if isinstance(pct, (int, float)):
                parts.append(f"{label} {round(pct)}%")
    sys.stdout.write(" | ".join(parts))


if __name__ == "__main__":
    main()
