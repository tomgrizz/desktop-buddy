"""Connect Claude Code to the bridge by editing ~/.claude/settings.json.

    python -m bridge.install_hooks              show what would change
    python -m bridge.install_hooks --apply      make the change (a backup is written first)
    python -m bridge.install_hooks --uninstall  remove everything this script added

Adds, alongside whatever is already there:
  * hooks for SessionStart, UserPromptSubmit, Stop, Notification and SessionEnd that
    post the event to the bridge in the background (silent if the bridge is not running)
  * a status line command that reports usage limits to the bridge - only if no
    status line is configured already
"""

from __future__ import annotations

import argparse
import copy
import json
import sys
import time
from pathlib import Path

SETTINGS = Path.home() / ".claude" / "settings.json"
PORT = 8765
MARKER = f"127.0.0.1:{PORT}/hook"
EVENTS = ["SessionStart", "UserPromptSubmit", "Stop", "Notification", "SessionEnd"]

# curl is on PATH in Git Bash (which Claude Code uses for hooks on Windows) and in
# Windows itself. --data-binary @- forwards the hook's JSON from stdin unchanged.
HOOK_COMMAND = (
    f"curl -s -m 2 -X POST -H 'Content-Type: application/json' --data-binary @- "
    f"http://{MARKER} >/dev/null 2>&1 || true"
)


def statusline_command() -> str:
    script = Path(__file__).with_name("statusline.py").resolve()
    python = Path(sys.executable).resolve()
    return f'"{python.as_posix()}" -S -B "{script.as_posix()}"'


def is_ours(entry: dict) -> bool:
    return any(MARKER in str(h.get("command", "")) for h in entry.get("hooks", []) if isinstance(h, dict))


def install(settings: dict) -> tuple[dict, list[str]]:
    new = copy.deepcopy(settings)
    notes: list[str] = []
    hooks = new.setdefault("hooks", {})
    for event in EVENTS:
        entries = hooks.setdefault(event, [])
        if any(is_ours(e) for e in entries if isinstance(e, dict)):
            continue
        entries.append({"hooks": [{"type": "command", "command": HOOK_COMMAND, "async": True, "timeout": 5}]})
        notes.append(f"add {event} hook")

    current = new.get("statusLine")
    if current is None:
        new["statusLine"] = {"type": "command", "command": statusline_command()}
        notes.append("add status line (model | context % | 5h % | 7d %)")
    elif "statusline.py" in str(current.get("command", "")) and "bridge" in str(current.get("command", "")):
        if current.get("command") != statusline_command():
            current["command"] = statusline_command()
            notes.append("update status line path")
    else:
        notes.append("KEEP your existing status line (usage limits will not reach the buddy)")
    return new, notes


def uninstall(settings: dict) -> tuple[dict, list[str]]:
    new = copy.deepcopy(settings)
    notes: list[str] = []
    hooks = new.get("hooks", {})
    for event in list(hooks):
        kept = [e for e in hooks[event] if not (isinstance(e, dict) and is_ours(e))]
        if len(kept) != len(hooks[event]):
            notes.append(f"remove {event} hook")
        if kept:
            hooks[event] = kept
        else:
            del hooks[event]
    if "hooks" in new and not new["hooks"]:
        del new["hooks"]
    current = new.get("statusLine") or {}
    if "statusline.py" in str(current.get("command", "")) and "bridge" in str(current.get("command", "")):
        del new["statusLine"]
        notes.append("remove status line")
    return new, notes


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--apply", action="store_true", help="write the change")
    parser.add_argument("--uninstall", action="store_true", help="remove the buddy's hooks and status line")
    parser.add_argument("--settings", type=Path, default=SETTINGS, help=argparse.SUPPRESS)
    args = parser.parse_args()

    path: Path = args.settings
    text = path.read_text(encoding="utf-8") if path.is_file() else "{}"
    try:
        settings = json.loads(text)
    except ValueError as exc:
        print(f"{path} is not valid JSON ({exc}); not touching it.")
        return 1

    new, notes = (uninstall if args.uninstall else install)(settings)
    if new == settings:
        print("Nothing to change." if not notes else "\n".join(notes))
        return 0
    for note in notes:
        print(" -", note)

    if not (args.apply or args.uninstall):
        print(f"\nDry run. Re-run with --apply to write {path}")
        return 0

    if path.is_file():
        backup = path.with_name(f"{path.name}.buddy-backup-{time.strftime('%Y%m%d-%H%M%S')}")
        backup.write_text(text, encoding="utf-8")
        print(f"Backup: {backup}")
    path.write_text(json.dumps(new, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"Wrote {path}. New Claude Code sessions will pick this up.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
