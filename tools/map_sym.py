#!/usr/bin/env python3
"""Symbolize section-1 offsets against a .map file.

Usage: py -3 map_sym.py <file.map> <offset-hex> [<offset-hex> ...]
Prints the nearest symbol at or below each offset in section 0001 (.text).
"""
import sys

def load(path):
    rows = []
    with open(path, "r", errors="replace") as f:
        for line in f:
            parts = line.split(None, 3)
            if len(parts) >= 3 and ":" in parts[0]:
                sec, off = parts[0].split(":", 1)
                if sec != "0001":
                    continue
                try:
                    rows.append((int(off, 16), parts[1]))
                except ValueError:
                    continue
    rows.sort()
    return rows

def resolve(rows, target):
    best = None
    for off, name in rows:
        if off <= target:
            best = (off, name)
        else:
            break
    return best

def main():
    rows = load(sys.argv[1])
    for arg in sys.argv[2:]:
        target = int(arg, 16)
        hit = resolve(rows, target)
        if hit:
            off, name = hit
            print(f"0x{target:x} -> +0x{target-off:x}  {name[:120]}")
        else:
            print(f"0x{target:x} -> (nothing at or below)")

if __name__ == "__main__":
    main()
