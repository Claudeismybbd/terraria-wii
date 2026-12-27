"""Pack Terraria block/wall PNGs into terraview.pak for the Wii (GX RGB5A3 textures).

Format (big-endian):
  "TVPK" u32 count
  count x { u8 kind (0 = Tiles_N, 1 = Wall_N), u8 id, u16 width, u16 height,
            u16 padded_width, u16 padded_height, u16 id_high, u32 offset }
  texture data, each 32-byte aligned, 4x4-tiled RGB5A3
  kind 2 = player body parts (id = index in PLAYER_PARTS), kind 3 = Player_Hair_<id>,
  kind 4 = other images (id = index in MISC: liquids, tree tops and branches, mushroom caps,
  cursor, inventory slot backs 1-10, heart, trash), kind 5 = item icons (id = item number, Item_<id>;
  ids above 255 keep their high byte in id_high), kind 6 = NPC sheets (NPC_<type>, frames stacked),
  kind 7 = projectiles (Projectile_<type>), kind 8 = gore (Gore_<type>).
  With --armor, a separate armor.pak instead: kind 10, Armor_Head_n = n, Armor_Body_n = 100 + n,
  Armor_Legs_n = 200 + n, Armor_Arm_n = 300 + n (re-laid out like the player sheets).
  Player sheets are a column of 40 x 56 frames, too tall for the Wii (max 1024), so they
  are re-laid out as columns of 10 frames: frame f is at x = (f / 10) * 40, y = (f % 10) * 56.
Usage: python3 -I make_pak.py <pngdir> <out.pak> [playerpngdir]
       python3 -I make_pak.py --armor <pngdir> <armor.pak>
"""
import glob
import os
import re
import struct
import sys

import numpy as np
from PIL import Image

armor = sys.argv[1] == "--armor"
if armor:
    del sys.argv[1]
pngdir, out = sys.argv[1], sys.argv[2]
items = []
ARMOR = {"Armor_Head": 0, "Armor_Body": 100, "Armor_Legs": 200, "Armor_Arm": 300}
if armor:
    for f in glob.glob(os.path.join(pngdir, "Armor_*.png")):
        m = re.match(r"(Armor_[A-Za-z]+)_(\d+)\.png$", os.path.basename(f))
        if m and m.group(1) in ARMOR:
            items.append((10, ARMOR[m.group(1)] + int(m.group(2)), f))
    pngdir = None
for f in glob.glob(os.path.join(pngdir, "*.png")) if pngdir else []:
    m = re.match(r"(Tiles|Wall)_(\d+)\.png$", os.path.basename(f))
    if m:
        items.append((0 if m.group(1) == "Tiles" else 1, int(m.group(2)), f))
MISC = ["Liquid_0", "Liquid_1", "Tree_Tops_0", "Tree_Tops_1", "Tree_Tops_2", "Tree_Branches_0",
        "Tree_Branches_1", "Tree_Branches_2", "Shroom_Tops", "Cursor", "Inventory_Back"] + [f"Inventory_Back{i}" for i in range(2, 11)] + ["Heart", "Trash"] + [f"Chain{i}" if i > 1 else "Chain" for i in range(1, 7)] + ["Mana", "Dust"]
for f in glob.glob(os.path.join(pngdir, "*.png")) if pngdir else []:
    b = os.path.basename(f)[:-4]
    if b in MISC:
        items.append((4, MISC.index(b), f))
def numbered(prefix):
    """(number, file) for <prefix>_<number>.png (not Item_Stack.png and the like)"""
    out = []
    for f in glob.glob(os.path.join(pngdir, prefix + "_*.png")) if pngdir else []:
        m = re.match(re.escape(prefix) + r"_(\d+)\.png$", os.path.basename(f))
        if m:
            out.append((int(m.group(1)), f))
    return out
for n, f in numbered("Gore"):
    items.append((8, n, f))
for n, f in numbered("Projectile"):
    items.append((7, n, f))
for n, f in numbered("NPC"):
    items.append((6, n, f))
for n, f in numbered("Item"):
    items.append((5, n, f))
PLAYER_PARTS = ["Head", "Eye_Whites", "Eyes", "Pants", "Shirt", "Undershirt", "Hands", "Hands2",
                "Undershirt2", "Shoes"]
if len(sys.argv) > 3 and not armor:
    for f in glob.glob(os.path.join(sys.argv[3], "Player_*.png")):
        b = os.path.basename(f)[7:-4]
        if b in PLAYER_PARTS:
            items.append((2, PLAYER_PARTS.index(b), f))
        elif b.startswith("Hair_"):
            items.append((3, int(b[5:]), f))
items.sort()


def relayout(img):
    w, h = img.size
    frames = (h + 55) // 56
    cols = (frames + 9) // 10
    out = Image.new("RGBA", (w * cols, 560), (0, 0, 0, 0))
    for f in range(frames):
        out.paste(img.crop((0, f * 56, w, min(h, f * 56 + 56))), ((f // 10) * w, (f % 10) * 56))
    return out


def rgb5a3(img):
    a = np.asarray(img.convert("RGBA"), dtype=np.uint16)
    r, g, b, al = a[..., 0], a[..., 1], a[..., 2], a[..., 3]
    opaque = (0x8000 | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)).astype(np.uint16)
    trans = (((al >> 5) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4)).astype(np.uint16)
    return np.where(al >= 0xE0, opaque, trans).astype(np.uint16)


header = bytearray(b"TVPK" + struct.pack(">I", len(items)))
entry_size = 16
data_start = (8 + entry_size * len(items) + 31) & ~31
blobs = bytearray()
for kind, num, f in items:
    img = Image.open(f).convert("RGBA")
    if kind in (2, 3, 10):
        img = relayout(img)
    w, h = img.size
    pw, ph = (w + 3) & ~3, (h + 3) & ~3
    canvas = Image.new("RGBA", (pw, ph), (0, 0, 0, 0))
    canvas.paste(img, (0, 0))
    px = rgb5a3(canvas)
    # 4x4 tiles, row of tiles by row of tiles
    tiled = px.reshape(ph // 4, 4, pw // 4, 4).transpose(0, 2, 1, 3).reshape(-1)
    raw = tiled.astype(">u2").tobytes()
    off = data_start + len(blobs)
    header += struct.pack(">BBHHHHHI", kind, num & 255, w, h, pw, ph, num >> 8, off)
    blobs += raw
    blobs += b"\0" * ((-len(blobs)) % 32)
header += b"\0" * (data_start - len(header))
open(out, "wb").write(header + blobs)
print(f"{len(items)} textures, {len(header) + len(blobs)} bytes,"
      f" largest {max((Image.open(f).size for k, _, f in items if k < 2 or 4 <= k < 10), default=None)}")
