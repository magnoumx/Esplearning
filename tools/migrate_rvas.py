#!/usr/bin/env python3
"""migrate_rvas.py - move RVAs between two Il2CppDumper script.json builds.

The safe, repeatable patch workflow:

    old script.json  --address->name-->  symbol name
    new script.json  --name->address-->  new RVA

Only values at or above the RVA threshold (default 1 MiB) are touched. Small
values are struct field offsets and are left alone. Anything that cannot be
resolved is written to an unresolved report so only renamed/removed symbols need
manual work.

Streaming parser: script.json is often ~260 MB; this reads it line by line and
never loads the whole file as JSON.

Examples:

    python tools/migrate_rvas.py \
        --old dumps/2026-11-25/script.json \
        --new dumps/2026-12-06/script.json

    python tools/migrate_rvas.py ... --write
    python tools/migrate_rvas.py ... --accept-fuzzy 0.92 --write

Exit codes: 0 = all resolved or dry-run, 1 = unresolved and --strict, 2 = input error.
"""

from __future__ import annotations

import argparse
import difflib
import json
import os
import re
import shutil
import sys
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OFFSETS = ROOT / "offsets" / "robrun_offsets.json"
DEFAULT_CATALOG = ROOT / "offsets" / "rva_catalog.json"
RVA_FLOOR = 1 << 20  # 1 MiB: below this is a field/struct offset, never an RVA

ADDR_RE = re.compile(r'"Address"\s*:\s*(0x[0-9a-fA-F]+|\d+)')
NAME_RE = re.compile(r'"Name"\s*:\s*"((?:[^"\\]|\\.)*)"')


def parse_int(value: str) -> int:
    return int(value, 16) if value.lower().startswith("0x") else int(value)


def iter_script(path: Path):
    """Yield (address, name) pairs without loading the file."""
    pending_addr = None
    pending_name = None
    with path.open("r", encoding="utf-8", errors="replace") as fh:
        for line in fh:
            ma = ADDR_RE.search(line)
            mn = NAME_RE.search(line)
            if ma:
                pending_addr = parse_int(ma.group(1))
                if pending_name is not None:
                    yield pending_addr, pending_name
                    pending_addr = None
                    pending_name = None
            if mn:
                pending_name = mn.group(1).encode().decode("unicode_escape", "replace")
                if pending_addr is not None:
                    yield pending_addr, pending_name
                    pending_addr = None
                    pending_name = None
    # A dangling name/address is ignored: script.json pairs them.


def add_alias(mapping: dict[int, str], addr: int, name: str) -> None:
    mapping.setdefault(addr, name)


def build_addr_map(path: Path, image_base: int):
    """address -> name, with both raw and VA->RVA aliases."""
    raw: dict[int, str] = {}
    count = 0
    for addr, name in iter_script(path):
        count += 1
        add_alias(raw, addr, name)
        if addr >= image_base:
            add_alias(raw, addr - image_base, name)
    return raw, count


def build_name_map(path: Path, image_base: int):
    """name -> set of addresses (raw + RVA forms)."""
    out: dict[str, set[int]] = {}
    count = 0
    for addr, name in iter_script(path):
        count += 1
        out.setdefault(name, set()).add(addr)
        if addr >= image_base:
            out[name].add(addr - image_base)
    return out, count


def pick_rva(addr: int, image_base: int) -> int:
    return addr - image_base if addr >= image_base else addr


def normalize_symbol(name: str) -> str:
    n = name.replace("::", ".")
    n = re.sub(r"^(get_|set_|get|set)", "", n)
    n = n.replace("<", "").replace(">", "").replace("k__BackingField", "")
    n = re.sub(r"[^A-Za-z0-9_.]", "", n)
    return n.lower()


def fuzzy_candidates(old_name: str, new_names: list[str], limit: int = 3):
    target = normalize_symbol(old_name)
    scored = []
    for name in new_names:
        score = difflib.SequenceMatcher(None, target, normalize_symbol(name)).ratio()
        if score >= 0.55:
            scored.append((score, name))
    scored.sort(reverse=True)
    return scored[:limit]


