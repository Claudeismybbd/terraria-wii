"""List the WorldGen methods reachable from a set of roots, with sizes.
Usage: python3 -I callgraph.py <Terraria.exe> Root1 Root2 ..."""
import sys
sys.path.insert(0, __import__("os").path.dirname(__import__("os").path.abspath(__file__)))
from ilmeta import *  # noqa
roots = sys.argv[2:]
seen, sizes, other = set(), {}, set()
todo = list(roots)
while todo:
    n = todo.pop()
    if n in seen:
        continue
    seen.add(n)
    for idx, m in enumerate(md.MethodDef.rows, 1):
        if method_owner.get(idx) != "WorldGen" or str(m.Name) != n or not m.Rva:
            continue
        ins = list(CilMethodBody(Reader(pe, m.Rva)).instructions)
        sizes[n] = sizes.get(n, 0) + len(ins)
        for i in ins:
            if i.opcode.name in ("call", "callvirt", "newobj"):
                info = tok_info(i.operand)
                if info[0] == "method":
                    (todo.append(info[2]) if info[1] == "WorldGen" else other.add(f"{info[1]}::{info[2]}"))
for k, v in sorted(sizes.items(), key=lambda x: -x[1]):
    print(k, v)
print("total", sum(sizes.values()))
print("other calls:", sorted(other))
