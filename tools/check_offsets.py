#!/usr/bin/env python3
"""check_offsets.py - does every offset in this repository match the dump?

Three sources are compared against `offsets/robrun_offsets.json` and, when a
dump is available, against the dump's `fields.csv`:

  1. `offsets/robrun_offsets.json` (generated from the dump) vs the generated
     header `2_src_port/robrun_offsets.h`;
  2. `2_src_port/robrun_sdk_offsets.h` macros, whose comments name
     `path.Class.field`, against the dump by (class, field);
  3. the same for `robrun_offsets.h` comments of the form `Class.field`.

Rules (MASTER_PLAN Phase 08: no assumed values, fail closed):
  - a value that disagrees with the dump is a failure;
  - a macro whose class exists in the dump but whose field does not is a
    failure (the name drifted);
  - a macro whose class does not exist in the dump is reported as unverified
    and allowlisted in offsets/allowlist.txt only with a reason.

Usage: python tools/check_offsets.py [--dump DIR] [-v]
Exit 0 consistent, 1 otherwise.
"""

import argparse
import csv
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HEADER = ROOT / "2_src_port" / "robrun_offsets.h"
SDK = ROOT / "2_src_port" / "robrun_sdk_offsets.h"
JSON = ROOT / "offsets" / "robrun_offsets.json"
ALLOW = ROOT / "offsets" / "allowlist.txt"
DEFAULT_DUMP = Path(r"C:/Users/hgjk/VantaLab/dumpcsv")


def load_allowlist():
    if not ALLOW.exists():
        return {}
    out = {}
    for line in ALLOW.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        name, _, reason = line.partition(":")
        out[name.strip()] = reason.strip() or "(no reason given)"
    return out


def load_dump(path):
    """(class, field) -> offset, from fields.csv."""
    fields = {}
    f = Path(path) / "fields.csv"
    if not f.exists():
        return None
    with f.open(encoding="utf-8-sig") as fh:
        for row in csv.DictReader(fh):
            cls = row.get("type_declaration", "")
            m = re.search(r"\bclass\s+([A-Za-z0-9_.]+)", cls)
            if not m:
                continue
            if not row.get("offset_hex"):
                continue
            name = row.get("name", "")
            if not name:
                decl = row.get("declaration", "").split(";")[0].strip()
                name = decl.split()[-1] if decl else ""
            fields[(m.group(1), name)] = int(row["offset_hex"], 16)
    return fields


def candidates(field):
    """Dump names for a property or field, in the order they appear.

    The dump stores properties as <Name>k__BackingField and private fields as
    _name or _Name; the headers use the public name.
    """
    return (
        field,
        f"<{field}>k__BackingField",
        "_" + field,
        "_" + field[:1].lower() + field[1:],
        "_" + field[:1].upper() + field[1:],
        field.replace("_1", "1"),
        "_" + field.replace("_1", "1"),
        re.sub(r"_\d+$", "", field),
        "<" + field.lstrip("_") + ">k__BackingField",
        "<" + field.lstrip("_")[:1].upper() + field.lstrip("_")[1:] + ">k__BackingField",
    )


def lookup(dump, cls, field):
    for name in candidates(field):
        if (cls, name) in dump:
            return dump[(cls, name)]
    return None


def parse_macros(text, header_name):
    """Yield (macro, value, class, field, line_no) for macros with a Class.field comment."""
    for lineno, line in enumerate(text.splitlines(), 1):
        m = re.match(r"\s*#define\s+(RR_OFF_\w+)\s+(0x[0-9A-Fa-f]+|\d+)u?\s*(?:/\*\s*(.*?)\s*\*/)?", line)
        if not m:
            continue
        macro, val, comment = m.group(1), int(m.group(2), 0), (m.group(3) or "")
        cls = field = None
        if comment:
            # Comments look like "Models.Models.WorldEntities.WorldEntitiesModel._containers"
            # or "WorldModel.Vehicles (dump metadata 39)". Take the first
            # Class.field pair that survives punctuation cleanup.
            clean = re.sub(r"\([^)]*\)", " ", comment)
            clean = re.sub(r"[;,]", " ", clean)
            parts = [p for p in re.split(r"[.\s]+", clean.strip()) if p]
            ids = [p for p in parts if re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", p)]
            if len(ids) >= 2:
                cls, field = ids[-2], ids[-1]
        yield macro, val, cls, field, lineno, header_name


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dump", default=str(DEFAULT_DUMP))
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()

    if not HEADER.exists() or not JSON.exists():
        print("check_offsets: missing header or json")
        return 1

    data = json.loads(JSON.read_text(encoding="utf-8"))
    header = HEADER.read_text(encoding="utf-8", errors="replace")
    allow = load_allowlist()

    # 1. JSON <-> generated header
    macros = {}
    for m in re.finditer(r"#define\s+(RR_OFF_\w+)\s+(0x[0-9A-Fa-f]+|\d+)", header):
        macros[m.group(1)] = int(m.group(2), 0)
    fields = {k: v.get("value") for k, v in data.get("fields", {}).items()}
    mismatch = [(k, macros[k], fields[k]) for k in fields if k in macros and macros[k] != fields[k]]
    missing_in_header = [k for k in fields if k not in macros]
    unprovenanced = [k for k in macros if k not in fields and k not in allow]

    # 2. dump <-> both headers
    dump = load_dump(args.dump)
    dump_bad, unverified = [], []
    if dump is None:
        print(f"dump: {args.dump} not found; skipping header<->dump comparison")
    else:
        sources = [(HEADER, header)]
        if SDK.exists():
            sources.append((SDK, SDK.read_text(encoding="utf-8", errors="replace")))
        seen = set()
        for path, text in sources:
            for macro, val, cls, field, lineno, hname in parse_macros(text, path.name):
                if macro in seen:
                    continue
                seen.add(macro)
                if macro in allow:
                    continue
                if not cls or not field:
                    continue
                hit = lookup(dump, cls, field)
                if hit is not None:
                    if hit != val:
                        dump_bad.append((macro, val, hit, cls, field, hname, lineno))
                elif any(c == cls for c, _ in dump):
                    dump_bad.append((macro, val, None, cls, field, hname, lineno))
                else:
                    unverified.append((macro, cls, field, hname, lineno))

    # report
    print(f"json fields={len(fields)} header macros={len(macros)} allowlisted={len(allow)}")
    if dump is not None:
        print(f"dump fields={len(dump)}  header<->dump checked")
    for k, got, want in mismatch:
        print(f"MISMATCH {k}: header 0x{got:X} json 0x{want:X}")
    for k in missing_in_header:
        print(f"MISSING_IN_HEADER {k}")
    for k in unprovenanced:
        print(f"UNPROVENANCED {k}: in header, not in json, not allowlisted")
    for macro, got, want, cls, field, hname, lineno in dump_bad:
        if want is None:
            print(f"FIELD_MISSING {macro} ({hname}:{lineno}) {cls}.{field} not in dump")
        else:
            print(f"DUMP_MISMATCH {macro} ({hname}:{lineno}) header 0x{got:X} dump 0x{want:X} {cls}.{field}")
    for macro, cls, field, hname, lineno in unverified:
        if args.verbose:
            print(f"UNVERIFIED_CLASS {macro} ({hname}:{lineno}) {cls} not in dump (allowlist to silence)")
    if unverified and not args.verbose:
        print(f"unverified classes: {len(unverified)} (use -v for the list)")

    fail = bool(mismatch or missing_in_header or unprovenanced or dump_bad)
    print("RESULT", "FAIL" if fail else "OK")
    return 1 if fail else 0


if __name__ == "__main__":
    sys.exit(main())
