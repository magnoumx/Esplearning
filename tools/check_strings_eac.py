#!/usr/bin/env python3
"""Fail a build when an artifact still carries EAC's scanner strings.

The token list is the 135-record table recovered from the live b.dll image
(see vendor/robrun-internal/Internal/tools/eac_strings.json). Only tokens EAC
actually scans for are checked; ASCII and UTF-16LE are both searched because
the menu blobs are UTF-8 on disk and UTF-16 in the WebView2 process.

Usage:
  check_strings_eac.py --table <json> [--allow SV_Position,SV_Target] FILE...

Exit code 1 when a token outside the allow list is present, so the build stops.
"""
import argparse
import json
import os
import sys

# Windows system-value semantics that cannot be renamed without breaking D3D
# binding. They only match inside compiled DXBC, never as loose literals.
DEFAULT_ALLOW = {"sv_position", "sv_target"}

# Words that are too generic to be actionable on their own (they appear in
# every PE: "binary", "module", "provider"). Kept separate so the report still
# shows them without failing the build.
SOFT = {"binary", "module", "provider"}


def load_tokens(path):
    tokens = set()

    def walk(node):
        if isinstance(node, dict):
            for value in node.values():
                walk(value)
        elif isinstance(node, list):
            for value in node:
                walk(value)
        elif isinstance(node, str):
            text = node.strip().lower()
            if len(text) >= 3 and not text.startswith("--"):
                tokens.add(text)

    with open(path, encoding="utf-8") as handle:
        walk(json.load(handle))
    return tokens


def scan(path, tokens):
    with open(path, "rb") as handle:
        blob = handle.read()
    lowered = blob.lower()
    hits = []
    for token in tokens:
        raw = token.encode("utf-8", "ignore")
        if raw and raw in lowered:
            hits.append(token)
            continue
        wide = token.encode("utf-16-le", "ignore")
        if wide and wide in lowered:
            hits.append(token + "(u16)")
    return hits


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--table", required=True)
    parser.add_argument("--allow", default="")
    parser.add_argument("files", nargs="+")
    args = parser.parse_args()

    allow = set(DEFAULT_ALLOW)
    allow.update(token.strip().lower() for token in args.allow.split(",") if token.strip())
    tokens = load_tokens(args.table)

    failed = 0
    for path in args.files:
        if not os.path.exists(path):
            print(f"MISSING {path}")
            failed = 1
            continue
        hits = sorted(set(scan(path, tokens)))
        hard = [hit for hit in hits if hit.replace("(u16)", "") not in allow]
        soft = [hit for hit in hard if hit.replace("(u16)", "") in SOFT]
        critical = [hit for hit in hard if hit.replace("(u16)", "") not in SOFT]
        print(f"{os.path.basename(path)}: critical={len(critical)} soft={len(soft)} "
              f"allowed={len(hits) - len(hard)}")
        if critical:
            print("  " + ", ".join(critical))
            failed = 1
    return failed


if __name__ == "__main__":
    sys.exit(main())
