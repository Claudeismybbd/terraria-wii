"""Makes the generated parts of the installer's window: fonts.h (the Jersey 10 and Jersey 15 fonts, SIL
Open Font License) and setup.ico (Twemoji's pick).    make_gui.py <folder with the .woff2 files and pick.png> <out folder>
"""
import os
import sys

from fontTools.ttLib import TTFont
from PIL import Image

src, out = sys.argv[1:3]
with open(os.path.join(out, "fonts.h"), "w") as h:
    for var, font, name in (("font_regular", "jersey-10", "TWPixel"), ("font_bold", "jersey-15", "TWPixelBold")):
        f = TTFont(os.path.join(src, f"{font}-latin-400-normal.woff2"))
        f.flavor = None
        for r in f["name"].names:                    # each weight gets a family name of its own
            if r.nameID in (1, 4, 16):
                r.string = name
        f["OS/2"].usWeightClass = 400
        tmp = os.path.join(out, "font.tmp")
        f.save(tmp)
        d = open(tmp, "rb").read()
        os.remove(tmp)
        h.write(f"static const unsigned char {var}[] = {{" + ",".join(map(str, d)) + "};\n")

# the installer's icon: the pick emoji from Twemoji (CC BY 4.0)
im = Image.open(os.path.join(src, "pick.png")).convert("RGBA")
im.save(os.path.join(out, "setup.ico"), sizes=[(s, s) for s in (16, 32, 48, 64, 128, 256)])
