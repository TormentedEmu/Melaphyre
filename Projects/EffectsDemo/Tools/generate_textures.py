#!/usr/bin/env python3
"""Generates the EffectsDemo's particle textures (white images whose alpha is the shape; particles tint them).

    python Projects/EffectsDemo/Tools/generate_textures.py <output folder>

FireSheet.png: a 4 x 4 flipbook (64 x 64 cells) of a flickering flame tongue, for texture sheet animation.
SmokePuff.png: one 128 x 128 cloudy puff. Deterministic: the same files every run (no randomness, only
hashed lattice noise). The project imports them with asset.import (SpriteMode Grid for the sheet).
"""

from __future__ import annotations

import math
import pathlib
import struct
import sys
import zlib


def write_png(path: pathlib.Path, width: int, height: int, rgba: bytearray) -> None:
    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    rows = bytearray()
    for y in range(height):
        rows.append(0)
        rows += rgba[y * width * 4:(y + 1) * width * 4]
    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


def lattice(x: int, y: int, seed: int) -> float:
    h = (x * 374761393 + y * 668265263 + seed * 2147483647) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0


def noise(x: float, y: float, seed: int) -> float:
    x0, y0 = math.floor(x), math.floor(y)
    fx, fy = x - x0, y - y0
    sx, sy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    a = lattice(x0, y0, seed) + (lattice(x0 + 1, y0, seed) - lattice(x0, y0, seed)) * sx
    b = lattice(x0, y0 + 1, seed) + (lattice(x0 + 1, y0 + 1, seed) - lattice(x0, y0 + 1, seed)) * sx
    return a + (b - a) * sy


def fbm(x: float, y: float, seed: int) -> float:
    total, amplitude, frequency = 0.0, 0.5, 1.0
    for octave in range(4):
        total += amplitude * noise(x * frequency, y * frequency, seed + octave * 17)
        amplitude *= 0.5
        frequency *= 2.0
    return total


def smoothstep(edge0: float, edge1: float, x: float) -> float:
    t = min(max((x - edge0) / (edge1 - edge0), 0.0), 1.0)
    return t * t * (3 - 2 * t)


def flame(u: float, v: float, frame: int) -> float:
    """Alpha of a flame tongue at cell coordinates u, v in [0, 1] (v = 0 at the top)."""
    height = 1.0 - v  # 0 at the bottom
    phase = frame / 16.0 * 2.0 * math.pi
    sway = 0.035 * math.sin(phase + height * 5.0) * height
    # A teardrop: round and wide low down, pinched to a point at the top.
    width = 0.3 * math.sin(math.pi * min(height * 0.9 + 0.1, 1.0)) ** 0.5 * (1.0 - height) ** 0.35 + 0.01
    distance = abs(u - 0.5 - sway) / max(width, 1e-3)
    body = 1.0 - smoothstep(0.5, 1.0, distance)
    turbulence = fbm(u * 5.0, (v + frame * 0.11) * 5.0, 7)
    tip = smoothstep(0.98, 0.55, height + (turbulence - 0.5) * 0.25)
    base = smoothstep(0.02, 0.2, height)
    return max(0.0, min(1.0, body * tip * base * (0.8 + 0.4 * turbulence)))


def make_fire_sheet() -> tuple[int, int, bytearray]:
    cell, columns = 64, 4
    size = cell * columns
    pixels = bytearray(size * size * 4)
    for frame in range(16):
        cx, cy = (frame % columns) * cell, (frame // columns) * cell
        for y in range(cell):
            for x in range(cell):
                alpha = flame((x + 0.5) / cell, (y + 0.5) / cell, frame)
                offset = ((cy + y) * size + cx + x) * 4
                pixels[offset:offset + 4] = bytes((255, 255, 255, int(alpha * 255 + 0.5)))
    return size, size, pixels


def make_smoke_puff() -> tuple[int, int, bytearray]:
    size = 128
    pixels = bytearray(size * size * 4)
    for y in range(size):
        for x in range(size):
            u, v = (x + 0.5) / size * 2 - 1, (y + 0.5) / size * 2 - 1
            radius = math.sqrt(u * u + v * v)
            cloud = fbm(u * 3.0 + 10.0, v * 3.0 + 10.0, 3)
            falloff = 1.0 - smoothstep(0.35, 1.0, radius + (cloud - 0.5) * 0.45)
            alpha = max(0.0, min(1.0, falloff * (0.55 + 0.6 * cloud)))
            offset = (y * size + x) * 4
            pixels[offset:offset + 4] = bytes((255, 255, 255, int(alpha * 255 + 0.5)))
    return size, size, pixels


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    output = pathlib.Path(sys.argv[1])
    output.mkdir(parents=True, exist_ok=True)
    width, height, pixels = make_fire_sheet()
    write_png(output / "FireSheet.png", width, height, pixels)
    width, height, pixels = make_smoke_puff()
    write_png(output / "SmokePuff.png", width, height, pixels)
    print(f"wrote FireSheet.png and SmokePuff.png to {output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
