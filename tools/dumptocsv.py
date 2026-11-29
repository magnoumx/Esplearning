#!/usr/bin/env python3
"""Convert Il2CppDumper `dump.cs` + `script.json` into the CSV/manifest layout
that `tools/gen_offsets.py` consumes.

The upstream generator expects a four-file dump (`types.csv`, `fields.csv`,
`methods.csv`, `manifest.json`) produced by an older dumper. The metadata-v39
fork emits `dump.cs` and `script.json` instead, so this adapts one to the other
without touching the generator or its field spec.

Contract produced (all in --out):
  types.csv     type_declaration,index,name,namespace,parent,kind
  fields.csv    type_declaration,index,name,declaration,offset_hex
  methods.csv   type_declaration,index,name,rva
  manifest.json metadata_version,input_sha256{GameAssembly.dll},unity_version
"""

import argparse
import hashlib
import json
import re
import sys
from pathlib import Path

TYPE_RE = re.compile(r"^\s*(?:\[[^\]]*\]\s*)*public\s+(?:sealed\s+|abstract\s+|static\s+)?"
                     r"(class|struct|enum|interface)\s+([A-Za-z_][\w`.]*)")
FIELD_RE = re.compile(r"^\s*(?:\[[^\]]*\]\s*)*([\w<>\[\],.\s?]+?)\s+([A-Za-z_<][\w<>]*)\s*;\s*//\s*(0x[0-9A-Fa-f]+)")
NS_RE = re.compile(r"^\s*namespace\s+([\w.]+)")
METHOD_RE = re.compile(r"^\s*(?:[\w<>\[\],.\s?]+\s+)?([A-Za-z_][\w]*)\s*\([^;{]*\)\s*\{")

STATIC_TYPES = {"WorldModel", "BattleCameraModel", "WorldEntitiesModel", "BattleCharacterModel"}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dump", required=True, help="directory holding dump.cs and script.json")
    ap.add_argument("--gameassembly", required=True, help="GameAssembly.dll for the manifest hash")
    ap.add_argument("--out", required=True, help="output directory for the CSV set")
    ap.add_argument("--metadata-version", default="39")
    args = ap.parse_args()

    dump_dir = Path(args.dump)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)

    text = (dump_dir / "dump.cs").read_text(encoding="utf-8", errors="replace")
    lines = text.splitlines()

    current = None
    namespace = ""
    type_rows, field_rows = [], []
    depth = 0

    for line in lines:
        ns = NS_RE.match(line) if depth == 0 else None
        if ns:
            namespace = ns.group(1)
            continue
        m = TYPE_RE.match(line)
        if m:
            kind, name = m.group(1), m.group(2)
            # gen_offsets.py matches r"\bclass\s+<Name>\b" against this key.
            current = f"{kind} {name}"
            type_rows.append({
                "type_declaration": current,
                "index": len(type_rows),
                "name": name,
                "namespace": namespace,
                "parent": "",
                "kind": kind,
            })
            depth = line.count("{") - line.count("}")
            continue
        if current:
            depth += line.count("{") - line.count("}")
            f = FIELD_RE.match(line)
            if f:
                decl, fname, off = f.group(1).strip(), f.group(2), f.group(3)
                field_rows.append({
                    "type_declaration": current,
                    "index": len(field_rows),
                    "name": fname,
                    "declaration": f"{decl} {fname}",
                    "offset_hex": off,
                })
            if depth <= 0:
                current = None

    # Methods: script.json names are Type$$Method; keep the RVAs the generator
    # needs to derive static-global candidates.
    methods = json.loads((dump_dir / "script.json").read_text(encoding="utf-8"))
    method_rows = []
    for i, entry in enumerate(methods.get("ScriptMethod", [])):
        name = entry.get("Name") or ""
        owner_full, _, meth = name.partition("$")
        # script.json names are Namespace.Class19892Method; keep the class only.
        owner = owner_full.rsplit(".", 1)[-1] if owner_full else ""
        method_rows.append({
            "type_declaration": f"class {owner}" if owner else "",
            "index": i,
            "name": meth,
            "rva": f"0x{entry['Address']:X}",
        })

    def write_csv(path, header, rows):
        with path.open("w", encoding="utf-8", newline="") as fh:
            fh.write(",".join(header) + "\n")
            for row in rows:
                fh.write(",".join('"' + str(row[h]).replace('"', "'") + '"' for h in header) + "\n")

    write_csv(out / "types.csv", ["type_declaration", "index", "name", "namespace", "parent", "kind"], type_rows)
    write_csv(out / "fields.csv", ["type_declaration", "index", "name", "declaration", "offset_hex"], field_rows)
    write_csv(out / "methods.csv", ["type_declaration", "index", "name", "rva"], method_rows)

    digest = hashlib.sha256(Path(args.gameassembly).read_bytes()).hexdigest()
    (out / "manifest.json").write_text(json.dumps({
        "metadata_version": int(args.metadata_version),
        "unity_version": "unknown",
        "input_sha256": {"GameAssembly.dll": digest},
        "source": "dump.cs+script.json",
        "types": len(type_rows),
        "fields": len(field_rows),
        "methods": len(method_rows),
    }, indent=2), encoding="utf-8")

    print(f"types={len(type_rows)} fields={len(field_rows)} methods={len(method_rows)}")
    present = {t["name"] for t in type_rows}
    for want in STATIC_TYPES:
        if want not in present:
            print(f"WARN static type absent: {want}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
