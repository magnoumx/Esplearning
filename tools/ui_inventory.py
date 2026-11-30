"""ui_inventory.py - reproduce the UI-01 counts from the source of truth.

Reads 2_src_port/menu.html and 2_src_port/menu_bridge.h and prints the
numbers quoted in docs/ui/UI_CONTROL_INVENTORY.md. It does not modify either
file. Requires beautifulsoup4 and lxml (pip install --isolated).

Usage: python tools/ui_inventory.py
"""
import re
import sys
from collections import Counter

from bs4 import BeautifulSoup

ROOT = __file__.rsplit("tools", 1)[0]


def schema():
    text = open(ROOT + "2_src_port/menu_bridge.h", encoding="utf-8").read()
    num = r"(0x[0-9A-Fa-f]+|-?\d+)"
    return {
        m.group(1): tuple(int(g, 0) for g in m.groups()[1:])
        for m in re.finditer(r"X\(\s*(\w+)\s*,\s*" + num + r"\s*,\s*" + num + r"\s*,\s*" + num + r"\s*\)", text)
    }


def main():
    cfg = schema()
    html = open(ROOT + "2_src_port/menu.html", encoding="utf-8").read()
    soup = BeautifulSoup(html, "lxml")
    keyed = soup.find_all(attrs={"data-key": True})
    keys = [e["data-key"] for e in keyed]
    unique = set(keys)
    dup = sorted(k for k, n in Counter(keys).items() if n > 1)
    missing = sorted(k for k in cfg if k not in unique)
    binds = soup.find_all(attrs={"data-bind": True})
    colors = soup.find_all(attrs={"data-color": True})
    print("schema keys:", len(cfg))
    print("keyed elements:", len(keyed), "inputs:", sum(1 for e in keyed if e.name == "input"),
          "cycle buttons:", sum(1 for e in keyed if e.name == "button"))
    print("unique keys:", len(unique), "duplicates:", ", ".join(dup) or "-")
    print("keys without any control:", len(missing))
    print("  " + ", ".join(missing))
    print("bind buttons:", len(binds), "| special #bind for aa_key:",
          "yes" if soup.find("button", id="bind") else "no")
    print("colour controls:", len(colors))
    return 0


if __name__ == "__main__":
    sys.exit(main())
