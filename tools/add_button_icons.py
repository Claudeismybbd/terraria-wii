"""Cut the controller button icons out of the Wii U edition's bold small font (a Cemu texture dump)
and add them to ui_console.pak as UI pictures 40..65 (the CUI_BTN_* ids in source/ui_console.h).

The font picture is the 1024 x 1024 one in Cemu's dump/textures folder whose second and third rows
end with the button glyphs (3c674000_fmt000b_slice0_mip00_1024x1024_tm04.tga in the user's dump).

Usage: python3 -I add_button_icons.py <wiiu_bold_font.tga> <ui_console.pak in> <ui_console.pak out> <pak_add.py>
"""
import os
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

font, pak_in, pak_out, pak_add = sys.argv[1:5]
im = Image.open(font).convert("RGBA")
a = np.array(im)

# (name, x0, x1, y band) in the order of the CUI_BTN_* enum
ICONS = [("L", 6, 50), ("R", 61, 105), ("LSTICK", 119, 147), ("RSTICK", 165, 191), ("DPAD", 209, 236),
         ("MINUS", 257, 282), ("PLUS", 301, 327), ("HOME", 344, 369), ("Y", 383, 409), ("X", 420, 445),
         ("A", 454, 479), ("B", 488, 513), ("L3", 523, 550), ("R3", 565, 592), ("CZL", 609, 628),
         ("CZR", 648, 667), ("LWIDE", 683, 739), ("RWIDE", 753, 809), ("BTRIG", 822, 844), ("ONE", 857, 883),
         ("TWO", 897, 923), ("NSTICK", 936, 964), ("Z", 978, 1006)]
BANDS = {n: (100, 152) for n, _, _ in ICONS}
ICONS += [("C", 6, 37), ("ZL", 909, 938), ("ZR", 948, 977)]
BANDS.update({"C": (150, 200), "ZL": (55, 100), "ZR": (55, 100)})


def crop(x0, x1, y0, y1):
    sub = a[y0:y1, x0:x1 + 1]
    ys = np.where((sub[..., 3] > 20).any(1))[0]
    return im.crop((x0 - 1, y0 + ys[0] - 1, x1 + 2, y0 + ys[-1] + 2))


tmp = tempfile.mkdtemp()
args = []
for i, (name, x0, x1) in enumerate(ICONS):
    path = os.path.join(tmp, f"btn_{name}.png")
    crop(x0, x1, *BANDS[name]).save(path)
    args += ["9", str(40 + i), path]
subprocess.check_call([sys.executable, "-I", pak_add, pak_in, pak_out] + args)
print(f"added {len(ICONS)} button icons")
