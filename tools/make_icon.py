"""Make the Homebrew Channel's banner (icon.png, 128 x 48) from the game's title logo.

Usage: python3 -I make_icon.py <Logo.png> <icon.png>
"""
import sys

from PIL import Image

W, H = 128, 48
logo = Image.open(sys.argv[1]).convert("RGBA")
logo = logo.crop(logo.getchannel("A").getbbox())
k = min(W / logo.width, H / logo.height)
size = max(1, round(logo.width * k)), max(1, round(logo.height * k))
# shrink with the colors multiplied by alpha, so the edges don't get a dark or light rim
logo = logo.convert("RGBa").resize(size, Image.LANCZOS).convert("RGBA")
icon = Image.new("RGBA", (W, H), (0, 0, 0, 0))
icon.paste(logo, ((W - size[0]) // 2, (H - size[1]) // 2))
icon.save(sys.argv[2], optimize=True)
