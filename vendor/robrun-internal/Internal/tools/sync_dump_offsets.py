#!/usr/bin/env python3
"""Check/update both external managed-field headers against a matching CSV dump.

Never updates static-global candidates, native Unity layouts or method RVAs.
CSV provenance is supplied by the existing dump manifest, not independently
established by this tool. The installed binary AND metadata must match it.
"""
import argparse
import collections
import csv
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parent.parent
DEFINE = re.compile(
    r"^(#define\s+(RR_OFF_\w+)\s+)(0x[0-9A-Fa-f]+)(u?\s*/\*\s*)([\w.]+)(.*)$"
)
# CppSDK disambiguation suffixes and an old comment that named a type, not a field.
# Verified against the installed build 26866884 CSV on 2026-12-02.
ALIASES = {
    ("BattleCharacterSlotModel", "_data_1"): "_data",
    ("VehicleSeatsModel", "_data_1"): "_data",
    ("BattleModel", "PlayerRotationInputModel"): "PlayerRotationInput",
    ("GlobalModel", "SensitivityModel"): "SensitivityModel",
}
UNRESOLVED_FIELDS = {
    # This build's slot data no longer has a Nickname field. Do not alias it
    # to an unrelated field; callers must disable this optional display name.
    "RR_OFF_SLOT_NICKNAME",
}


def digest(path):
    sha = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            sha.update(chunk)
    return sha.hexdigest()


def resolve(rows, owner, field):
    candidates = rows.get(owner, {}).get(field, [])
    if len(candidates) != 1:
        raise ValueError(f"{owner}.{field}: expected one concrete field, got {len(candidates)}")
    return candidates[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dump", type=Path, required=True)
    parser.add_argument("--game", type=Path, required=True)
    parser.add_argument("--source", type=Path, default=ROOT / "2_src_port")
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    manifest = json.loads((args.dump / "manifest.json").read_text(encoding="utf-8-sig"))
    inputs = {
        "GameAssembly.dll": args.game / "GameAssembly.dll",
        "global-metadata.dat": args.game / "Rob Run_Data" / "il2cpp_data" / "Metadata" / "global-metadata.dat",
    }
    hashes = {name: digest(path) for name, path in inputs.items()}
    for name, actual in hashes.items():
        expected = manifest["input_sha256"][name].lower()
        if actual != expected:
            raise ValueError(f"{name}: installed file does not match dump manifest; refusing changes")
    rows = collections.defaultdict(lambda: collections.defaultdict(list))
    with (args.dump / "fields.csv").open(encoding="utf-8-sig", newline="") as stream:
        for line, row in enumerate(csv.DictReader(stream), 2):
            if not row["offset_hex"]:
                continue
            declaration = row["declaration"].split(";")[0].strip()
            field = declaration.split()[-1]
            backing = re.fullmatch(r"<(\w+)>k__BackingField", field)
            if backing:
                field = backing[1]
            rows[row["type_name"]][field].append({
                "offset": int(row["offset_hex"], 16),
                "declaration": row["declaration"],
                "csv_line": line,
            })
    plans, fields, names = [], [], set()
    for filename in ("robrun_offsets.h", "robrun_sdk_offsets.h"):
        path = args.source / filename
        original = path.read_text(encoding="utf-8")
        output = []
        for number, line in enumerate(original.splitlines(keepends=True), 1):
            match = DEFINE.match(line.rstrip("\r\n"))
            if not match:
                if re.match(r"^#define\s+RR_OFF_", line):
                    raise ValueError(f"{filename}:{number}: unsupported field definition")
                output.append(line)
                continue
            prefix, macro, value, middle, qualified, suffix = match.groups()
            if macro in names:
                raise ValueError(f"duplicate macro {macro}")
            names.add(macro)
            # Non-qualified comments denote nested/native layouts, not a
            # managed owner.field pair; keep them out of managed-field sync.
            if "." not in qualified:
                output.append(line)
                continue
            owner, field = qualified.rsplit(".", 1)
            short_owner = owner.rsplit(".", 1)[-1]
            actual_field = ALIASES.get((short_owner, field), field)
            if macro in UNRESOLVED_FIELDS:
                expected, old = None, int(value, 16)
                evidence = {"offset": None, "declaration": None, "csv_line": None}
            else:
                evidence = resolve(rows, short_owner, actual_field)
                expected, old = evidence["offset"], int(value, 16)
            fields.append({
                "macro": macro, "header": filename, "header_line": number,
                "owner": owner, "field": actual_field,
                "previous": old, "expected": expected,
                "changed": old != (expected if expected is not None else 0),
                "status": "unresolved-disabled" if expected is None else "resolved",
                **evidence,
            })
            replacement = value if old == expected else ("0x0" if expected is None else f"0x{expected:X}")
            newline = "\n" if line.endswith("\n") else ""
            output.append(f"{prefix}{replacement}{middle}{owner}.{actual_field}{suffix}{newline}")
        plans.append((path, original, "".join(output)))
    changed = [field for field in fields if field["changed"]]
    stamp = datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S-%f")
    backups = []
    # Resolve ALL fields and validate BOTH hashes before making any header change.
    if args.apply:
        for path, original, updated in plans:
            if original == updated:
                continue
            backup = path.with_name(path.name + ".before-dump-sync-" + stamp + ".bak")
            with backup.open("xb") as stream:
                stream.write(path.read_bytes())
            backups.append(str(backup))
            path.write_text(updated, encoding="utf-8")
    report = {
        "schema": 1, "checked_utc": datetime.now(timezone.utc).isoformat(),
        "game_directory": str(args.game), "dump_directory": str(args.dump),
        "installed_input_sha256": hashes,
        "dump_files_sha256": {name: digest(args.dump / name)
                              for name in ("manifest.json", "types.csv", "fields.csv", "methods.csv")},
        "checked_fields": len(fields), "changed_fields": len(changed),
        "applied": args.apply, "backups": backups, "fields": fields,
        "header_sha256": {path.name: digest(path) for path, _, _ in plans},
        "not_verified": ["runtime behavior", "static-global candidates",
                         "native Unity layouts", "method RVAs", "generic payload layouts"],
    }
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    for field in changed:
        if field["expected"] is None:
            print(f"{field['macro']}: 0x{field['previous']:X} -> unresolved (disabled)")
        else:
            print(f"{field['macro']}: 0x{field['previous']:X} -> 0x{field['expected']:X}")
    print(f"MANAGED_FIELDS_{'UPDATED' if args.apply else 'CHECKED'}: "
          f"{len(fields)} resolved, {len(changed)} changed; both installed input hashes match.")
    return 0 if args.apply or not changed else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        sys.exit(2)
