"""An example add-on for Castlemist: a file as a picture, one dot for each byte.

Black is zero, blue is text, white is 255, and the rest goes from dark to light orange.
Needs nothing but Python's standard library.
"""
import json
import os
import struct
import sys
import zlib

WIDTH = 256
MOST = 256 * 2048  # of a larger file only the start is drawn


def colour(byte):
    if byte == 0:
        return bytes((0, 0, 0))
    if byte == 255:
        return bytes((255, 255, 255))
    if 32 <= byte < 127:
        return bytes((60, 110 + byte // 2, 255))
    return bytes((60 + byte * 3 // 4, 30 + byte // 2, 20))


def png(width, height, rows):
    """A PNG file of `rows`, each a line of red, green and blue bytes."""
    def block(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

    lines = b"".join(b"\0" + row for row in rows)
    return (b"\x89PNG\r\n\x1a\n" + block(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + block(b"IDAT", zlib.compress(lines)) + block(b"IEND", b""))


def main():
    with open(sys.argv[1], encoding="utf-8") as f:
        request = json.load(f)
    with open(request["file"], "rb") as f:
        data = f.read(MOST)
    if not data:
        sys.exit("This file is empty.")
    height = (len(data) + WIDTH - 1) // WIDTH
    data = data.ljust(WIDTH * height, b"\0")
    colours = [colour(b) for b in range(256)]
    rows = [b"".join(colours[b] for b in data[y * WIDTH:(y + 1) * WIDTH]) for y in range(height)]
    with open(os.path.join(request["answer"], "bytes.png"), "wb") as f:
        f.write(png(WIDTH, height, rows))


main()
