"""Translate selected .NET methods (Terraria WorldGen.TileFrame / WallFrame) to C.

The IL stack is turned into depth-numbered C variables, so gcc can optimize the
result like hand-written code. Calls the viewer does not need (KillTile, NewItem,
Check* furniture checks, network, sound...) become no-op stubs.

Usage: python3 -I il2c.py <Terraria.exe> <out.c>
"""
import sys
import dnfile
from dncil.cil.body import CilMethodBody
from dncil.cil.body.reader import CilMethodBodyReaderBase
from dncil.clr.token import Token, StringToken


class Reader(CilMethodBodyReaderBase):
    def __init__(self, pe, rva):
        self.pe = pe
        self.offset = pe.get_offset_from_rva(rva)

    def read(self, n):
        data = self.pe.get_data(self.pe.get_rva_from_offset(self.offset), n)
        self.offset += n
        return data

    def tell(self):
        return self.offset

    def seek(self, off):
        self.offset = off
        return off


pe = dnfile.dnPE(sys.argv[1])
md = pe.net.mdtables
method_owner, field_owner = {}, {}
for t in md.TypeDef.rows:
    for r in t.MethodList:
        method_owner[r.row_index] = str(t.TypeName)
    for r in t.FieldList:
        field_owner[r.row_index] = str(t.TypeName)


def sig_info(blob):
    """(hasthis, nparams, returns_value) from a method signature blob."""
    b = bytes(blob)
    flags = b[0]
    i = 1
    if flags & 0x10:          # generic
        i += 1
    n = b[i]
    i += 1
    ret = b[i]
    return bool(flags & 0x20), n, ret != 0x01


def tok_info(tok):
    """Describe a token: kind, owner, name, plus call info for methods."""
    tbl = tok.table
    if tbl == 0x04:
        row = md.Field[tok.rid - 1]
        return ("field", field_owner.get(tok.rid, "?"), str(row.Name))
    if tbl == 0x06:
        row = md.MethodDef[tok.rid - 1]
        return ("method", method_owner.get(tok.rid, "?"), str(row.Name), sig_info(row.Signature.value))
    if tbl == 0x0A:
        row = md.MemberRef[tok.rid - 1]
        parent = row.Class.row
        pname = str(getattr(parent, "TypeName", "") or getattr(parent, "Name", "") or "")
        if not pname:
            pname = "ARRAY"  # TypeSpec parent: multi-dimensional array (Tile[,])
        sig = bytes(row.Signature.value)
        if sig[0] & 0x0F == 0x06:          # field signature
            return ("field", pname, str(row.Name))
        return ("method", pname, str(row.Name), sig_info(sig))
    if tbl in (0x01, 0x02, 0x1B):
        return ("type", "", "")
    return ("?", "", "")


TILE_FIELDS = {"active", "type", "frameX", "frameY", "frameNumber", "wall",
               "wallFrameX", "wallFrameY", "wallFrameNumber", "liquid", "lava",
               "lighted", "checkingLiquid", "skipLiquid"}
STATIC_ARRAYS = {"tileSolid", "tileNoAttach", "tileStone", "tileMergeDirt",
                 "tileFrameImportant", "tileAlch", "tileSolidTop", "tileTable",
                 "tileLavaDeath", "tileWaterDeath", "tileCut", "tileDungeon",
                 "tileBlockLight", "tileShine", "tileNoFail", "wallHouse"}
TRANSLATED = set()   # WorldGen methods being converted (filled in below)


