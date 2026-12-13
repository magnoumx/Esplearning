#!/usr/bin/env python3
"""make_icon_pack.py - build the immutable sprite pack served by Cloudflare.

The archive is deterministic: sorted entries, fixed timestamps, no filesystem
order. The manifest carries the archive SHA-256, byte size and optional ECDSA
P-256 signature over the canonical manifest JSON.

Usage:
    python tools/make_icon_pack.py [--out dist/iconpack] [--key key.pem] [--version 2026.12.13.1]

Outputs:
    <out>/robrun-icons-<version>.zip
    <out>/robrun-icons-<version>.sha256
    <out>/robrun-icons-<version>.manifest.json
"""
import argparse
import base64
import hashlib
import json
import os
import sys
import zipfile
from datetime import datetime, timezone


def canonical(manifest: dict) -> bytes:
    body = {k: v for k, v in manifest.items() if k != "sig"}
    return json.dumps(body, sort_keys=True, separators=(",", ":")).encode("utf-8")


def main() -> int:
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser()
    ap.add_argument("--icons", default=os.path.join(root, "2_src_port", "icons"))
    ap.add_argument("--index", default=os.path.join(root, "2_src_port", "icons.index"))
    ap.add_argument("--manifest", default=os.path.join(root, "2_src_port", "icons.manifest.json"))
    ap.add_argument("--out", default=os.path.join(root, "dist", "iconpack"))
    ap.add_argument("--key", default="")
    ap.add_argument("--version", default="")
    args = ap.parse_args()

    if not os.path.isfile(args.index):
        print(f"missing index: {args.index}")
        return 1
    version = args.version or datetime.now(timezone.utc).strftime("%Y.%m.%d.%H%M%S")
    os.makedirs(args.out, exist_ok=True)
    name = f"robrun-icons-{version}.zip"
    zip_path = os.path.join(args.out, name)
    sha_path = os.path.join(args.out, f"robrun-icons-{version}.sha256")
    manifest_path = os.path.join(args.out, f"robrun-icons-{version}.manifest.json")

    entries = []
    with open(args.index, encoding="utf-8") as fh:
        for line in fh:
            line = line.rstrip("\n\r")
            if not line or line.startswith("#"):
                continue
            fields = line.split("\t")
            if len(fields) != 7:
                print(f"bad index row: {line}")
                return 1
            entries.append(fields[2])  # filename
    entries = sorted(set(entries))

    fixed_date = (2026, 1, 1, 0, 0, 0)
    # Stored entries let the loader extract the pack in-process without a
    # tar.exe child or an inflate dependency. The sprite set is ~2 MB, well
    # inside the worker's 24 MB cap.
    with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_STORED) as zf:
        def add(arcname, data):
            info = zipfile.ZipInfo(arcname, date_time=fixed_date)
            info.compress_type = zipfile.ZIP_STORED
            info.external_attr = (0o644 & 0xFFFF) << 16
            zf.writestr(info, data)

        add("icons.index", open(args.index, "rb").read())
        for filename in entries:
            path = os.path.join(args.icons, filename)
            if not os.path.isfile(path):
                print(f"missing sprite: {path}")
                return 1
            add(filename, open(path, "rb").read())

    digest = hashlib.sha256(open(zip_path, "rb").read()).hexdigest()
    with open(sha_path, "w", encoding="ascii", newline="\n") as fh:
        fh.write(digest + "\n")

    manifest = {
        "schema": 1,
        "product": "robrun",
        "pack": "robrun-icons",
        "version": version,
        "sha256": digest,
        "size": os.path.getsize(zip_path),
        "count": len(entries),
        "min_loader": "1.5.0",
        "zip": f"/api/assets/icons/pack/{digest}.zip",
        "created": datetime.now(timezone.utc).isoformat(),
    }
    manifest["sig"] = ""
    if args.key:
        try:
            from cryptography.hazmat.primitives import hashes, serialization
            from cryptography.hazmat.primitives.asymmetric import ec
            key = serialization.load_pem_private_key(open(args.key, "rb").read(), password=None)
            if not isinstance(key, ec.EllipticCurvePrivateKey):
                raise ValueError("key is not an EC private key")
            der = key.sign(canonical(manifest), ec.ECDSA(hashes.SHA256()))
            manifest["sig"] = base64.b64encode(der).decode("ascii")
        except Exception as exc:  # noqa: BLE001
            print(f"signing failed: {exc}")
            return 1

    with open(manifest_path, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(manifest, fh, indent=2, sort_keys=True)
        fh.write("\n")
    print(f"zip={zip_path}")
    print(f"sha256={digest}")
    print(f"size={manifest['size']} count={manifest['count']}")
    print(f"manifest={manifest_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
