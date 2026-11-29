#!/usr/bin/env python3
"""check_offsets.py - does the generated header agree with its JSON?

Rules (MASTER_PLAN Phase 08: no assumed values, fail closed):

  1. every field in offsets/robrun_offsets.json must appear in the header with
     the same value;
  2. every RR_OFF_ macro in the header must have a JSON entry, unless it is
     listed in offsets/allowlist.txt with a reason;
  3. the metadata version and GameAssembly hash in the header must match the
     JSON.

Exit 0 when consistent, 1 otherwise. Prints only summaries, never the whole
header.

Usage: python tools/check_offsets.py
"""

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HEADER = ROOT / "2_src_port" / "robrun_offsets.h"
JSON = ROOT / "offsets" / "robrun_offsets.json"
ALLOW = ROOT / "offsets" / "allowlist.txt"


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


def main() -> int:
    if not HEADER.exists() or not JSON.exists():
        print("check_offsets: missing header or json")
        return 1
    data = json.loads(JSON.read_text(encoding="utf-8"))
    header = HEADER.read_text(encoding="utf-8", errors="replace")

    macros = {}
    for m in re.finditer(r"#define\s+(RR_OFF_\w+)\s+(0x[0-9A-Fa-f]+|\d+)", header):
        macros[m.group(1)] = int(m.group(2), 0)

    fields = {k: v.get("value") for k, v in data.get("fields", {}).items()}
    allow = load_allowlist()

    mismatch = [(k, macros[k], fields[k]) for k in fields if k in macros and macros[k] != fields[k]]
    missing_in_header = [k for k in fields if k not in macros]
    unprovenanced = [k for k in macros if k not in fields and k not in allow]
    unused_allow = [k for k in allow if k not in macros]

    # header metadata vs json
    meta_ok = True
    sha = (data.get("input_sha256") or {}).get("GameAssembly.dll", "")
    if sha and sha not in header:
        print(f"metadata: GameAssembly hash {sha[:12]}... not found in header")
        meta_ok = False
    ver = data.get("metadata_version")
    if ver is not None and f"metadata {ver}" not in header:
        print(f"metadata: metadata version {ver} not stated in header")
        meta_ok = False

    print(f"json fields={len(fields)} header macros={len(macros)} allowlisted={len(allow)}")
    for k, got, want in mismatch:
        print(f"MISMATCH {k}: header 0x{got:X} json 0x{want:X}")
    for k in missing_in_header:
        print(f"MISSING_IN_HEADER {k}")
    for k in unprovenanced:
        print(f"UNPROVENANCED {k}: in header, not in json, not allowlisted")
    for k in unused_allow:
        print(f"NOTE {k}: allowlisted but no longer in the header")

    fail = bool(mismatch or missing_in_header or unprovenanced) or not meta_ok
    print("RESULT", "FAIL" if fail else "OK")
    return 1 if fail else 0


if __name__ == "__main__":
    sys.exit(main())