class Translator:
    def __init__(self, name, cname, nargs, returns=False):
        self.name, self.cname, self.nargs, self.returns = name, cname, nargs, returns
        self.max_depth = 1
        self.out = []
        self.statics = set()
        self.local_types = {}
        self.warn = []

    def run(self, body):
        ins_list = list(body.instructions)
        # pass 1: label targets
        targets = set()
        for ins in ins_list:
            if ins.opcode.name.startswith(("b", "leave")) and isinstance(ins.operand, int):
                targets.add(ins.operand)
            if ins.opcode.name == "switch":
                targets.update(ins.operand)
        # pass 2: abstract interpretation of stack types, following control flow
        self.depth_at = {}
        order = {ins.offset: k for k, ins in enumerate(ins_list)}
        stack_types = {}
        work = [(ins_list[0].offset, ())]
        while work:
            off, st = work.pop()
            if off in stack_types:
                if stack_types[off] != st:
                    self.warn.append(f"stack mismatch at {off:x}: {stack_types[off]} vs {st}")
                continue
            stack_types[off] = st
            self.max_depth = max(self.max_depth, len(st) + 2)
            k = order[off]
            ins = ins_list[k]
            st2, nxt = self.effect(ins, list(st), dry=True)
            for n in nxt:
                tgt = ins_list[k + 1].offset if n == "next" else n
                work.append((tgt, tuple(st2)))
        # pass 3: emit
        for ins in ins_list:
            if ins.offset not in stack_types:
                continue                     # unreachable
            if ins.offset in targets:
                self.out.append(f"L_{ins.offset:x}:;")
            self.effect(ins, list(stack_types[ins.offset]), dry=False)
        return self.out

    # ---- helpers ----
    def v(self, typ, depth):
        return {"i": "s", "f": "f", "t": "t", "r": "r", "o": "o", "a": "q"}[typ[0]] + str(depth)

    def emit(self, s):
        self.out.append("  " + s)

    def effect(self, ins, st, dry):
        """Apply one instruction to the type stack; emit C unless dry. Returns (stack, successors)."""
        op = ins.opcode.name
        arg = ins.operand
        E = (lambda s: None) if dry else self.emit
        nxt = ["next"]

        def push(t, expr):
            d = len(st)
            st.append(t)
            E(f"{self.v(t, d)} = {expr};")

        def pop():
            t = st.pop()
            return t, self.v(t, len(st))

        if op == "nop":
            pass
        elif op.startswith("ldarg"):
            n = int(op.split(".")[1]) if "." in op and op.split(".")[1].isdigit() else getattr(arg, "index", arg)
            push("i", f"a{n}")
        elif op.startswith("starg"):
            t, x = pop()
            E(f"a{getattr(arg, 'index', arg)} = (int)({x});")
        elif op.startswith("ldloca"):
            n = arg if isinstance(arg, int) else int(str(arg).split("(")[1].rstrip(")"), 16)
            self.local_types[n] = "r"
            push("r", f"&lr{n}")
        elif op.startswith("ldloc"):
            n = int(op.split(".")[1]) if op.split(".")[-1].isdigit() else self.locnum(arg)
            t = self.local_types.get(n, "i")
            if t == "r":
                push("r", f"&lr{n}")
            else:
                push(t, f"l{t}{n}")
        elif op.startswith("stloc"):
            n = int(op.split(".")[1]) if op.split(".")[-1].isdigit() else self.locnum(arg)
            t, x = pop()
            k = {"o": "i", "q": "i", "a": "i"}.get(t[0], t[0])
            self.local_types.setdefault(n, k)
            k = self.local_types[n]
            if k == "r":
                E(f"lr{n} = *{x};")
            elif k == "t" and t != "t":
                E(f"lt{n} = &g_dummy_tile;")
            elif k != "t" and t == "t":
                E(f"l{k}{n} = 0;")
            else:
                E(f"l{k}{n} = {x};")
        elif op.startswith("ldc.i4"):
            if op == "ldc.i4.m1":
                val = -1
            elif op in ("ldc.i4", "ldc.i4.s"):
                val = int(arg)
            else:
                val = int(op.split(".")[2])
            push("i", str(val))
        elif op in ("ldc.r4", "ldc.r8"):
            push("f", repr(float(arg)))
        elif op == "ldstr":
            push("o", "0")
        elif op == "ldnull":
            push("o", "0")
        elif op == "initobj":
            pop()                                   # clears a struct local: nothing we need
        elif op == "dup":
            t = st[-1]
            push(t, self.v(t, len(st) - 1))
        elif op == "pop":
            pop()
        elif op in ("add", "sub", "mul", "and", "or", "xor", "div", "rem", "shl", "shr"):
            tb, b = pop()
            ta, a = pop()
            sym = {"add": "+", "sub": "-", "mul": "*", "and": "&", "or": "|", "xor": "^",
                   "div": "/", "rem": "%", "shl": "<<", "shr": ">>"}[op]
            if op in ("div", "rem") and ta == "i" and tb == "i":
                push("i", f"({b} ? {a} {sym} {b} : 0)")
            else:
                push("f" if "f" in (ta, tb) else "i", f"{a} {sym} {b}")
        elif op == "neg":
            t, a = pop()
            push(t, f"-{a}")
        elif op in ("ceq", "cgt", "clt", "cgt.un", "clt.un"):
            tb, b = pop()
            ta, a = pop()
            sym = {"ceq": "==", "cgt": ">", "clt": "<", "cgt.un": ">", "clt.un": "<"}[op]
            push("i", f"({a} {sym} {b})")
        elif op.startswith("conv."):
            t, a = pop()
            kind = op[5:]
            if kind in ("r4", "r8", "r.un"):
                push("f", f"(double)({a})")
            elif kind in ("u1", "ovf.u1"):
                push("i", f"(int)(unsigned char)({a})")
            elif kind in ("i2", "ovf.i2"):
                push("i", f"(int)(short)({a})")
            elif kind in ("u2",):
                push("i", f"(int)(unsigned short)({a})")
            else:
                push("i", f"(int)({a})")
        elif op in ("ldsfld", "ldsflda"):
            kind, owner, name = tok_info(arg)[:3]
            if owner == "Main" and name == "tile":
                push("a", "0")                      # the tile grid
            elif name in STATIC_ARRAYS:
                self.statics.add(("arr", name))
                push("a", "0")
                st[-1] = "a:" + name if not dry else st[-1]
                if dry:
                    st[-1] = "a:" + name
            else:
                g = f"g_{owner}_{name}"
                self.statics.add(("int", g))
                push("i", g)
        elif op == "stsfld":
            kind, owner, name = tok_info(arg)[:3]
            t, x = pop()
            g = f"g_{owner}_{name}"
            self.statics.add(("int", g))
            if t in ("i", "f"):
                E(f"{g} = (int)({x});")
        elif op in ("ldfld", "ldflda"):
            kind, owner, name = tok_info(arg)[:3]
            t, x = pop()
            if t == "t" and name in TILE_FIELDS:
                push("i", f"{x}->{name}")
            elif t == "r" and name in ("X", "Y", "Width", "Height"):
                push("i", f"{x}->{name}")
            else:
                push("o" if op == "ldflda" else "i", "0")    # player/projectile data: not used
        elif op == "stfld":
            kind, owner, name = tok_info(arg)[:3]
            tv, val = pop()
            to, obj = pop()
            if to == "t" and name in TILE_FIELDS:
                E(f"{obj}->{name} = (int)({val});")
            elif to == "r" and name in ("X", "Y", "Width", "Height"):
                E(f"{obj}->{name} = (int)({val});")
        elif op.startswith("ldelem"):
            ti, idx = pop()
            ta, a = pop()
            if ta.startswith("a:"):
                push("i", f"{ta[2:]}[(unsigned char)({idx})]")
            else:
                push("o" if op == "ldelem.ref" else "i", "0")
        elif op.startswith("stelem") or op.startswith("stind"):
            n = 3 if op.startswith("stelem") else 2
            for _ in range(n):
                pop()
        elif op.startswith("ldind"):
            pop()
            push("f", "0")
        elif op == "newobj":
            info = tok_info(arg)
            hasthis, n, rv = info[3]
            vals = [pop() for _ in range(n)][::-1]
            if info[1] == "Vector2" and n == 2:          # remembered for Dust.NewDust
                E(f"rt_vx = {vals[0][1]}; rt_vy = {vals[1][1]};")
                push("f", "0")
            else:
                push("t" if info[1] == "Tile" else "o", "&g_dummy_tile" if info[1] == "Tile" else "0")
        elif op in ("call", "callvirt"):
            info = tok_info(arg)
            if info[0] != "method":
                self.warn.append(f"call to non-method {info}")
                return st, nxt
            owner, name, (hasthis, n, rv) = info[1], info[2], info[3]
            args = [pop() for _ in range(n)][::-1]
            this = pop() if hasthis else None
            argx = [a for _, a in args]
            if name == "Get" and owner == "ARRAY":
                push("t", f"vt_get({argx[0]}, {argx[1]})")
            elif name == "Set" and owner == "ARRAY":
                pass
            elif owner == "WorldGen" and name in TRANSLATED:
                if rv:
                    push("i", f"tf_{name}({', '.join(argx)})")
                else:
                    E(f"tf_{name}({', '.join(argx)});")
            elif owner == "Projectile" and name == "NewProjectile":
                push("i", f"rt_new_projectile({', '.join(argx)})")
            elif owner == "Collision" and name == "EmptyTile":
                push("i", f"rt_empty_tile({', '.join(argx)})")
            elif owner == "Chest" and name == "CreateChest":
                push("i", f"rt_create_chest({', '.join(argx)})")
            elif owner == "Chest" and name == "DestroyChest":
                push("i", f"rt_destroy_chest({', '.join(argx)})")
            elif owner == "Item" and name == "NewItem":
                if rv:
                    push("i", f"rt_new_item({', '.join(argx)}{', 0' * (7 - n)})")
                else:
                    E(f"rt_new_item({', '.join(argx)}{', 0' * (7 - n)});")
            elif owner == "Random" and name == "Next":
                if n == 1:
                    push("i", f"rand_next(0, {argx[0]})")
                elif n == 2:
                    push("i", f"rand_next({argx[0]}, {argx[1]})")
                else:
                    push("i", "rand_next(0, 0x7fffffff)")
            elif owner == "Math" and name == "Abs":
                push("i", f"abs({argx[0]})")
            elif owner == "Dust" and name == "NewDust":
                rest = [str(x) for x in argx[1:]]
                expr = f"rt_new_dust(rt_vx, rt_vy, {', '.join(rest)})"
                if rv:
                    push("i", expr)
                else:
                    E(f"{expr};")
            elif owner == "Main" and name == "PlaySound":
                sa = list(argx[:4]) + ["-1", "-1", "1"][len(argx[:4]) - 1:] if len(argx) < 4 else list(argx[:4])
                E(f"rt_sound({', '.join(sa)});")
            elif owner == "Liquid" and name == "AddWater":
                E(f"rt_add_water({argx[0]}, {argx[1]});")
            else:
                self.statics.add(("stub", f"{owner}::{name}"))
                if rv:
                    push("i", "0")
        elif op == "ret":
            if st:
                t, x = pop()
                E(f"return (int)({x});")
            else:
                E("return 0;")
            nxt = []
        elif op in ("br", "br.s", "leave", "leave.s"):
            E(f"goto L_{arg:x};")
            nxt = [arg]
        elif op in ("brtrue", "brtrue.s", "brfalse", "brfalse.s"):
            t, x = pop()
            neg = "!" if "false" in op else ""
            E(f"if ({neg}({x})) goto L_{arg:x};")
            nxt = ["next", arg]
        elif op.split(".")[0] in ("beq", "bne", "blt", "ble", "bgt", "bge"):
            tb, b = pop()
            ta, a = pop()
            sym = {"beq": "==", "bne": "!=", "blt": "<", "ble": "<=", "bgt": ">", "bge": ">="}[op.split(".")[0]]
            E(f"if ({a} {sym} {b}) goto L_{arg:x};")
            nxt = ["next", arg]
        elif op == "switch":
            t, x = pop()
            for k, tgt in enumerate(arg):
                E(f"if ({x} == {k}) goto L_{tgt:x};")
            nxt = ["next"] + list(arg)
        else:
            self.warn.append(f"unhandled {op} at {ins.offset:x}")
        return st, nxt

    @staticmethod
    def locnum(arg):
        if isinstance(arg, int):
            return arg
        s = str(arg)
        return int(s[s.index("(") + 1:s.index(")")], 16)


