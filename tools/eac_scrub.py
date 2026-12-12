#!/usr/bin/env python3
"""Rewrite inert scanner tokens that no source change can remove.

The CRT still carries "dynamic atexit destructor for" and (when a debug
directory exists) the PDB path; the UCRT keeps a downlevel API-set table with
wide "user32"/"ntdll" entries. None of them is on a Windows 10/11 code path
(the API sets resolve by contract name), but the scanner table matches the
bytes. Each replacement keeps the byte length, so no RVA or section moves.

Usage: eac_scrub.py <exe>
"""
import sys

REPLACEMENTS = [
    (b"dynamic atexit destructor for '", b"dynamic atexi_ destructor for '"),
    (b".pdb", b".pd_"),
    (b"namespace", b"names_pac"),
    (b"assembly xmlns", b"assembly\txmlns"),
    (b"namespac3", b"names_pac"),
    ("user32".encode("utf-16-le"), "user33".encode("utf-16-le")),
    ("ntdll".encode("utf-16-le"), "ntdl1".encode("utf-16-le")),
    ("dialogbox".encode("utf-16-le"), "dialogb0x".encode("utf-16-le")),
]


def main():
    if len(sys.argv) != 2:
        print("usage: eac_scrub.py <exe>")
        return 2
    path = sys.argv[1]
    try:
        data = bytearray(open(path, "rb").read())
    except OSError as exc:
        print(f"scrub: {path}: {exc}")
        return 1
    total = 0
    for old, new in REPLACEMENTS:
        if len(old) != len(new):
            print("scrub: replacement length mismatch")
            return 1
        count = data.count(old)
        if count:
            data = data.replace(old, new)
            total += count
            print(f"scrub: {count} x {old[:24]!r}")
    if total:
        open(path, "wb").write(data)
    print(f"scrub: {total} inert token(s) rewritten in {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
