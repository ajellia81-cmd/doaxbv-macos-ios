#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Draw the app's default icon (a volleyball over a sunset sea) as a 1024x1024 PNG.

No game artwork is used. Put your own icon.png in the private repository to
replace it (see README)."""
import math
import struct
import sys
import zlib

SIZE = 1024


def mix(a, b, t):
    return tuple(int(round(x + (y - x) * t)) for x, y in zip(a, b))


def coverage(d, edge=1.2):
    """Antialiased coverage for a signed distance d (inside < 0), in pixels."""
    return max(0.0, min(1.0, 0.5 - d / edge))


def pixel(x, y):
    horizon = SIZE * 0.62
    if y < horizon:
        t = y / horizon
        colour = mix((255, 150, 90), (255, 214, 140), (t - 0.45) / 0.55) if t > 0.45 else mix((86, 120, 210), (255, 150, 90), t / 0.45)
    else:
        t = (y - horizon) / (SIZE - horizon)
        colour = mix((30, 110, 170), (10, 50, 100), t)
        wave = math.sin(x / SIZE * 9 + math.sin(x / SIZE * 23) * 0.8 + t * 70) * 0.5 + 0.5
        if wave > 0.93:
            colour = mix(colour, (180, 220, 240), (wave - 0.93) / 0.07 * 0.6)
    # The sun, low on the horizon.
    sd = math.hypot(x - SIZE * 0.5, y - horizon) - SIZE * 0.2
    if y < horizon:
        colour = mix(colour, (255, 236, 170), coverage(sd) * 0.9)
    # The ball.
    cx, cy, r = SIZE * 0.5, SIZE * 0.42, SIZE * 0.23
    bd = math.hypot(x - cx, y - cy) - r
    ball = coverage(bd)
    if ball > 0:
        u, v = (x - cx) / r, (y - cy) / r
        shade = 0.82 + 0.18 * max(0.0, 1 - math.hypot(u + 0.35, v + 0.35))
        base = (int(250 * shade), int(250 * shade), int(245 * shade))
        # Three seams: a vertical curve and two arcs.
        seams = [abs(math.hypot(u - 1.35, v) - 1.15), abs(math.hypot(u + 0.9, v + 1.25) - 1.25),
                 abs(math.hypot(u + 0.9, v - 1.25) - 1.25)]
        seam = coverage((min(seams) - 0.035) * r)
        ink = mix(base, (40, 90, 170), seam)
        colour = mix(colour, ink, ball)
        rim = coverage(abs(bd) - SIZE * 0.006)
        colour = mix(colour, (40, 90, 170), rim)
    return colour


def png(width, height, rows):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)
    raw = b"".join(b"\0" + bytes(row) for row in rows)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main():
    rows = []
    for y in range(SIZE):
        row = bytearray()
        for x in range(SIZE):
            row.extend(pixel(x + 0.5, y + 0.5))
        rows.append(row)
    with open(sys.argv[1], "wb") as f:
        f.write(png(SIZE, SIZE, rows))


if __name__ == "__main__":
    main()