def find_method(owner, name):
    for idx, m in enumerate(md.MethodDef.rows, start=1):
        if method_owner.get(idx) == owner and str(m.Name) == name:
            return m
    raise SystemExit(f"{owner}::{name} not found")


ROOTS = ["TileFrame", "WallFrame", "KillTile", "PlaceTile", "KillWall", "PlaceWall",
         "SquareTileFrame", "SquareWallFrame", "OpenDoor", "CloseDoor"]


def worldgen_methods(roots):
    """WorldGen methods reachable from roots (by name), in a stable order."""
    seen, todo = [], list(roots)
    while todo:
        n = todo.pop(0)
        if n in seen:
            continue
        seen.append(n)
        m = find_method("WorldGen", n)
        for ins in CilMethodBody(Reader(pe, m.Rva)).instructions:
            if ins.opcode.name in ("call", "callvirt"):
                info = tok_info(ins.operand)
                if info[0] == "method" and info[1] == "WorldGen":
                    todo.append(info[2])
    return seen


def method_sig(name):
    m = find_method("WorldGen", name)
    hasthis, n, rv = sig_info(m.Signature.value)
    return m, n, rv


names = worldgen_methods(ROOTS)
TRANSLATED.update(names)
out = ["// Generated by il2c.py from Terraria 1.0.6.1 WorldGen (block shaping, mining, placing).",
       "// Do not edit by hand: regenerate instead.",
       '#include "frame_rt.h"', "", "", ""]
