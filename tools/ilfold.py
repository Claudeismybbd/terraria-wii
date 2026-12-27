"""Fold disassembled IL (from ildis.py) into readable pseudo-C: expressions, assignments, gotos.
Usage: python3 -I ilfold.py <file.il> <Method> [from_line to_line]
"""
import re
import sys

lines = open(sys.argv[1]).read().split("\n")
start = next(i for i, l in enumerate(lines) if l.startswith(f"==== ") and l.split("::")[1].startswith(sys.argv[2] + " "))
end = next((i for i in range(start + 1, len(lines)) if lines[i].startswith("====")), len(lines))
ins = []
for l in lines[start + 1:end]:
    m = re.match(r"\s+([0-9a-f]{5}): (\S+) ?(.*)", l)
    if m:
        ins.append((int(m.group(1), 16), m.group(2), m.group(3).strip()))
lo = int(sys.argv[3]) if len(sys.argv) > 4 else 0
hi = int(sys.argv[4]) if len(sys.argv) > 4 else len(ins)
targets = set()
for off, op, arg in ins:
    if op.startswith("b") and arg.isdigit():
        targets.add(int(arg))
st = []
out = []
BIN = {"add": "+", "sub": "-", "mul": "*", "div": "/", "rem": "%", "and": "&", "or": "|", "xor": "^",
       "shl": "<<", "shr": ">>", "ceq": "==", "cgt": ">", "clt": "<", "cgt.un": ">", "clt.un": "<"}
CMP = {"beq": "==", "bne": "!=", "blt": "<", "ble": "<=", "bgt": ">", "bge": ">="}


def name(a):
    a = a.replace("fld ", "")
    return a


def loc(op, arg):
    if op.split(".")[-1].isdigit():
        return "loc" + op.split(".")[-1]
    m = re.search(r"0x([0-9A-Fa-f]+)", arg)
    return "loc" + str(int(m.group(1), 16)) if m else "loc?" + arg


for k, (off, op, arg) in enumerate(ins):
    if off in targets:
        if st:
            out.append(f"   /* stack: {st} */")
        out.append(f"L{off:x}:")
    try:
        if op.startswith("ldarg"):
            n = op.split(".")[-1]
            st.append("this" if n == "0" else f"arg{n}")
        elif op.startswith("ldloca"):
            st.append("&" + loc(op, arg))
        elif op.startswith("ldloc"):
            st.append(loc(op, arg))
        elif op.startswith("stloc"):
            out.append(f"  {loc(op, arg)} = {st.pop()};")
        elif op.startswith("ldc."):
            v = arg if arg else op.split(".")[-1]
            st.append("-1" if v == "m1" else (str(round(float(v), 5)) if "r" in op else v))
        elif op == "ldstr":
            st.append(arg)
        elif op == "ldnull":
            st.append("null")
        elif op in BIN:
            b, a = st.pop(), st.pop()
            st.append(f"({a} {BIN[op]} {b})")
        elif op == "neg":
            st.append(f"-{st.pop()}")
        elif op.startswith("conv"):
            st.append(f"({op[5:]}){st.pop()}")
        elif op in ("ldsfld", "ldsflda"):
            st.append(name(arg))
        elif op == "stsfld":
            out.append(f"  {name(arg)} = {st.pop()};")
        elif op in ("ldfld", "ldflda"):
            o = st.pop()
            st.append(f"{o}.{name(arg).split('::')[-1]}")
        elif op == "stfld":
            v, o = st.pop(), st.pop()
            out.append(f"  {o}.{name(arg).split('::')[-1]} = {v};")
        elif op.startswith("ldelem"):
            i, a = st.pop(), st.pop()
            st.append(f"{a}[{i}]")
        elif op.startswith("stelem"):
            v, i, a = st.pop(), st.pop(), st.pop()
            out.append(f"  {a}[{i}] = {v};")
        elif op.startswith("ldind"):
            st.append(st.pop())
        elif op.startswith("stind"):
            v, a = st.pop(), st.pop()
            out.append(f"  {a} = {v};")
        elif op == "dup":
            st.append(st[-1])
        elif op == "pop":
            out.append(f"  {st.pop()};")
        elif op in ("call", "callvirt", "newobj"):
            # unknown arity: take everything on the stack for readability, mark it
            fn = name(arg)
            if fn.endswith("::Get") and len(st) >= 3:
                y, x, a = st.pop(), st.pop(), st.pop()
                st.append(f"tile[{x},{y}]")
            else:
                args = ", ".join(st)
                st = []
                out.append(f"  CALL {fn}({args})")
                st.append(f"ret({fn.split('::')[-1]})")
        elif op == "ret":
            out.append(f"  return {st.pop() if st else ''};")
            st = []
        elif op in ("br", "br.s"):
            out.append(f"  goto L{int(arg):x};")
        elif op.startswith("brtrue") or op.startswith("brfalse"):
            c = st.pop()
            out.append(f"  if ({'!' if 'false' in op else ''}{c}) goto L{int(arg):x};")
        elif op.split(".")[0] in CMP:
            b, a = st.pop(), st.pop()
            out.append(f"  if ({a} {CMP[op.split('.')[0]]} {b}) goto L{int(arg):x};")
        else:
            out.append(f"  ?? {op} {arg}")
    except IndexError:
        out.append(f"  ?? stack underflow at {op} {arg}")
        st = []
print("\n".join(out))
