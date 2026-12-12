#!/usr/bin/env python3
"""Regenerate the RR_SF_* IL2CPP metadata-usage slots from an Il2CppDumper script.json.

The runtime stores each type's Il2CppClass* in a metadata-usage slot whose RVA
is listed as ScriptMetadata[].Address (the entry named "<FQN>_TypeInfo"). Game
updates shift these slots, which silently breaks class discovery: the typeinfo
scan then misses every class and the ESP sits at zero players.

This tool rewrites only the three RR_SF_* defines in the offsets header, using
exact ScriptMetadata matches (not method-reference guesses).

Usage:
  python tools/gen_slots.py --script C:/podkladka/dumps/latest/script.json \
                            --header 2_src_port/robrun_offsets.h [--check]
"""
import argparse
import re
import sys
from pathlib import Path

# Header macro -> fully-qualified type name (without the _TypeInfo suffix).
WANT = {
    "RR_SF_WORLDENTITIESMODEL": "Models.Models.WorldEntities.WorldEntitiesModel",
    "RR_SF_BATTLECHARACTERMODEL": "Models.Models.BattleCharacter.BattleCharacterModel",
    "RR_SF_BATTLECAMERAMODEL": "Game.Battle.Entities.Player.Camera.BattleCameraModel",
}

ENTRY_RE = re.compile(r'"Address":\s*(\d+),\s*"Name":\s*"([^"]*)"')


def metadata_section(path: Path) -> str:
    """Return the ScriptMetadata array text. The file is ~260 MB, so seek to
    the section start instead of loading it whole."""
    needle = b'"ScriptMetadata"'
    chunk = 1 << 20
    with path.open("rb") as f:
        pos = 0
        tail = b""
        while True:
            block = f.read(chunk)
            if not block:
                break
            hay = tail + block
            i = hay.find(needle)
            if i >= 0:
                start = pos - len(tail) + i
                f.seek(start)
                rest = f.read().decode("utf-8", "ignore")
                end = rest.find('"ScriptMetadataMethod"')
                if end < 0:
                    end = rest.find('"ScriptString"')
                return rest[:end] if end > 0 else rest
            tail = hay[-len(needle):]
            pos += len(block)
    raise SystemExit("ScriptMetadata section not found")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--script", required=True)
    ap.add_argument("--header", required=True)
    ap.add_argument("--check", action="store_true", help="print, do not write")
    args = ap.parse_args()

    script = Path(args.script)
    header = Path(args.header)
    text = metadata_section(script)

    found = {}
    for addr, name in ENTRY_RE.findall(text):
        if not name.endswith("_TypeInfo"):
            continue
        fqn = name[: -len("_TypeInfo")]
        for macro, want in WANT.items():
            if fqn == want:
                found[macro] = int(addr)
    missing = [m for m in WANT if m not in found]
    if missing:
        print("missing slots:", ", ".join(missing), file=sys.stderr)
        return 1

    src = header.read_text(encoding="utf-8")
    for macro, value in found.items():
        pat = re.compile(r"^#define\s+" + macro + r"\s+0x[0-9A-Fa-f]+u.*$", re.M)
        if not pat.search(src):
            print("macro not found in header:", macro, file=sys.stderr)
            return 1
        line = "#define %-34s 0x%Xu   /* %s_TypeInfo - script.json %s */" % (
            macro, value, WANT[macro], script.parent.name)
        src = pat.sub(line, src)
        print("%s = 0x%X" % (macro, value))

    if args.check:
        return 0
    header.write_text(src, encoding="utf-8")
    print("updated", header)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
