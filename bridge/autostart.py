"""Start the bridge at Windows login via a shortcut in the Startup folder.

    python -m bridge.autostart --install
    python -m bridge.autostart --remove

The shortcut runs `pythonw -m bridge` from this repository, so there is no
console window. Output goes to the log file (see bridge/__main__.py).
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SHORTCUT_NAME = "Desktop Buddy bridge.lnk"


def startup_folder() -> Path:
    return Path(os.environ["APPDATA"]) / "Microsoft" / "Windows" / "Start Menu" / "Programs" / "Startup"


def pythonw() -> Path:
    exe = Path(sys.executable)
    candidate = exe.with_name("pythonw.exe")
    return candidate if candidate.is_file() else exe


def install() -> Path:
    link = startup_folder() / SHORTCUT_NAME
    # PowerShell's WScript.Shell COM object is the standard way to write a .lnk.
    script = (
        "$s = (New-Object -ComObject WScript.Shell).CreateShortcut($env:BUDDY_LNK); "
        "$s.TargetPath = $env:BUDDY_EXE; $s.Arguments = '-m bridge'; "
        "$s.WorkingDirectory = $env:BUDDY_DIR; $s.WindowStyle = 7; "
        "$s.Description = 'Feeds the desktop buddy with GPU and Claude Code data'; $s.Save()"
    )
    env = {**os.environ, "BUDDY_LNK": str(link), "BUDDY_EXE": str(pythonw()), "BUDDY_DIR": str(REPO)}
    subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", script], check=True, env=env)
    return link


def remove() -> bool:
    link = startup_folder() / SHORTCUT_NAME
    if link.is_file():
        link.unlink()
        return True
    return False


def main() -> int:
    if sys.platform != "win32":
        print("Autostart is only implemented for Windows.")
        return 1
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--install", action="store_true")
    group.add_argument("--remove", action="store_true")
    args = parser.parse_args()
    if args.install:
        print(f"Created {install()}")
    else:
        print("Removed the startup shortcut." if remove() else "No startup shortcut found.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
