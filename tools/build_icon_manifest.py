#!/usr/bin/env python3
"""build_icon_manifest.py - canonical sprite manifest for the ESP icon pack.

The runtime used to match entity names against every PNG on disk with a
substring scan. That made the chosen livery depend on FindFirstFile order and
made a missing file indistinguishable from a bad decode. This tool reads the
extracted sprites once and emits:

  icons.index        runtime records, one preferred livery per model
  icons.manifest.json server/loader manifest (inventory + hashes)

The runtime index is tab-separated and deliberately small so rr_icon_pack.c
does not need a JSON parser in the overlay:

  category<TAB>id<TAB>file<TAB>w<TAB>h<TAB>aliases<TAB>sha256

`aliases` are lowercase alphanumeric names accepted for the entry, comma
separated. The first alias is the canonical lookup key. Only the preferred
livery is emitted; the other liveries stay on disk but are not candidates.

Usage:
    python tools/build_icon_manifest.py [icons_dir] [out_dir]
"""
import hashlib
import json
import os
import re
import sys
from datetime import datetime, timezone

from PIL import Image

PREFERRED_SUFFIX = "_1"
VARIANT_RE = re.compile(r"_(\d+)$")


def norm(value: str) -> str:
    return "".join(ch for ch in value.lower() if ch.isalnum())


def split_name(filename: str):
    stem = filename[:-4]
    category = "ui"
    body = stem
    if stem.startswith("car_"):
        category, body = "car", stem[4:]
    elif stem.startswith("weapon_"):
        category, body = "weapon", stem[6:]
    match = VARIANT_RE.search(body)
    variant = int(match.group(1)) if match else 1
    model = body[: match.start()] if match else body
    return category, model, variant


def preferred(files):
    """Pick one livery deterministically: _1, then the lowest index."""
    ranked = []
    for path, variant in files:
        ranked.append((0 if path.endswith(PREFERRED_SUFFIX + ".png") else 1, variant, path))
    ranked.sort()
    return ranked[0][2]


def main() -> int:
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    icons_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "2_src_port", "icons")
    out_dir = sys.argv[2] if len(sys.argv) > 2 else os.path.join(root, "2_src_port")
    if not os.path.isdir(icons_dir):
        print(f"icons dir not found: {icons_dir}")
        return 1

    groups = {}
    inventory = []
    for name in sorted(os.listdir(icons_dir)):
        if not name.lower().endswith(".png"):
            continue
        path = os.path.join(icons_dir, name)
        category, model, variant = split_name(name)
        groups.setdefault((category, model), []).append((name, variant))
        try:
            with Image.open(path) as im:
                im.load()
                w, h = im.size
                mode = im.mode
                has_alpha = "A" in im.getbands()
                alpha_bbox = im.getchannel("A").getbbox() if has_alpha else None
            inventory.append({
                "file": name,
                "category": category,
                "model": model,
                "variant": variant,
                "w": w,
                "h": h,
                "mode": mode,
                "alpha": bool(has_alpha),
                "alpha_bbox": list(alpha_bbox) if alpha_bbox else None,
                "sha256": hashlib.sha256(open(path, "rb").read()).hexdigest(),
                "bytes": os.path.getsize(path),
            })
        except Exception as exc:  # noqa: BLE001 - report and continue
            print(f"SKIP {name}: {exc}")

    entries = []
    for (category, model), files in sorted(groups.items()):
        chosen = preferred(files)
        path = os.path.join(icons_dir, chosen)
        try:
            with Image.open(path) as im:
                w, h = im.size
        except Exception as exc:  # noqa: BLE001
            print(f"SKIP preferred {chosen}: {exc}")
            continue
        aliases = []
        candidates = [model, chosen[:-4], f"{category}_{model}" if category != "ui" else model]
        if category == "weapon":
            bare = model.lstrip("_")
            candidates += [bare, bare.split("_s")[0]]
        for alias in candidates:
            key = norm(alias)
            if key and key not in aliases:
                aliases.append(key)
        # Game model names are often written with spaces ("Buletti Soltempra").
        # norm() already folds punctuation; the raw model is the same key.
        sha = hashlib.sha256(open(path, "rb").read()).hexdigest()
        entries.append({
            "category": category,
            "id": model,
            "file": chosen,
            "w": w,
            "h": h,
            "aliases": aliases,
            "sha256": sha,
        })

    index_path = os.path.join(out_dir, "icons.index")
    with open(index_path, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("# robrun icon index v1\n")
        fh.write("# category\tid\tfile\tw\th\taliases\tsha256\n")
        for e in entries:
            fh.write("\t".join([
                e["category"], e["id"], e["file"], str(e["w"]), str(e["h"]),
                ",".join(e["aliases"]), e["sha256"],
            ]) + "\n")

    manifest = {
        "schema": 1,
        "pack": "robrun-icons",
        "version": datetime.now(timezone.utc).strftime("%Y.%m.%d.%H%M%S"),
        "generated": datetime.now(timezone.utc).isoformat(),
        "source": os.path.relpath(icons_dir, root).replace("\\", "/"),
        "count": len(entries),
        "files": len(inventory),
        "preferred": entries,
        "inventory": inventory,
    }
    manifest_path = os.path.join(out_dir, "icons.manifest.json")
    with open(manifest_path, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(manifest, fh, indent=2, sort_keys=True)
        fh.write("\n")

    skipped = [e for e in inventory if e["variant"] != 1]
    print(f"icons: {len(inventory)} files, {len(entries)} preferred entries, "
          f"{len(skipped)} livery variants")
    print(f"wrote {index_path}")
    print(f"wrote {manifest_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
