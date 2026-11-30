"""extract_icons.py - pull the ESP icon pack out of the game's UI atlases.

The overlay draws sprite icons for vehicles, weapons and world items. The
sprites live in Unity SpriteAtlases, so the rect of every sprite is stored in
the atlas asset and the pixels in its texture. UnityPy reads both; Pillow
trims and rescales.

Usage:
    python tools/extract_icons.py <game_dir> [out_dir]

<game_dir> is the ROB RUN install (the folder that contains ROB RUN_Data).
Defaults to the Steam path; out_dir defaults to 2_src_port/icons.
"""
import os
import sys

import UnityPy
from PIL import Image

ATLASES = [
    ("ui-spriteatlas_assets_carsspriteatlas_hd.bundle", "car_"),
    ("ui-spriteatlas_assets_weaponsspriteatlas_hd.bundle", "weapon_"),
    ("ui-spriteatlas_assets__fullspriteatlas.bundle", "ui_"),
]

MAX_PX = 96


def extract(bundle_path, prefix, out_dir):
    env = UnityPy.load(bundle_path)
    textures = {}
    for obj in env.objects:
        if obj.type.name == "Texture2D":
            textures[obj.path_id] = obj.read().image.convert("RGBA")
    saved = 0
    for obj in env.objects:
        if obj.type.name != "SpriteAtlas":
            continue
        atlas = obj.read()
        names = list(atlas.m_PackedSpriteNamesToIndex)
        for name, entry in zip(names, list(atlas.m_RenderDataMap)):
            data = entry[1]
            tex = textures.get(data.texture.m_PathID)
            if tex is None:
                continue
            r = data.textureRect
            x, y, w, h = r.x, r.y, r.width, r.height
            top = tex.height - (y + h)
            crop = tex.crop((int(round(x)), int(round(top)),
                             int(round(x + w)), int(round(top + h))))
            bbox = crop.getbbox()
            if bbox:
                crop = crop.crop(bbox)
            if max(crop.size) > MAX_PX:
                ratio = MAX_PX / max(crop.size)
                crop = crop.resize(
                    (max(1, round(crop.width * ratio)), max(1, round(crop.height * ratio))),
                    Image.LANCZOS)
            safe = "".join(c if c.isalnum() or c in "_-" else "_" for c in name)
            crop.save(os.path.join(out_dir, prefix + safe + ".png"))
            saved += 1
    return saved


def main():
    game_dir = sys.argv[1] if len(sys.argv) > 1 else \
        r"C:\Program Files (x86)\Steam\steamapps\common\Rob Run"
    out_dir = sys.argv[2] if len(sys.argv) > 2 else \
        os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "2_src_port", "icons")
    bundle_dir = os.path.join(game_dir, "ROB RUN_Data", "StreamingAssets", "aa", "StandaloneWindows64")
    if not os.path.isdir(bundle_dir):
        sys.exit("bundle folder not found: " + bundle_dir)
    os.makedirs(out_dir, exist_ok=True)
    total = 0
    for bundle, prefix in ATLASES:
        path = os.path.join(bundle_dir, bundle)
        if not os.path.isfile(path):
            print("missing", bundle)
            continue
        n = extract(path, prefix, out_dir)
        total += n
        print(f"{prefix:7} {n:4d} sprites")
    print("total", total, "->", out_dir)


if __name__ == "__main__":
    main()
