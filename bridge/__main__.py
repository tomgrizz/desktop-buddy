"""Run the bridge:  python -m bridge

Logs go to the console (when there is one) and to
%LOCALAPPDATA%\\desktop-buddy\\bridge.log.
"""

from __future__ import annotations

import logging
import os
import sys
from logging.handlers import RotatingFileHandler
from pathlib import Path

from . import config as config_mod
from .app import Bridge
from .server import start_server


def log_path() -> Path:
    base = Path(os.environ.get("LOCALAPPDATA") or Path.home() / ".local" / "state")
    return base / "desktop-buddy" / "bridge.log"


def setup_logging() -> None:
    fmt = logging.Formatter("%(asctime)s %(name)s: %(message)s", datefmt="%Y-%m-%d %H:%M:%S")
    root = logging.getLogger()
    root.setLevel(logging.INFO)
    path = log_path()
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        handler: logging.Handler = RotatingFileHandler(path, maxBytes=500_000, backupCount=2, encoding="utf-8")
        handler.setFormatter(fmt)
        root.addHandler(handler)
    except OSError:
        pass
    if sys.stderr is not None:  # None under pythonw (no console)
        console = logging.StreamHandler()
        console.setFormatter(fmt)
        root.addHandler(console)


def main() -> int:
    setup_logging()
    log = logging.getLogger("bridge")
    try:
        cfg = config_mod.load()
    except ValueError as exc:
        log.error("%s", exc)
        return 2

    bridge = Bridge(cfg)
    try:
        server = start_server(bridge)
    except OSError as exc:
        log.error("cannot listen on %s:%d (%s) - is the bridge already running?", cfg.http_host, cfg.http_port, exc)
        return 1

    log.info("bridge starting (brain: %s)", cfg.ollama_model or "off")
    bridge.start()
    try:
        bridge.run_forever()
    except KeyboardInterrupt:
        pass
    except Exception:
        log.exception("bridge crashed")
        return 1
    finally:
        bridge.stop()
        server.shutdown()
    return 0


if __name__ == "__main__":
    sys.exit(main())
