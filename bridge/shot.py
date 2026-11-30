"""Screenshot decoding: the firmware sends each 240x40 band as RLE + base64."""

from __future__ import annotations

import base64
import struct
import zlib


def decode_band(data_b64: str, width: int, height: int) -> bytes:
    """Decode one band to RGB888 bytes. RLE records are [run][colour hi][colour lo] (RGB565)."""
    raw = base64.b64decode(data_b64)
    out = bytearray()
    for i in range(0, len(raw) - 2, 3):
        run = raw[i]
        c = (raw[i + 1] << 8) | raw[i + 2]
        r5, g6, b5 = (c >> 11) & 0x1F, (c >> 5) & 0x3F, c & 0x1F
        out.extend(bytes(((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2))) * run)
    expected = width * height * 3
    if len(out) != expected:
        raise ValueError(f"band decoded to {len(out)} bytes, expected {expected}")
    return bytes(out)


class ShotCollector:
    """Assembles band messages into one RGB image."""

    def __init__(self) -> None:
        self.reset()

    def reset(self) -> None:
        self._bands: dict[int, bytes] = {}
        self._of = 0
        self.width = 0
        self._band_h = 0

    def add(self, msg: dict) -> bool:
        """Feed a {"t":"shot"} message. Returns True once every band has arrived."""
        if msg.get("band") == 0:
            self.reset()
        self._of = int(msg["of"])
        self.width = int(msg["w"])
        self._band_h = int(msg["h"])
        self._bands[int(msg["band"])] = decode_band(msg["data"], self.width, self._band_h)
        return len(self._bands) == self._of

    @property
    def height(self) -> int:
        return self._band_h * self._of

    def rgb(self) -> bytes:
        return b"".join(self._bands[i] for i in range(self._of))


def scale_rgb(rgb: bytes, width: int, height: int, factor: int) -> tuple[bytes, int, int]:
    """Nearest-neighbour upscale by an integer factor."""
    if factor <= 1:
        return rgb, width, height
    rows = []
    for y in range(height):
        row = rgb[y * width * 3 : (y + 1) * width * 3]
        wide = b"".join(row[x * 3 : x * 3 + 3] * factor for x in range(width))
        rows.append(wide * factor)
    return b"".join(rows), width * factor, height * factor


def png_bytes(rgb: bytes, width: int, height: int) -> bytes:
    """Minimal PNG encoder (8-bit RGB), standard library only."""

    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    stride = width * 3
    raw = b"".join(b"\x00" + rgb[y * stride : (y + 1) * stride] for y in range(height))
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 9))
        + chunk(b"IEND", b"")
    )
