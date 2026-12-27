"""worldgen_tables.c: Terraria 1.0.6.1's block tables (Main.tileSolid and friends), read from the
`Main.<table>[n] = true` assignments in Main.Initialize.
Usage: python3 -I make_tables.py <Terraria.exe> <out.c>
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ilmeta import *  # noqa: F401,F403  (pe, md, Reader, tok_info, method_owner)

TABLES = [("debuff", 27), ("tileMergeDirt", 107), ("tileCut", 107), ("tileAlch", 107), ("wallHouse", 21),
          ("tileStone", 107), ("tileWaterDeath", 107), ("tileLavaDeath", 107), ("tileTable", 107),
          ("tileBlockLight", 107), ("tileDungeon", 107), ("tileSolidTop", 107), ("tileSolid", 107),
          ("tileNoAttach", 107), ("tileNoFail", 107), ("tileFrameImportant", 107)]
vals = {n: [0] * size for n, size in TABLES}


def ldc(ins):
    n = ins.opcode.name
    if n.startswith("ldc.i4.") and n[7:] not in ("s",):
        return -1 if n[7:] == "m1" else int(n[7:])
    if n in ("ldc.i4", "ldc.i4.s"):
        return int(ins.operand)
    return None


for idx, row in enumerate(md.MethodDef.rows):
    if method_owner.get(idx + 1) != "Main" or str(row.Name) != "Initialize":
        continue
    ins = list(CilMethodBody(Reader(pe, row.Rva)).instructions)
    for i in range(len(ins) - 3):
        if ins[i].opcode.name != "ldsfld" or not ins[i + 3].opcode.name.startswith("stelem"):
            continue
        info = tok_info(ins[i].operand)
        k, v = ldc(ins[i + 1]), ldc(ins[i + 2])
        if info[1] == "Main" and info[2] in vals and k is not None and v is not None:
            vals[info[2]][k] = v

with open(sys.argv[2], "w") as f:
    f.write("// Block tables from Terraria 1.0.6.1's Main.Initialize (made by tools/make_tables.py).\n")
    f.write('#include "worldgen_tables.h"\n')
    for n, size in TABLES:
        f.write(f"unsigned char wgt_{n}[{size}] = {{" + "".join(f"{x}," for x in vals[n]) + "};\n")
