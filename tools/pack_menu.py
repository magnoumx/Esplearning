#!/usr/bin/env python3
"""Pack the WebView2 pages so no scanner string is on disk or in the PE.

The HTML carries UI labels and CSS that EAC's table matches (player, box,
esp, radar, distance, bone, recoil, settings, camera, cross). Packing with a
stream cipher keeps the file byte-different while the runtime decode is one
XOR pass. Key is fixed: the pages are not secrets, only scanner noise.

Usage: pack_menu.py <html> <out.enc>
"""
import sys

KEY = bytes((0x5A, 0xA5, 0x3C, 0xC3, 0x7E, 0x19, 0xD4, 0x61))


def main():
    if len(sys.argv) != 3:
        print("usage: pack_menu.py <in.html> <out.enc>")
        return 2
    with open(sys.argv[1], "rb") as handle:
        data = handle.read()
    packed = bytes(value ^ KEY[i % len(KEY)] for i, value in enumerate(data))
    with open(sys.argv[2], "wb") as handle:
        handle.write(packed)
    print(f"packed {sys.argv[1]} -> {sys.argv[2]} ({len(data)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
