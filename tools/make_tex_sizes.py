"""item_tex_gen.c and npc_tex_gen.c: the sizes of the item, NPC and gore pictures.
Usage: python3 -I make_tex_sizes.py <pngdir> <source dir>
"""
import os
import sys
from PIL import Image

png, src = sys.argv[1], sys.argv[2]


def size(name):
    p = os.path.join(png, name + ".png")
    return Image.open(p).size if os.path.exists(p) else (0, 0)


def table(prefix, n):
    return ",\n".join("\t{ %d, %d }" % size(f"{prefix}_{i}") for i in range(n))


with open(os.path.join(src, "item_tex_gen.c"), "w") as f:
    f.write("// Item picture sizes from Images/Item_<type>.xnb (generated). Do not edit by hand.\n")
    f.write("const short item_tex_size[364][2] = {\n" + table("Item", 364) + "\n};\n")
with open(os.path.join(src, "npc_tex_gen.c"), "w") as f:
    f.write("// NPC texture sizes from Images/NPC_<type>.xnb (generated). Do not edit by hand.\n")
    f.write("const short npc_tex_size[74][2] = {\n" + table("NPC", 74) + "\n};\n")
    f.write("const short gore_tex_size[99][2] = {\n" +
            ", ".join("{%d, %d}" % size(f"Gore_{i}") for i in range(99)) + "};\n")