class Migration:
    def __init__(self, old_path: Path, new_path: Path, image_base: int, threshold: int):
        self.old_addr, self.old_count = build_addr_map(old_path, image_base)
        self.new_name, self.new_count = build_name_map(new_path, image_base)
        self.image_base = image_base
        self.threshold = threshold
        self.new_names = list(self.new_name.keys())
        self.moved: list[dict] = []
        self.unchanged: list[dict] = []
        self.unresolved: list[dict] = []
        self.fuzzy_used: list[dict] = []

    def resolve(self, old_rva: int, label: str, symbol_hint: str | None, accept_fuzzy: float):
        """Return (new_rva, status, detail)."""
        if old_rva < self.threshold:
            return old_rva, "struct", "below RVA threshold"

        old_name = symbol_hint or self.old_addr.get(old_rva)
        if not old_name:
            self.unresolved.append({
                "label": label, "old_rva": old_rva, "old_name": None,
                "reason": "old address not present in old script.json",
            })
            return old_rva, "unresolved", "old address not in old script"

        new_addrs = self.new_name.get(old_name)
        if new_addrs:
            choices = sorted({pick_rva(a, self.image_base) for a in new_addrs})
            if len(choices) == 1:
                new_rva = choices[0]
                if new_rva == old_rva:
                    self.unchanged.append({"label": label, "rva": new_rva, "symbol": old_name})
                else:
                    self.moved.append({"label": label, "old_rva": old_rva,
                                       "new_rva": new_rva, "symbol": old_name})
                return new_rva, "moved" if new_rva != old_rva else "same", old_name
            self.unresolved.append({
                "label": label, "old_rva": old_rva, "old_name": old_name,
                "reason": "symbol has multiple addresses in new dump",
                "candidates": choices[:8],
            })
            return old_rva, "ambiguous", old_name

        # Rename path: exact symbol gone. Offer fuzzy suggestions.
        suggestions = fuzzy_candidates(old_name, self.new_names)
        if suggestions and suggestions[0][0] >= accept_fuzzy:
            score, candidate = suggestions[0]
            choices = sorted({pick_rva(a, self.image_base) for a in self.new_name[candidate]})
            if len(choices) == 1:
                self.fuzzy_used.append({
                    "label": label, "old_rva": old_rva, "old_name": old_name,
                    "new_rva": choices[0], "new_name": candidate, "score": round(score, 4),
                })
                return choices[0], "fuzzy", f"{old_name} -> {candidate} ({score:.3f})"
        self.unresolved.append({
            "label": label, "old_rva": old_rva, "old_name": old_name,
            "reason": "symbol renamed or removed",
            "suggestions": [{"name": n, "score": round(s, 4)} for s, n in suggestions],
        })
        return old_rva, "unresolved", "symbol renamed/removed"


def patch_json(node, migration: Migration, path: str, report: list[dict], accept_fuzzy: float):
    """Recursively update dict keys named rva/address and numeric RVA values."""
    if isinstance(node, dict):
        for key in list(node.keys()):
            value = node[key]
            if isinstance(value, (int, float)) and key.lower() in ("rva", "address", "va"):
                old = int(value)
                label = f"{path}.{key}" if path else key
                new, status, detail = migration.resolve(old, label, None, accept_fuzzy)
                if status in ("moved", "fuzzy"):
                    node[key] = new
                report.append({"label": label, "old": old, "new": node[key],
                               "status": status, "detail": detail})
            else:
                patch_json(value, migration, f"{path}.{key}" if path else key, report, accept_fuzzy)
    elif isinstance(node, list):
        for i, item in enumerate(node):
            patch_json(item, migration, f"{path}[{i}]", report, accept_fuzzy)


def patch_catalog(doc: dict, migration: Migration, report: list[dict], accept_fuzzy: float):
    groups = [("entries", doc.get("entries", [])),
              ("static_globals", doc.get("static_globals", []))]
    for group_name, entries in groups:
        for i, entry in enumerate(entries):
            if not isinstance(entry, dict) or "rva" not in entry:
                continue
            old = int(entry["rva"])
            label = entry.get("label") or f"{group_name}[{i}]"
            new, status, detail = migration.resolve(old, label, entry.get("symbol"), accept_fuzzy)
            if status in ("moved", "fuzzy"):
                entry["rva"] = new
            report.append({"label": label, "old": old, "new": entry["rva"],
                           "status": status, "detail": detail})


