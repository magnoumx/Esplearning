#!/usr/bin/env python3
"""Embed the V4 control center into a single WebView2 resource.

The source page keeps profile-codec.js as a separate file so it can be unit
tested. WebView2 loads the page as file:///.../NxMenu.html, so a relative
<script src> would not resolve; this build inlines the codec once.
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "ui" / "control-center-v4" / "index.html"
CODEC = ROOT / "ui" / "control-center-v4" / "profile-codec.js"
OUT = ROOT / "2_src_port" / "menu_v4.html"
MARK = '<script src="profile-codec.js"></script>'

html = SRC.read_text(encoding="utf-8")
codec = CODEC.read_text(encoding="utf-8")
if MARK not in html:
    raise SystemExit("ERROR: profile-codec.js script tag not found in index.html")
if "root.NXProfile" not in codec:
    raise SystemExit("ERROR: profile-codec.js does not define NXProfile")
inline = "<script>\n" + codec.rstrip() + "\n</script>"
html = html.replace(MARK, inline, 1)
if "NXProfile" not in html:
    raise SystemExit("ERROR: inline codec missing from output")
OUT.write_text(html, encoding="utf-8", newline="\n")
print(f"wrote {OUT.relative_to(ROOT)} ({len(html)} bytes, codec inlined)")
