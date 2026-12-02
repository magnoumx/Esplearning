#!/usr/bin/env python3
"""Static regression gate for the opt-in V3 WebView2 menu.

Run from repository root:
    python tools/verify_nexus_v3.py

PASS means source contracts are preserved; it does NOT mean the menu was
compiled or tested in the real Windows host.
"""
from __future__ import annotations

import re
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "2_src_port"


def controls(text: str) -> Counter[str]:
    return Counter(
        re.findall(
            r'<(?:input|button)\b[^>]*\bdata-key=["\x27]([^"\x27]+)["\x27]',
            text,
            flags=re.IGNORECASE,
        )
    )


def colors(text: str) -> Counter[str]:
    return Counter(re.findall(r'\bdata-color=["\x27](\d+)["\x27]', text))


def scripts(text: str) -> list[str]:
    return re.findall(
        r'<script(?:\s[^>]*)?>(.*?)</script\s*>',
        text,
        flags=re.DOTALL | re.IGNORECASE,
    )


def require(ok: bool, explanation: str) -> None:
    if not ok:
        raise AssertionError(explanation)
    print(f"PASS  {explanation}")


def main() -> None:
    original = (SRC / "menu_v2.html").read_text(encoding="utf-8")
    updated = (SRC / "menu_v3.html").read_text(encoding="utf-8")
    host = (SRC / "menu_webview.cpp").read_text(encoding="utf-8")
    resource = (SRC / "app.rc").read_text(encoding="utf-8")
    header = (SRC / "app_resources.h").read_text(encoding="utf-8")

    require(controls(original) == controls(updated), "All V2 data-key bindings preserved, including duplicates")
    require(colors(original) == colors(updated), "All color-channel bindings preserved")
    require(scripts(original) == scripts(updated), "Original JavaScript blocks unchanged")
    require('id="nx-v3"' in updated, "V3 style override is present")
    require("@media (forced-colors:active)" in updated, "High-contrast switch styling present")
    require(updated.lower().count("</html>") == 1, "Exactly one document ending")
    require('IDR_MENU_V3    RCDATA "menu_v3.html"' in resource, "V3 HTML resource registered")
    require("#define IDR_MENU_V3    104" in header, "V3 resource identifier exists")
    require('GetPrivateProfileIntA("ui", "menu_v3", 0, ini)' in host, "V3 is opt-in and OFF by default")
    require("use_v3 ? IDR_MENU_V3 : (use_v2 ? IDR_MENU_V2 : IDR_MENU_HTML)" in host,
            "V2/V1 fallback remains available")
    print(f"SOURCE CONTRACT OK: {sum(controls(updated).values())} keyed controls, "
          f"{len(controls(updated))} unique keys; {len(updated)} HTML characters.")
    print("BUILD: NOT RUN | WEBVIEW2: NOT RUN | LIVE: NOT TESTED")


if __name__ == "__main__":
    main()
