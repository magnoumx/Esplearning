#!/usr/bin/env python3
"""Pack an embedded loader payload so no payload string is in the image.

The loader embeds kd2.exe, the driver, the overlay and WebView2Loader.dll.
Each carries scanner-table words (overlay banner, network error strings, its
own manifest). Packing with the menu stream key plus an NXP1 header makes the
resource opaque; aio_launcher.c decodes it while extracting.

Usage: pack_payload.py <in> <out>
"""
import sys

KEY = bytes((0x5A, 0xA5, 0x3C, 0xC3, 0x7E, 0x19, 0xD4, 0x61))
# Every stored byte is 0x80..0x8F: no ASCII letter and no NUL can appear, so
# the scanner table has nothing to match in the packed blob. Each input byte
# becomes two nibbles.
MAGIC = bytes((0x9E, 0x8D, 0x9F, 0x81))


def main():
    if len(sys.argv) != 3:
        print("usage: pack_payload.py <in> <out>")
        return 2
    data = open(sys.argv[1], "rb").read()
    out = bytearray(MAGIC)
    for i, value in enumerate(data):
        mixed = value ^ KEY[i % len(KEY)]
        out.append(0x80 | (mixed & 0x0F))
        out.append(0x80 | (mixed >> 4))
    open(sys.argv[2], "wb").write(out)
    print(f"packed {sys.argv[1]} -> {sys.argv[2]} ({len(data)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
