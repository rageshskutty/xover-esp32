"""Writes web/icon.png (192 x 192): the xover app icon, a knob with a level arc. Pure Python, no
dependencies, so the icon can be regenerated anywhere: python tools/make_icon.py"""
import math
import os
import struct
import zlib

SIZE = 192
SS = 3  # supersampling per axis
BG = (16, 18, 23)
ARC_BG = (52, 57, 66)
ACC = (47, 124, 246)
KNOB_IN = (74, 80, 92)
KNOB_OUT = (34, 38, 46)
MARK = (255, 255, 255)


def colour_at(x, y):
    c = SIZE / 2.0
    dx, dy = x - c, y - c
    r = math.hypot(dx, dy)
    ang = math.degrees(math.atan2(dx, -dy))  # 0 at top, clockwise
    if 58 <= r <= 72 and abs(ang) <= 135:
        return ACC if ang <= 60 else ARC_BG
    if r <= 48:
        t = min(1.0, math.hypot(x - (c - 14), y - (c - 16)) / 64.0)
        base = tuple(int(KNOB_IN[i] * (1 - t) + KNOB_OUT[i] * t) for i in range(3))
        # indicator: a short line from radius 22 to 40 at 60 degrees
        ux, uy = math.sin(math.radians(60)), -math.cos(math.radians(60))
        proj = dx * ux + dy * uy
        perp = abs(dx * uy - dy * ux)
        if 20 <= proj <= 42 and perp <= 4.5:
            return MARK
        return base
    return BG


def main():
    rows = []
    for py in range(SIZE):
        row = bytearray([0])
        for px in range(SIZE):
            acc = [0, 0, 0]
            for sy in range(SS):
                for sx in range(SS):
                    col = colour_at(px + (sx + 0.5) / SS, py + (sy + 0.5) / SS)
                    for i in range(3):
                        acc[i] += col[i]
            row += bytes(int(a / (SS * SS)) for a in acc)
        rows.append(bytes(row))
    raw = b"".join(rows)

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    out = os.path.join(os.path.dirname(__file__), "..", "web", "icon.png")
    with open(out, "wb") as fh:
        fh.write(png)
    print("wrote %s (%d bytes)" % (os.path.normpath(out), len(png)))


if __name__ == "__main__":
    main()
