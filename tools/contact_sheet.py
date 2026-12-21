#!/usr/bin/env python3
"""Tile lifesim's layout renders into one compressed PNG (stdlib only).

    .pio/sim/lifesim --layouts out/layouts
    python3 tools/contact_sheet.py out/layouts docs/layouts.png

lifesim writes uncompressed (stored-deflate) PNGs to stay dependency-free;
this decodes them, lays the 1..12-seat screens out 4 x 3 and writes the sheet
with real compression so it is cheap to commit.
"""
import glob
import os
import struct
import sys
import zlib


def read_png(path):
    with open(path, "rb") as f:
        data = f.read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", path
    pos, idat, w, h = 8, b"", 0, 0
    while pos < len(data):
        n, = struct.unpack(">I", data[pos:pos + 4])
        typ = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + n]
        if typ == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
            assert depth == 8 and ctype == 2, "8-bit RGB only"
        elif typ == b"IDAT":
            idat += body
        pos += 12 + n
    raw = zlib.decompress(idat)
    rows = []
    stride = 3 * w
    for y in range(h):
        line = raw[y * (stride + 1):(y + 1) * (stride + 1)]
        assert line[0] == 0, "filter 0 only"
        rows.append(line[1:])
    return w, h, rows


def write_png(path, w, h, rows):
    def chunk(t, b):
        return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + r for r in rows)
    out = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    out += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(out)


def main():
    src, dst = sys.argv[1], sys.argv[2]
    files = sorted(glob.glob(os.path.join(src, "seats-*.png")))
    if not files:
        sys.exit(f"no seats-*.png in {src}")
    tiles = [read_png(f) for f in files]
    tw, th = tiles[0][0], tiles[0][1]
    gap, cols = 12, 4
    nrows = (len(tiles) + cols - 1) // cols
    W, H = cols * tw + (cols + 1) * gap, nrows * th + (nrows + 1) * gap
    bg = bytes((40, 40, 48))
    sheet = [bytearray(bg * W) for _ in range(H)]
    for i, (_, _, rows) in enumerate(tiles):
        x0 = gap + (i % cols) * (tw + gap)
        y0 = gap + (i // cols) * (th + gap)
        for y, r in enumerate(rows):
            sheet[y0 + y][3 * x0:3 * (x0 + tw)] = r
    write_png(dst, W, H, [bytes(r) for r in sheet])
    print(f"{dst}: {len(tiles)} screens, {W}x{H}, {os.path.getsize(dst)} bytes")


if __name__ == "__main__":
    main()
