"""Decode terraview.pak back to images and compare with the source PNGs.
Usage: python3 -I check_pak.py <pak> <pngdir>
"""
import struct
import sys

import numpy as np
from PIL import Image

pak, pngdir = sys.argv[1], sys.argv[2]
d = open(pak, "rb").read()
assert d[:4] == b"TVPK"
count = struct.unpack(">I", d[4:8])[0]
worst = 0
for i in range(count):
    kind, num, w, h, pw, ph, _, off = struct.unpack(">BBHHHHHI", d[8 + i * 16:24 + i * 16])
    px = np.frombuffer(d, dtype=">u2", count=pw * ph, offset=off).astype(np.uint32)
    px = px.reshape(ph // 4, pw // 4, 4, 4).transpose(0, 2, 1, 3).reshape(ph, pw)
    op = (px & 0x8000) != 0
    r = np.where(op, ((px >> 10) & 31) * 255 // 31, ((px >> 8) & 15) * 17)
    g = np.where(op, ((px >> 5) & 31) * 255 // 31, ((px >> 4) & 15) * 17)
    b = np.where(op, (px & 31) * 255 // 31, (px & 15) * 17)
    a = np.where(op, 255, ((px >> 12) & 7) * 255 // 7)
    dec = np.stack([r, g, b, a], -1)[:h, :w].astype(np.int32)
    if kind in (2, 3):
        continue
    MISC = ["Liquid_0", "Liquid_1", "Tree_Tops_0", "Tree_Tops_1", "Tree_Tops_2", "Tree_Branches_0",
            "Tree_Branches_1", "Tree_Branches_2", "Shroom_Tops", "Cursor", "Inventory_Back"]
    name = MISC[num] if kind == 4 else f"Item_{num}" if kind == 5 else f"{'Tiles' if kind == 0 else 'Wall'}_{num}"
    src = np.asarray(Image.open(f"{pngdir}/{name}.png").convert("RGBA"), dtype=np.int32)
    vis = src[..., 3] > 0
    err = np.abs(dec[..., :3] - src[..., :3])[vis].max() if vis.any() else 0
    aerr = np.abs(dec[..., 3] - src[..., 3]).max()
    worst = max(worst, err)
    if err > 18 or aerr > 40:
        print("BAD", kind, num, err, aerr)
print(f"checked {count} textures, worst color error {worst}/255")
