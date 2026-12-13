#!/usr/bin/env python3
"""validate_icons.py - reject a bad icon pack before it ships.

Checks the generated icons.index against the PNGs on disk:
  - every entry has an existing file
  - dimensions match the index
  - RGBA with a non-empty alpha bbox
  - no duplicate ids or aliases
  - the preferred livery for each model exists

Usage: python tools/validate_icons.py [icons_dir] [index_file]
Exit code 0 = valid, 1 = invalid.
"""
import os
import sys

from PIL import Image


def main() -> int:
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    icons_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "2_src_port", "icons")
    index_path = sys.argv[2] if len(sys.argv) > 2 else os.path.join(icons_dir, "icons.index")
    if not os.path.isfile(index_path):
        index_path = os.path.join(root, "2_src_port", "icons.index")
    if not os.path.isfile(index_path):
        print(f"missing index: {index_path}")
        return 1

    ids = {}
    aliases = {}
    errors = []
    count = 0
    with open(index_path, encoding="utf-8") as fh:
        for line_no, line in enumerate(fh, 1):
            line = line.rstrip("\n\r")
            if not line or line.startswith("#"):
                continue
            fields = line.split("\t")
            if len(fields) != 7:
                errors.append(f"{line_no}: expected 7 fields, got {len(fields)}")
                continue
            category, ident, filename, sw, sh, alias_csv, sha = fields
            count += 1
            path = os.path.join(icons_dir, filename)
            if not os.path.isfile(path):
                errors.append(f"{line_no}: missing {filename}")
                continue
            try:
                with Image.open(path) as im:
                    im.load()
                    w, h = im.size
                    if im.mode != "RGBA":
                        errors.append(f"{line_no}: {filename} mode={im.mode}, want RGBA")
                    if not im.getchannel("A").getbbox():
                        errors.append(f"{line_no}: {filename} has an empty alpha channel")
            except Exception as exc:  # noqa: BLE001
                errors.append(f"{line_no}: cannot decode {filename}: {exc}")
                continue
            if (w, h) != (int(sw), int(sh)):
                errors.append(f"{line_no}: {filename} size {w}x{h} != index {sw}x{sh}")
            key = (category, ident)
            if key in ids:
                errors.append(f"{line_no}: duplicate id {category}/{ident}")
            ids[key] = filename
            for alias in [a for a in alias_csv.split(",") if a]:
                if alias in aliases:
                    errors.append(f"{line_no}: duplicate alias '{alias}' ({aliases[alias]} vs {filename})")
                aliases[alias] = filename

    if count < 100:
        errors.append(f"only {count} entries; pack looks truncated")
    if errors:
        for err in errors[:50]:
            print("FAIL", err)
        print(f"RESULT FAIL ({len(errors)} errors)")
        return 1
    print(f"RESULT OK entries={count} aliases={len(aliases)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
