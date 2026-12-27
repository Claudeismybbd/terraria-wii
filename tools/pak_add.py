"""Add (or replace) textures in an existing terraview.pak.
Usage: python3 -I pak_add.py <in.pak> <out.pak> <kind> <id> <picture.png> [<kind> <id> <picture.png> ...]"""
import struct
import sys

import numpy as np
from PIL import Image

src, dst = sys.argv[1], sys.argv[2]
adds = [(int(sys.argv[i]), int(sys.argv[i + 1]), sys.argv[i + 2]) for i in range(3, len(sys.argv), 3)]
d = open(src, "rb").read()
assert d[:4] == b"TVPK"
count = struct.unpack(">I", d[4:8])[0]
ents = []
for i in range(count):
    k, lo, w, h, pw, ph, hi, off = struct.unpack(">BBHHHHHI", d[8 + i * 16: 24 + i * 16])
    ents.append([k, lo | (hi << 8), w, h, pw, ph, d[off: off + pw * ph * 2]])
keys = {(k, n) for k, n, _ in adds}
ents = [e for e in ents if (e[0], e[1]) not in keys]
for kind, num, png in adds:

    img = Image.open(png).convert("RGBA")
    w, h = img.size
    pw, ph = (w + 3) & ~3, (h + 3) & ~3
    canvas = Image.new("RGBA", (pw, ph), (0, 0, 0, 0))
    canvas.paste(img, (0, 0))
    a = np.asarray(canvas, dtype=np.uint16)
    r, g, b, al = a[..., 0], a[..., 1], a[..., 2], a[..., 3]
    opaque = 0x8000 | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)
    trans = ((al >> 5) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4)
    px = np.where(al >= 0xE0, opaque, trans).astype(np.uint16)
    raw = px.reshape(ph // 4, 4, pw // 4, 4).transpose(0, 2, 1, 3).reshape(-1).astype(">u2").tobytes()
    ents.append([kind, num, w, h, pw, ph, raw])
ents.sort(key=lambda e: (e[0], e[1]))

header = bytearray(b"TVPK" + struct.pack(">I", len(ents)))
data_start = (8 + 16 * len(ents) + 31) & ~31
blobs = bytearray()
for k, n, w, h, pw, ph, raw in ents:
    header += struct.pack(">BBHHHHHI", k, n & 255, w, h, pw, ph, n >> 8, data_start + len(blobs))
    blobs += raw
    blobs += b"\0" * ((-len(blobs)) % 32)
header += b"\0" * (data_start - len(header))
open(dst, "wb").write(header + blobs)
print(f"{len(ents)} textures, {len(header) + len(blobs)} bytes")
