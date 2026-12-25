#!/usr/bin/env python3
"""Check that a PNG has the expected size and is filled with one colour.

Standard library only. Reads 8-bit RGB or RGBA, non-interlaced PNGs.
"""
import argparse
import struct
import sys
import zlib


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def read_png(path):
    """Return (width, height, channels, rows) with rows as bytearrays."""
    with open(path, "rb") as handle:
        data = handle.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG file")

    pos, header, compressed = 8, None, bytearray()
    while pos + 8 <= len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            compressed += body
        pos += 12 + length

    if header is None:
        raise ValueError("missing IHDR")
    width, height, depth, colour_type, _, _, interlace = header
    if depth != 8 or colour_type not in (2, 6) or interlace != 0:
        raise ValueError("unsupported PNG layout")

    channels = 3 if colour_type == 2 else 4
    stride = width * channels
    raw = zlib.decompress(bytes(compressed))
    if len(raw) != height * (stride + 1):
        raise ValueError("wrong amount of image data")

    rows, previous = [], bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        kind = raw[start]
        row = bytearray(raw[start + 1:start + 1 + stride])
        if kind > 4:
            raise ValueError("unknown PNG filter")
        if kind:
            for i in range(stride):
                left = row[i - channels] if i >= channels else 0
                up = previous[i]
                corner = previous[i - channels] if i >= channels else 0
                if kind == 1:
                    row[i] = (row[i] + left) & 255
                elif kind == 2:
                    row[i] = (row[i] + up) & 255
                elif kind == 3:
                    row[i] = (row[i] + (left + up) // 2) & 255
                else:
                    row[i] = (row[i] + paeth(left, up, corner)) & 255
        rows.append(row)
        previous = row
    return width, height, channels, rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image")
    parser.add_argument("--size", required=True, help="WIDTHxHEIGHT")
    parser.add_argument("--color", required=True, help="R,G,B")
    parser.add_argument("--tolerance", type=int, default=2)
    args = parser.parse_args()

    want_width, want_height = (int(v) for v in args.size.lower().split("x"))
    want = [int(v) for v in args.color.split(",")]

    try:
        width, height, channels, rows = read_png(args.image)
    except (OSError, ValueError, zlib.error) as error:
        print(f"{args.image}: {error}")
        return 1

    if (width, height) != (want_width, want_height):
        print(f"{args.image}: size {width}x{height}, expected {args.size}")
        return 1

    for y, row in enumerate(rows):
        for channel in range(3):
            values = row[channel::channels]
            if (min(values) < want[channel] - args.tolerance
                    or max(values) > want[channel] + args.tolerance):
                print(f"{args.image}: row {y} is not the colour {args.color}")
                return 1

    print(f"{args.image}: {width}x{height}, colour {args.color}: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
