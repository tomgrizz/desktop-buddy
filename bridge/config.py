"""Bridge settings: defaults here, overrides in bridge/config.local.toml (not committed)."""

from __future__ import annotations

import tomllib
from dataclasses import dataclass, fields
from pathlib import Path

LOCAL_FILE = Path(__file__).with_name("config.local.toml")


@dataclass
class Config:
    serial_port: str = ""           # "" = auto-detect the CH340
    http_host: str = "127.0.0.1"    # local only; hooks and the status line post here
    http_port: int = 8765

    gpu_index: int = 0
    gpu_hot_c: int = 80             # buddy starts sweating
    gpu_busy_util: int = 50         # buddy looks busy

    limit_warn_pct: int = 80        # Claude usage limit warning

    idle_dim_s: int = 600           # no keyboard/mouse for this long -> buddy naps

    ollama_url: str = "http://127.0.0.1:11434"
    ollama_model: str = "gemma3:4b" # "" = brain disabled
    ollama_keep_alive: str = "2m"   # how long the model stays in VRAM after a reply
    quip_min_interval_s: int = 1200 # at most one LLM remark about a finished session per this long
    chatter_interval_s: int = 2700  # unprompted remark this often while you are at the PC (0 = never)


def load(path: Path = LOCAL_FILE) -> Config:
    cfg = Config()
    if path.is_file():
        with path.open("rb") as fh:
            data = tomllib.load(fh)
        known = {f.name: f.type for f in fields(Config)}
        for key, value in data.items():
            if key not in known:
                raise ValueError(f"{path.name}: unknown setting '{key}'")
            if not isinstance(value, type(getattr(cfg, key))):
                raise ValueError(f"{path.name}: '{key}' should be {type(getattr(cfg, key)).__name__}")
            setattr(cfg, key, value)
    return cfg
