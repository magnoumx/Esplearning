#!/usr/bin/env python3
"""Convert an Il2CppDumper `dump.cs` into the CSV set that gen_offsets.py reads.

gen_offsets.py expects a dump directory containing types.csv, fields.csv,
methods.csv and manifest.json, plus the matching GameAssembly.dll. This script
produces that directory from a single dump.cs file, so only the dump.cs is
needed.

Input format (Il2CppDumper, stable across recent versions):

    public class WorldModel : MonoBehaviour // TypeDefIndex: 4521
    {
        // Fields
        private readonly WorldEntitiesModel <WorldEntitiesModel>k__BackingField; // 0x38

        // Methods
        // RVA: 0x1A2B3C0 Offset: 0x1A2B3C0 VA: 0x180A2B3C0
        public void Update() { }
    }

Notes that matter for correctness:
  * IL2CPP instance fields always sit past the 16-byte object header, so a
    printed offset of 0x0 means a static field, not an instance field. Those are
    emitted with an empty offset so gen_offsets.py does not accept them.
  * A method RVA of 0x0 is emitted as -1 for the same reason.
  * Structs/interfaces/enums are parsed too, but gen_offsets.py only matches
    `class` declarations for its field spec.

Usage:
    python dump_cs_to_csv.py --dump-cs path/to/dump.cs \
        --binary "D:\\SteamLibrary\\steamapps\\common\\Rob Run\\GameAssembly.dll" \
        --metadata "...\\global-metadata.dat" \
        --out path/to/outdir
"""

import argparse
import csv
import hashlib
import json
import re
import struct
from pathlib import Path

TYPE_MARKER = "// TypeDefIndex:"
TYPE_NAME_RE = re.compile(r"\b(?:class|struct|interface|enum)\s+([A-Za-z_][A-Za-z0-9_]*)")
FIELD_OFFSET_RE = re.compile(r"//\s*(0x[0-9A-Fa-f]+)")
METHOD_RVA_RE = re.compile(r"//\s*RVA:\s*(0x[0-9A-Fa-f]+)")
METHOD_NAME_RE = re.compile(r"([A-Za-z_~][A-Za-z0-9_]*)\s*\(")


def parse_dump_cs(text):
    """Return (types, fields, methods) as lists of dicts."""
    types, fields, methods = [], [], []
    cur_decl = None
    cur_name = None
    section = None
    pending_rva = None

    for raw in text.splitlines():
        line = raw.rstrip()
        stripped = line.strip()
        if not stripped:
            continue

        if TYPE_MARKER in line and not stripped.startswith("//"):
            cur_decl = line.split("//")[0].strip()
            if cur_decl.endswith("{"):
                cur_decl = cur_decl[:-1].strip()
            m = TYPE_NAME_RE.search(cur_decl)
            cur_name = m.group(1) if m else None
            section = None
            pending_rva = None
            types.append({"name": cur_name or "", "declaration": cur_decl})
            continue

        if cur_decl is None:
            continue

        if stripped.startswith("// Fields"):
            section = "fields"
            continue
        if stripped.startswith("// Methods"):
            section = "methods"
            continue
        if stripped.startswith(("// Properties", "// Events", "// Nested Types")):
            section = "other"
            continue

        if stripped.startswith("//"):
            if section == "methods":
                m = METHOD_RVA_RE.search(stripped)
                if m:
                    pending_rva = m.group(1)
            continue

        if section == "fields":
            code = line.split("//")[0].strip()
            if not code.endswith(";"):
                continue
            m = FIELD_OFFSET_RE.search(line)
            offset = m.group(1) if m else ""
            if offset.lower() == "0x0":
                offset = ""  # static field: no instance offset
            fields.append({
                "type_declaration": cur_decl,
                "type_name": cur_name or "",
                "declaration": code,
                "offset_hex": offset,
            })
            continue

        if section == "methods":
            if line.strip() in ("{", "}") or line.rstrip().endswith("{"):
                pending_rva = None
                continue
            rva = pending_rva
            pending_rva = None
            if rva is not None and rva.lower() == "0x0":
                rva = "-1"
            m = METHOD_NAME_RE.search(line)
            methods.append({
                "type_declaration": cur_decl,
                "type_name": cur_name or "",
                "name": m.group(1) if m else "",
                "rva": rva if rva else "-1",
            })
            continue

    return types, fields, methods


def write_csv(path, rows, columns):
    with path.open("w", encoding="utf-8-sig", newline="") as f:
        w = csv.DictWriter(f, fieldnames=columns, extrasaction="ignore")
        w.writeheader()
        for r in rows:
            w.writerow(r)


def metadata_version(path):
    if path is None:
        return None
    data = Path(path).read_bytes()[:8]
    if len(data) < 8:
        return None
    sanity, version = struct.unpack("<Ii", data)
    if sanity != 0xFAB11BAF:
        raise SystemExit(f"{path}: not a global-metadata.dat (bad sanity)")
    return version


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dump-cs", required=True)
    ap.add_argument("--binary", required=True, help="GameAssembly.dll of the same build")
    ap.add_argument("--metadata", default=None, help="global-metadata.dat (for the version number)")
    ap.add_argument("--out", required=True, help="output dump directory")
    args = ap.parse_args()

    dump_cs = Path(args.dump_cs)
    binary = Path(args.binary)
    out = Path(args.out)
    if not dump_cs.is_file():
        raise SystemExit(f"dump.cs not found: {dump_cs}")
    if not binary.is_file():
        raise SystemExit(f"GameAssembly.dll not found: {binary}")
    if out.exists() and any(out.iterdir()):
        raise SystemExit(f"output directory is not empty: {out}")

    types, fields, methods = parse_dump_cs(dump_cs.read_text(encoding="utf-8", errors="replace"))
    if not types:
        raise SystemExit("no types found: is this really an Il2CppDumper dump.cs?")

    out.mkdir(parents=True, exist_ok=True)
    write_csv(out / "types.csv", types, ["name", "declaration"])
    write_csv(out / "fields.csv", fields, ["type_declaration", "type_name", "declaration", "offset_hex"])
    write_csv(out / "methods.csv", methods, ["type_declaration", "type_name", "name", "rva"])

    manifest = {
        "game": "ROB RUN",
        "unity_version": None,
        "input_sha256": {
            "GameAssembly.dll": hashlib.sha256(binary.read_bytes()).hexdigest(),
        },
        "metadata_version": metadata_version(args.metadata),
        "source_dump_cs": str(dump_cs),
        "counts": {"types": len(types), "fields": len(fields), "methods": len(methods)},
    }
    if args.metadata:
        manifest["input_sha256"]["global-metadata.dat"] = hashlib.sha256(
            Path(args.metadata).read_bytes()).hexdigest()
    (out / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")

    print(f"[ok] types={len(types)} fields={len(fields)} methods={len(methods)} -> {out}")
    with_off = sum(1 for f in fields if f["offset_hex"])
    with_rva = sum(1 for m in methods if m["rva"] not in ("", "-1"))
    print(f"[ok] fields with instance offsets={with_off}, methods with RVA={with_rva}")


if __name__ == "__main__":
    main()