def atomic_write_json(path: Path, doc) -> None:
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(json.dumps(doc, indent=2) + "\n", encoding="utf-8")
    os.replace(tmp, path)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--old", required=True, type=Path, help="previous script.json")
    ap.add_argument("--new", required=True, type=Path, help="new script.json")
    ap.add_argument("--offsets", type=Path, default=DEFAULT_OFFSETS)
    ap.add_argument("--catalog", type=Path, default=DEFAULT_CATALOG)
    ap.add_argument("--image-base", type=lambda s: int(s, 0), default=0x180000000)
    ap.add_argument("--rva-floor", type=lambda s: int(s, 0), default=RVA_FLOOR,
                    help="values below this are struct offsets and are untouched")
    ap.add_argument("--accept-fuzzy", type=float, default=0.0,
                    help="accept a renamed symbol above this similarity (0 = never)")
    ap.add_argument("--write", action="store_true", help="write updated files (default dry-run)")
    ap.add_argument("--strict", action="store_true", help="exit 1 when unresolved entries exist")
    ap.add_argument("--out", type=Path, default=None, help="report directory")
    args = ap.parse_args()

    for p in (args.old, args.new):
        if not p.is_file():
            print(f"missing script.json: {p}", file=sys.stderr)
            return 2

    stamp = datetime.now(timezone.utc).strftime("%Y-%m-%d_%H%M%S")
    out_dir = args.out or (ROOT / "offsets" / "migrations" / stamp)
    out_dir.mkdir(parents=True, exist_ok=True)

    m = Migration(args.old, args.new, args.image_base, args.rva_floor)
    print(f"old script entries: {m.old_count:,}")
    print(f"new script entries: {m.new_count:,}")

    reports: list[dict] = []
    changed_files: list[Path] = []

    for path, patch in ((args.offsets, "offsets"), (args.catalog, "catalog")):
        if not path.is_file():
            print(f"skip missing {patch}: {path}")
            continue
        doc = json.loads(path.read_text(encoding="utf-8"))
        before = json.dumps(doc, sort_keys=True)
        if patch == "offsets":
            patch_json(doc, m, "", reports, args.accept_fuzzy)
        else:
            patch_catalog(doc, m, reports, args.accept_fuzzy)
        if args.write and json.dumps(doc, sort_keys=True) != before:
            backup = out_dir / "backup" / path.name
            backup.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(path, backup)
            atomic_write_json(path, doc)
            changed_files.append(path)

    report = {
        "generated_at": stamp,
        "old_script": str(args.old),
        "new_script": str(args.new),
        "image_base": hex(args.image_base),
        "rva_floor": hex(args.rva_floor),
        "accept_fuzzy": args.accept_fuzzy,
        "written": bool(args.write),
        "changed_files": [str(p) for p in changed_files],
        "counts": {
            "moved": len(m.moved),
            "unchanged": len(m.unchanged),
            "fuzzy": len(m.fuzzy_used),
            "unresolved": len(m.unresolved),
        },
        "moved": m.moved,
        "fuzzy": m.fuzzy_used,
        "unresolved": m.unresolved,
        "entries": reports,
    }
    (out_dir / "report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    (out_dir / "unresolved.txt").write_text(
        "\n".join(
            f"{u['label']}\t0x{u['old_rva']:X}\t{u.get('old_name')}\t{u['reason']}"
            for u in m.unresolved
        ) + ("\n" if m.unresolved else ""),
        encoding="utf-8",
    )
    print(f"moved={len(m.moved)} unchanged={len(m.unchanged)} fuzzy={len(m.fuzzy_used)} unresolved={len(m.unresolved)}")
    print(f"report: {out_dir / 'report.json'}")
    print(f"unresolved: {out_dir / 'unresolved.txt'}")
    if not args.write:
        print("dry-run: pass --write to apply")
    if args.strict and m.unresolved:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