protos = []
statics = set()
for name in names:
    m, nargs, rv = method_sig(name)
    params = ", ".join(f"int a{k}" for k in range(nargs)) or "void"
    protos.append(f"int tf_{name}({params});")
for name in names:
    m, nargs, rv = method_sig(name)
    tr = Translator(name, f"tf_{name}", nargs, rv)
    code = tr.run(CilMethodBody(Reader(pe, m.Rva)))
    statics |= tr.statics
    for w in tr.warn[:20]:
        print("WARN", name, w, file=sys.stderr)
    maxd = tr.max_depth
    decl = []
    for p, typ in (("s", "int"), ("o", "int"), ("q", "int"), ("f", "double")):
        decl.append(f"  {typ} " + ", ".join(f"{p}{k} = 0" for k in range(maxd)) + ";")
    decl.append("  VTile " + ", ".join(f"*t{k} = 0" for k in range(maxd)) + ";")
    decl.append("  Rect " + ", ".join(f"*r{k} = 0" for k in range(maxd)) + ";")
    for n, t in sorted(tr.local_types.items()):
        if t == "r":
            decl.append(f"  Rect lr{n} = {{0, 0, 0, 0}};")
        elif t == "t":
            decl.append(f"  VTile *lt{n} = 0;")
        elif t == "f":
            decl.append(f"  double lf{n} = 0;")
        else:
            decl.append(f"  int l{t[0]}{n} = 0;")
    params = ", ".join(f"int a{k}" for k in range(nargs)) or "void"
    callargs = ", ".join(f"a{k}" for k in range(nargs))
    out.append(f"static int tf_body_{name}({params}) {{")
    out += decl
    out += code
    out.append("  return 0;")
    out.append("}")
    out.append("")
    seed = "  rand_seed_tile(a0, a1);" if nargs >= 2 else ""
    out += [f"int tf_{name}({params}) {{",
            "  if (++tf_depth > TF_MAX_DEPTH) { tf_depth--; return 0; }",
            seed,
            f"  int r = tf_body_{name}({callargs});",
            "  tf_depth--;", "  return r;", "}", ""]

out[3] = "\n".join(sorted(f"extern int {g};" for k, g in statics if k == "int"))
out[4] = "\n".join(protos)
open(sys.argv[2], "w").write("\n".join(out) + "\n")
print("converted:", len(names), "functions")
print("statics:", sorted(g for k, g in statics if k == "int"))
print("arrays:", sorted(g for k, g in statics if k == "arr"))
print("stubs:", sorted(g for k, g in statics if k == "stub"))
