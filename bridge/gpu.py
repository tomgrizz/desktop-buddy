"""GPU telemetry from one long-running `nvidia-smi` process (one line per second)."""

from __future__ import annotations

import subprocess
import sys
import threading
import time
from dataclasses import asdict, dataclass

QUERY = "temperature.gpu,utilization.gpu,memory.used,memory.total,power.draw,fan.speed"


@dataclass
class GpuStats:
    temp: int | None = None        # deg C
    util: int | None = None        # %
    vram_used: int | None = None   # MiB
    vram_total: int | None = None  # MiB
    power: int | None = None       # W
    fan: int | None = None         # %

    def as_dict(self) -> dict:
        return {k: v for k, v in asdict(self).items() if v is not None}


def _num(text: str) -> int | None:
    try:
        return round(float(text))
    except ValueError:
        return None  # "[N/A]" and friends


def parse_line(line: str) -> GpuStats | None:
    """Parse one csv,noheader,nounits line. Returns None for anything unexpected."""
    parts = [p.strip() for p in line.split(",")]
    if len(parts) != 6:
        return None
    values = [_num(p) for p in parts]
    if values[0] is None:
        return None
    return GpuStats(*values)


class GpuMonitor:
    """Keeps `latest` up to date; restarts nvidia-smi if it exits."""

    def __init__(self, gpu_index: int = 0, interval_s: int = 1) -> None:
        self._cmd = [
            "nvidia-smi",
            f"--id={gpu_index}",
            f"--query-gpu={QUERY}",
            "--format=csv,noheader,nounits",
            f"--loop={interval_s}",
        ]
        self.latest: GpuStats | None = None
        self.updated_at = 0.0
        self._proc: subprocess.Popen | None = None
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, name="gpu", daemon=True)

    def start(self) -> None:
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        if self._proc and self._proc.poll() is None:
            self._proc.terminate()

    def fresh(self, max_age_s: float = 5.0) -> GpuStats | None:
        return self.latest if time.time() - self.updated_at <= max_age_s else None

    def _run(self) -> None:
        flags = subprocess.CREATE_NO_WINDOW if sys.platform == "win32" else 0
        while not self._stop.is_set():
            try:
                self._proc = subprocess.Popen(
                    self._cmd,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.DEVNULL,
                    text=True,
                    creationflags=flags,
                )
            except OSError:
                time.sleep(10)  # nvidia-smi missing: keep trying quietly
                continue
            assert self._proc.stdout is not None
            for line in self._proc.stdout:
                stats = parse_line(line)
                if stats:
                    self.latest = stats
                    self.updated_at = time.time()
                if self._stop.is_set():
                    break
            self._proc.wait()
            if not self._stop.is_set():
                time.sleep(2)
