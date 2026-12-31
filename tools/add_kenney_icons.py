"""Add the controller button icons to ui_console.pak as UI pictures 40..74 (the CUI_BTN_* ids in
source/ui_console.h), from tools/buttons: part of "Input Prompts" by Kenney (www.kenney.nl), CC0.

Usage: python3 -I add_kenney_icons.py <ui_console.pak in> <ui_console.pak out> <pak_add.py>
"""
import os
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw

pak_in, pak_out, pak_add = sys.argv[1:4]
folder = os.path.join(os.path.dirname(os.path.abspath(__file__)), "buttons")
# id: (picture, height; the game draws them at 17/28 of this)
ICONS = {  # CUI_BTN_*: Wii Remote, Nunchuk and Classic Controller
         42: ("wii_stick_l", 30), 44: ("wii_dpad", 30), 45: ("wii_button_minus", 28), 46: ("wii_button_plus", 28),
         47: ("wii_button_home", 28), 48: ("wii_button_y", 28), 49: ("wii_button_x", 28), 50: ("wii_button_a", 28),
         51: ("gamecube_button_b", 28), 56: ("wii_button_l", 26), 57: ("wii_button_r", 26), 58: ("wii_button_b", 30),
         59: ("wii_button_1", 28), 60: ("wii_button_2", 28), 61: ("wii_stick", 30), 62: ("wii_button_z", 27),
         63: ("wii_button_c", 27), 64: ("wii_button_zl", 28), 65: ("wii_button_zr", 28),
           # CUI_GC_*: GameCube
         66: ("gamecube_button_color_a", 30), 67: ("gamecube_button_color_b", 28), 68: ("gamecube_button_x_tilted", 34),
         69: ("gamecube_button_y_tilted", 28), 70: ("gamecube_button_z", 26), 71: ("gamecube_trigger_l", 28),
         72: ("gamecube_trigger_r", 28), 73: ("gamecube_button_start", 34), 74: ("gamecube_stick", 30)}
tmp = tempfile.mkdtemp()
args = []
for i, (name, h) in ICONS.items():
    im = Image.open(os.path.join(folder, name + ".png")).convert("RGBA")
    im = im.crop(im.getbbox())
    if "color" in name:                                # the letter is a hole: white behind it, to stand out
        back = Image.new("RGBA", im.size, (0, 0, 0, 0))
        r = min(im.size) * 0.42
        ImageDraw.Draw(back).ellipse((im.width / 2 - r, im.height / 2 - r, im.width / 2 + r, im.height / 2 + r), fill="white")
        im = Image.alpha_composite(back, im)
    im = im.resize((round(im.width * h / im.height), h), Image.LANCZOS)
    edge = Image.new("RGBA", (im.width + 2, h + 2), (255, 255, 255, 0))    # (drawn smoothed: a clear edge around it)
    edge.paste(im, (1, 1))
    path = os.path.join(tmp, name + ".png")
    edge.save(path)
    args += ["9", str(i), path]
subprocess.check_call([sys.executable, "-I", pak_add, pak_in, pak_out] + args)
print(f"added {len(ICONS)} button icons")
