"""USB serial link to the buddy: one JSON object per line, both directions.

The link finds the board by its CH340 USB id, opens the port without pulsing
DTR/RTS (which would reset the ESP32), and reconnects after an unplug.
"""

from __future__ import annotations

import json
import threading
import time
from typing import Callable

import serial
from serial.tools import list_ports

DEFAULT_BAUD = 460800  # keep in sync with LINK_BAUD in src/config.h
CH340_IDS = {(0x1A86, 0x7523), (0x1A86, 0x55D4)}


def find_port(preferred: str | None = None) -> str | None:
    """Return the buddy's COM port, or None if it is not plugged in."""
    ports = list(list_ports.comports())
    if preferred:
        return preferred if any(p.device == preferred for p in ports) else None
    for p in ports:
        if (p.vid, p.pid) in CH340_IDS:
            return p.device
    return None


def open_port(port: str, baud: int = DEFAULT_BAUD) -> serial.Serial:
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 0.1
    ser.write_timeout = 2
    # Both lines de-asserted before opening, so the auto-reset circuit stays idle.
    ser.dtr = False
    ser.rts = False
    ser.open()
    return ser


class SerialLink:
    """Background reader/writer with automatic reconnect."""

    def __init__(
        self,
        on_message: Callable[[dict], None],
        on_connect: Callable[[], None] | None = None,
        on_disconnect: Callable[[], None] | None = None,
        port: str | None = None,
        baud: int = DEFAULT_BAUD,
    ) -> None:
        self._on_message = on_message
        self._on_connect = on_connect
        self._on_disconnect = on_disconnect
        self._preferred = port
        self._baud = baud
        self._ser: serial.Serial | None = None
        self._write_lock = threading.Lock()
        self._stop = threading.Event()
        self._paused = threading.Event()
        self._thread = threading.Thread(target=self._run, name="serial-link", daemon=True)
        self.port_name: str | None = None

    @property
    def connected(self) -> bool:
        return self._ser is not None

    def start(self) -> None:
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        self._close()

    def pause(self) -> None:
        """Release the COM port (e.g. so firmware can be flashed)."""
        self._paused.set()
        self._close()

    def resume(self) -> None:
        self._paused.clear()

    def send(self, message: dict) -> bool:
        ser = self._ser
        if ser is None:
            return False
        data = (json.dumps(message, separators=(",", ":"), ensure_ascii=True) + "\n").encode("ascii")
        try:
            with self._write_lock:
                ser.write(data)
            return True
        except (serial.SerialException, OSError):
            self._close()
            return False

    def _close(self) -> None:
        ser, self._ser = self._ser, None
        if ser is not None:
            try:
                ser.close()
            except Exception:
                pass
            if self._on_disconnect:
                self._on_disconnect()

    def _run(self) -> None:
        while not self._stop.is_set():
            if self._paused.is_set():
                time.sleep(0.2)
                continue
            port = find_port(self._preferred)
            if port is None:
                time.sleep(1.0)
                continue
            try:
                ser = open_port(port, self._baud)
            except (serial.SerialException, OSError):
                time.sleep(1.0)
                continue
            self._ser = ser
            self.port_name = port
            if self._on_connect:
                self._on_connect()
            self._read_loop(ser)

    def _read_loop(self, ser: serial.Serial) -> None:
        buf = bytearray()
        while not self._stop.is_set() and self._ser is ser:
            try:
                chunk = ser.read(4096)
            except (serial.SerialException, OSError, TypeError):
                break
            if not chunk:
                continue
            buf.extend(chunk)
            while True:
                nl = buf.find(b"\n")
                if nl < 0:
                    break
                line = bytes(buf[:nl]).strip()
                del buf[: nl + 1]
                if not line.startswith(b"{"):
                    continue  # boot-ROM chatter or noise
                try:
                    msg = json.loads(line)
                except ValueError:
                    continue
                if isinstance(msg, dict):
                    try:
                        self._on_message(msg)
                    except Exception as exc:  # a handler bug must not kill the link
                        print(f"[serial] handler error: {exc!r}")
            if len(buf) > 1_000_000:
                buf.clear()
        if self._ser is ser:
            self._close()
