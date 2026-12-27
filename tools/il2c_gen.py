"""Translate Terraria 1.0.6.1's world generator (WorldGen.generateWorld and everything it calls,
including the Liquid code) from .NET IL to C, keeping the game's arithmetic exact:

- float32 values stay C float and float64 stay double (each IL op rounds like .NET on x64),
  and float -> int conversions behave like .NET (conv_i);
- a Tile reference becomes a tile handle (an int); every field read and write goes through
  wg_get_<field> / wg_set_<field>, so the same code runs on an exact tile store (PC checks)
  or the Wii's packed world;
- WorldGen.genRand is .NET's System.Random (netrand.c), so the same seed gives the same
  numbers as the PC game;
- statics become C globals of the right type; WorldGen's and Liquid's static constructors
  are converted too (array sizes and starting values).

Things that don't affect the world (sounds, dust, gore, network, dropped items) become no-ops.

Usage: python3 -I il2c_gen.py <Terraria.exe> <out.c> <out.h>
"""
import struct
import re
import types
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


pe = dnfile.dnPE(sys.argv[1])
md = pe.net.mdtables
method_owner, field_owner = {}, {}
for t in md.TypeDef.rows:
    for r in t.MethodList:
        method_owner[r.row_index] = str(t.TypeName)
    for r in t.FieldList:
        field_owner[r.row_index] = str(t.TypeName)

us_heap = None
for s in pe.net.metadata.streams_list:
    if s.struct.Name in (b"#US", "#US"):
        us_heap = s


def user_string(rid):
    data = bytes(us_heap.__data__)
    i = rid
    n = data[i]
    if n & 0x80 == 0:
        i += 1
    elif n & 0xC0 == 0x80:
        n = ((n & 0x3F) << 8) | data[i + 1]
        i += 2
    else:
        n = ((n & 0x1F) << 24) | (data[i + 1] << 16) | (data[i + 2] << 8) | data[i + 3]
        i += 4
    return data[i:i + n - 1].decode("utf-16-le", "replace") if n else ""


# ---------------- signatures ----------------
def uncompress(b, i):
    x = b[i]
    if x & 0x80 == 0:
        return x, i + 1
    if x & 0xC0 == 0x80:
        return ((x & 0x3F) << 8) | b[i + 1], i + 2
    return ((x & 0x1F) << 24) | (b[i + 1] << 16) | (b[i + 2] << 8) | b[i + 3], i + 4


def typedeforref_name(coded):
    tag, row = coded & 3, coded >> 2
    if tag == 0:
        return str(md.TypeDef.rows[row - 1].TypeName)
    if tag == 1:
        return str(md.TypeRef.rows[row - 1].TypeName)
    return "?spec"


def parse_type(b, i):
    e = b[i]
    i += 1
    prims = {0x01: "void", 0x02: "bool", 0x03: "char", 0x04: "i1", 0x05: "u1", 0x06: "i2", 0x07: "u2",
             0x08: "i4", 0x09: "u4", 0x0A: "i8", 0x0B: "u8", 0x0C: "r4", 0x0D: "r8", 0x0E: "string",
             0x18: "i", 0x19: "u", 0x1C: "object"}
    if e in prims:
        return ("prim", prims[e]), i
    if e in (0x11, 0x12):
        c, i = uncompress(b, i)
        return ("vt" if e == 0x11 else "cls", typedeforref_name(c)), i
    if e == 0x1D:
        el, i = parse_type(b, i)
        return ("sz", el), i
    if e == 0x10:
        el, i = parse_type(b, i)
        return ("ref", el), i
    if e == 0x14:
        el, i = parse_type(b, i)
        rank, i = uncompress(b, i)
        nsz, i = uncompress(b, i)
        for _ in range(nsz):
            _, i = uncompress(b, i)
        nlo, i = uncompress(b, i)
        for _ in range(nlo):
            _, i = uncompress(b, i)
        return ("md", el), i
    if e == 0x15:
        _, i = parse_type(b, i)
        n, i = uncompress(b, i)
        for _ in range(n):
            _, i = parse_type(b, i)
        return ("cls", "?generic"), i
    return ("prim", "unknown%02x" % e), i


def method_sig(blob):
    b = bytes(blob)
    flags = b[0]
    i = 1
    if flags & 0x10:
        _, i = uncompress(b, i)
    n, i = uncompress(b, i)
    ret, i = parse_type(b, i)
    params = []
    for _ in range(n):
        p, i = parse_type(b, i)
        params.append(p)
    return bool(flags & 0x20), params, ret


def field_type(blob):
    t, _ = parse_type(bytes(blob), 1)
    return t


def local_types(tok):
    if tok is None or getattr(tok, "rid", 0) == 0:
        return []
    b = bytes(md.StandAloneSig.rows[tok.rid - 1].Signature.value)
    n, i = uncompress(b, 1)
    out = []
    for _ in range(n):
        while b[i] in (0x45, 0x1F, 0x20):
            i += 1
        t, i = parse_type(b, i)
        out.append(t)
    return out


def tok_info(tok):
    tbl = tok.table
    if tbl == 0x04:
        row = md.Field[tok.rid - 1]
        return ("field", field_owner.get(tok.rid, "?"), str(row.Name), field_type(row.Signature.value))
    if tbl == 0x06:
        m = md.MethodDef.rows[tok.rid - 1]
        hasthis, params, ret = method_sig(m.Signature.value)
        return ("method", method_owner.get(tok.rid, "?"), str(m.Name), hasthis, params, ret)
    if tbl == 0x0A:
        row = md.MemberRef[tok.rid - 1]
        parent = row.Class.row
        pname = str(getattr(parent, "TypeName", "") or getattr(parent, "Name", "") or "") or "ARRAY"
        sig = bytes(row.Signature.value)
        if sig[0] & 0x0F == 0x06:
            return ("field", pname, str(row.Name), field_type(sig))
        hasthis, params, ret = method_sig(sig)
        return ("method", pname, str(row.Name), hasthis, params, ret)
    if tbl == 0x02:
        return ("type", str(md.TypeDef.rows[tok.rid - 1].TypeName))
    if tbl == 0x01:
        return ("type", str(md.TypeRef.rows[tok.rid - 1].TypeName))
    return ("type", "?spec")


# ---------------- type codes ----------------
# i int, f float32, d float64, s string, t tile handle, v Vector2, R Rectangle,
# pv/pR/pf/pd/pi pointers, c Chest*, m Item*, n GenNPC*, q GenLiquid*, b GenLiqBuf*,
# x dummy object, T the tile grid, G a Random (genRand / Main.rand), A<e> arrays.
OBJ = {"Chest": "c", "Item": "m", "NPC": "n", "Liquid": "q", "LiquidBuffer": "b"}


def code_of(t):
    k = t[0]
    if k == "prim":
        p = t[1]
        if p == "r4":
            return "f"
        if p == "r8":
            return "d"
        if p == "string":
            return "s"
        if p == "void":
            return "void"
        if p in ("object",):
            return "x"
        return "i"
    if k == "vt":
        return {"Vector2": "v", "Rectangle": "R"}.get(t[1], "x")
    if k == "cls":
        if t[1] == "Tile":
            return "t"
        if t[1] == "Random":
            return "G"
        return OBJ.get(t[1], "x")
    if k == "sz":
        el = t[1]
        if el[0] == "prim" and el[1] in ("bool", "u1", "i1"):
            return "Ab"
        c = code_of(el)
        return "A" + c if c in ("i", "f", "d", "c", "m", "n", "q", "b", "s") else "Ax"
    if k == "md":
        return "T" if t[1] == ("cls", "Tile") else "x"
    if k == "ref":
        c = code_of(t[1])
        return {"f": "pf", "d": "pd", "i": "pi", "v": "pv", "R": "pR"}.get(c, "x")
    return "x"


CTYPE = {"i": "int", "f": "float", "d": "double", "s": "const char *", "t": "int", "v": "V2", "R": "GRect",
         "pv": "V2 *", "pR": "GRect *", "pf": "float *", "pd": "double *", "pi": "int *",
         "c": "GenChest *", "m": "GenItem *", "n": "GenNPC *", "q": "GenLiquid *", "b": "GenLiqBuf *",
         "x": "int", "T": "int", "G": "NetRand *",
         "Ai": "int *", "Ab": "unsigned char *", "Af": "float *", "Ad": "double *", "Ac": "GenChest **",
         "Am": "GenItem *", "An": "GenNPC *", "Aq": "GenLiquid *", "Ab_": "", "As": "const char **", "Ax": "int"}
# array of LiquidBuffer elements uses its own code to avoid clashing with Ab (bytes)
CTYPE["AB"] = "GenLiqBuf *"
ZERO = {"v": "v2(0, 0)", "R": "grect(0, 0, 0, 0)", "s": '""', "c": "0", "m": "&g_item_dummy", "n": "&g_npc_dummy",
        "q": "&g_liquid_dummy", "b": "&g_liqbuf_dummy", "G": "&g_rand_dummy",
        "pv": "&g_v2_dummy", "pR": "&g_rect_dummy", "pf": "&g_f_dummy", "pd": "&g_d_dummy", "pi": "&g_i_dummy",
        "Ai": "g_ai_dummy", "Ab": "g_ab_dummy", "Af": "g_af_dummy", "Ad": "g_ad_dummy", "Ac": "g_ac_dummy",
        "Am": "g_am_dummy", "An": "g_an_dummy", "Aq": "g_aq_dummy", "AB": "g_aB_dummy", "As": "g_as_dummy"}


def array_code(t):
    c = code_of(t)
    if c == "Ab" and t[0] == "sz" and t[1] == ("cls", "LiquidBuffer"):
        return "AB"
    if t[0] == "sz" and t[1] == ("cls", "LiquidBuffer"):
        return "AB"
    return c


def ccode(t):
    c = array_code(t) if t[0] == "sz" else code_of(t)
    return c


def zero(c):
    return ZERO.get(c, "0")


def ctype(c):
    return CTYPE.get(c, "int")


TILE_FIELDS = {"active", "type", "frameX", "frameY", "frameNumber", "wall", "wallFrameX", "wallFrameY",
               "wallFrameNumber", "liquid", "lava", "lighted", "checkingLiquid", "skipLiquid"}

# statics the runtime provides (not plain globals of the field's type)
SPECIAL_STATIC = {
    ("Main", "tile"): ("T", "0"),
    ("Main", "netMode"): ("i", "0"), ("Main", "dedServ"): ("i", "0"), ("Main", "myPlayer"): ("i", "0"),
    ("Main", "player"): ("Ax", "0"), ("Main", "projectile"): ("Ax", "0"), ("Netplay", "serverSock"): ("Ax", "0"),
    ("Main", "chest"): ("Ac", "g_chest"), ("Main", "npc"): ("An", "g_npc"),
    ("Main", "liquid"): ("Aq", "g_liquid"), ("Main", "liquidBuffer"): ("AB", "g_liqbuf"),
    ("WorldGen", "genRand"): ("G", "&g_genRand"), ("Main", "rand"): ("G", "&g_mainRand"),
}
RUNTIME_STATICS = set()        # Main.* tables and values: defined by the runtime (worldgen.c)


def gname(owner, name):
    return f"g_{owner}_{name}"


# ---------------- which methods ----------------
OWN = {"WorldGen", "Liquid", "LiquidBuffer"}


def find_methods(owner, name):
    out = []
    for idx, m in enumerate(md.MethodDef.rows, 1):
        if method_owner.get(idx) == owner and str(m.Name) == name and m.Rva:
            out.append((idx, m))
    return out


def mkey(owner, name, params):
    return (owner, name, tuple(ccode(p) for p in params))


all_methods = {}       # key -> (idx, MethodDef)
todo = [("WorldGen", "generateWorld")]
seen_names = set()
while todo:
    o, n = todo.pop()
    if (o, n) in seen_names:
        continue
    seen_names.add((o, n))
    for idx, m in find_methods(o, n):
        hasthis, params, ret = method_sig(m.Signature.value)
        all_methods[mkey(o, n, params)] = (idx, m)
        for ins in CilMethodBody(Reader(pe, m.Rva)).instructions:
            if ins.opcode.name in ("call", "callvirt", "newobj") and isinstance(ins.operand, Token):
                info = tok_info(ins.operand)
                if info[0] == "method" and info[1] in OWN:
                    todo.append((info[1], info[2]))
for o in OWN:
    for idx, m in find_methods(o, ".cctor"):
        all_methods[(o, ".cctor", ())] = (idx, m)

overloads = {}
for (o, n, codes) in all_methods:
    overloads.setdefault((o, n), []).append(codes)


def cfunc(o, n, codes):
    base = f"wg_{o}_{n.replace('.', '')}"
    if len(overloads.get((o, n), [])) > 1:
        base += "_" + "".join(c.replace("A", "a") for c in codes)
    return base


used_statics = {}        # gname -> (code, owner, name)


# ---------------- translator ----------------
def flit(x, single):
    if x != x:
        return "(0.0f/0.0f)" if single else "(0.0/0.0)"
    if x in (float("inf"), float("-inf")):
        return ("-" if x < 0 else "") + ("(1.0f/0.0f)" if single else "(1.0/0.0)")
    return f"{float(x).hex()}{'f' if single else ''}"


def num(c, x):
    return x


class Translator:
    def __init__(self, owner, name, codes, idx, m):
        self.owner, self.name, self.idx, self.m = owner, name, idx, m
        self.hasthis, self.params, self.ret = method_sig(m.Signature.value)
        self.cname = cfunc(owner, name, codes)
        body = CilMethodBody(Reader(pe, m.Rva))
        self.body = body
        lt = local_types(body.local_var_sig_tok)
        self.locals = [(array_code(t) if t[0] == "sz" else code_of(t)) for t in lt]
        self.used = set()       # (code, depth) stack slots used
        self.out = []
        self.warn = []

    def local_tok(self):
        # dncil exposes the local signature token through the header
        hdr = getattr(self.body, "header", None)
        tok = getattr(hdr, "local_var_sig_tok", None)
        return tok

    def args(self):
        a = []
        if self.hasthis:
            a.append(("q" if self.owner == "Liquid" else "b" if self.owner == "LiquidBuffer" else "x", "self"))
        for k, p in enumerate(self.params):
            a.append((array_code(p) if p[0] == "sz" else code_of(p), f"a{k}"))
        return a

    def proto(self):
        rc = code_of(self.ret)
        rt = "void" if rc == "void" else ctype(rc)
        ps = ", ".join(f"{ctype(c)} {n}" for c, n in self.args()) or "void"
        return f"{rt} {self.cname}({ps})"

    def var(self, c, d):
        self.used.add((c, d))
        return f"{c.replace('A', 'a')}_{d}"

    def run(self):
        ins_list = list(self.body.instructions)
        targets = set()
        for ins in ins_list:
            if ins.opcode.name.startswith(("b", "leave")) and isinstance(ins.operand, int):
                targets.add(ins.operand)
            if ins.opcode.name == "switch":
                targets.update(ins.operand)
        order = {ins.offset: k for k, ins in enumerate(ins_list)}
        # try/catch regions: entered through setjmp, left through wg_try_pop
        base = ins_list[0].offset          # handler offsets count from the first instruction
        self.ehs = []
        for h0 in (self.body.exception_handlers or []):
            h = types.SimpleNamespace(try_start=h0.try_start + base, try_end=h0.try_end + base,
                                      handler_start=h0.handler_start + base, handler_end=h0.handler_end + base,
                                      kind=h0.exception_type)
            if h.kind != 0:
                self.warn.append(f"exception clause kind {h.kind} (only catch is supported)")
            self.ehs.append(h)
        for h in self.ehs:
            targets.add(h.try_start)
            targets.add(h.handler_start)
        self.volatile = set()
        for ins in ins_list:
            if any(h.try_start <= ins.offset < h.try_end for h in self.ehs) and ins.opcode.name.startswith("stloc"):
                o = ins.opcode.name
                self.volatile.add(int(o.split(".")[1]) if o.split(".")[-1].isdigit() else self.locnum(ins.operand))
            if any(h.try_start <= ins.offset < h.try_end for h in self.ehs) and ins.opcode.name.startswith("starg"):
                self.warn.append(f"starg inside try at {ins.offset:x}")
        stack_at = {}
        work = [(ins_list[0].offset, ())]
        for h in self.ehs:
            work.append((h.handler_start, ("i",)))
        while work:
            off, st = work.pop()
            if off in stack_at:
                if [c for c in stack_at[off]] != [c for c in st]:
                    self.warn.append(f"stack mismatch at {off:x}: {stack_at[off]} vs {st}")
                continue
            stack_at[off] = st
            k = order[off]
            st2, nxt = self.effect(ins_list[k], list(st), dry=True)
            for n in nxt:
                tgt = ins_list[k + 1].offset if n == "next" else n
                work.append((tgt, tuple(st2)))
        for ins in ins_list:
            if ins.offset not in stack_at:
                continue
            if ins.offset in targets:
                self.out.append(f"L_{ins.offset:x}:;")
            for r, h in enumerate(self.ehs):
                if ins.offset == h.try_start:
                    self.var("i", 0)
                    self.emit(f"if (wg_try_top() != &jb{r}) wg_try_push(&jb{r});")
                    self.emit(f"if (setjmp(jb{r})) goto L_{h.handler_start:x};")
            self.effect(ins, list(stack_at[ins.offset]), dry=False)
        return self.out

    def emit(self, s):
        self.out.append("  " + s)

    # value of type c converted for storing into type d
    def conv_store(self, src_c, x, dst_c):
        if dst_c == "f" and src_c in ("d", "i"):
            return f"(float)({x})"
        if dst_c == "d" and src_c in ("f", "i"):
            return f"(double)({x})"
        if dst_c == "i" and src_c in ("f", "d"):
            return f"conv_i({x})"
        return x

    def effect(self, ins, st, dry):
        op = ins.opcode.name
        arg = ins.operand
        E = (lambda s: None) if dry else self.emit
        nxt = ["next"]

        def push(c, expr):
            d = len(st)
            st.append(c)
            E(f"{self.var(c, d)} = {expr};")

        def pop():
            c = st.pop()
            return c, self.var(c, len(st))

        def arith_type(a, b):
            if "d" in (a, b):
                return "d"
            if "f" in (a, b):
                return "f"
            return "i"

        if op == "nop":
            pass
        elif op.startswith("ldarga"):
            self.warn.append("ldarga")
            push("x", "0")
        elif op.startswith("ldarg"):
            if "." in op and op.split(".")[1].isdigit():
                n = int(op.split(".")[1])
            else:
                n = getattr(arg, "index", arg)
                if not isinstance(n, int):
                    n = int(str(n).split("(")[1].rstrip(")"), 16)
            a = self.args()[n]
            push(a[0], a[1])
        elif op.startswith("starg"):
            n = getattr(arg, "index", arg)
            if not isinstance(n, int):
                n = int(str(n).split("(")[1].rstrip(")"), 16)
            c, x = pop()
            a = self.args()[n]
            E(f"{a[1]} = {self.conv_store(c, x, a[0])};")
        elif op.startswith("ldloca"):
            n = self.locnum(arg)
            c = self.locals[n]
            pc = {"v": "pv", "R": "pR", "f": "pf", "d": "pd", "i": "pi"}.get(c, "x")
            push(pc, f"&l{n}" if pc != "x" else "0")
        elif op.startswith("ldloc"):
            n = int(op.split(".")[1]) if op.split(".")[-1].isdigit() else self.locnum(arg)
            push(self.locals[n], f"l{n}")
        elif op.startswith("stloc"):
            n = int(op.split(".")[1]) if op.split(".")[-1].isdigit() else self.locnum(arg)
            c, x = pop()
            lc = self.locals[n]
            if c == lc or (c in ("i", "f", "d") and lc in ("i", "f", "d")):
                E(f"l{n} = {self.conv_store(c, x, lc)};")
            elif lc == "t" or lc in ("x",):
                E(f"l{n} = {x if c in ('t', 'i') else '0'};")
            elif c == "x":
                E(f"l{n} = {zero(lc)};")
            else:
                self.warn.append(f"stloc {lc} <- {c} at {ins.offset:x}")
                E(f"l{n} = {zero(lc)};")
        elif op.startswith("ldc.i4"):
            if op == "ldc.i4.m1":
                val = -1
            elif op in ("ldc.i4", "ldc.i4.s"):
                val = int(arg)
            else:
                val = int(op.split(".")[2])
            push("i", str(val) if val != -2147483648 else "(-2147483647 - 1)")
        elif op == "ldc.r4":
            push("f", flit(float(arg), True))
        elif op == "ldc.r8":
            push("d", flit(float(arg), False))
        elif op == "ldstr":
            s = user_string(arg.rid) if isinstance(arg, StringToken) else str(arg)
            esc = s.replace("\\", "\\\\").replace('"', '\\"')
            push("s", f'"{esc}"')
        elif op == "ldnull":
            push("x", "0")
        elif op == "initobj":
            c, a = pop()
            if c in ("pv", "pR"):
                E(f"*{a} = {zero(c[1:])};")
        elif op == "dup":
            c = st[-1]
            push(c, self.var(c, len(st) - 1))
        elif op == "pop":
            pop()
        elif op in ("add", "sub", "mul", "div", "rem", "and", "or", "xor", "shl", "shr"):
            cb, b = pop()
            ca, a = pop()
            sym = {"add": "+", "sub": "-", "mul": "*", "div": "/", "rem": "%", "and": "&", "or": "|", "xor": "^",
                   "shl": "<<", "shr": ">>"}[op]
            t = arith_type(ca, cb)
            if t == "i":
                if op in ("div", "rem"):
                    push("i", f"idiv_{op}({a}, {b})")
                elif op in ("add", "sub", "mul"):
                    push("i", f"(int)((unsigned)({a}) {sym} (unsigned)({b}))")
                elif op == "shl":
                    push("i", f"(int)((unsigned)({a}) << (({b}) & 31))")
                elif op == "shr":
                    push("i", f"(({a}) >> (({b}) & 31))")
                else:
                    push("i", f"({a} {sym} {b})")
            else:
                if op == "rem":
                    push(t, f"{'fmodf' if t == 'f' else 'fmod'}({a}, {b})")
                else:
                    push(t, f"({a} {sym} {b})")
        elif op == "neg":
            c, a = pop()
            push(c, f"(int)(0u - (unsigned)({a}))" if c == "i" else f"(-{a})")
        elif op in ("ceq", "cgt", "clt", "cgt.un", "clt.un"):
            cb, b = pop()
            ca, a = pop()
            base = op.split(".")[0]
            un = op.endswith(".un")
            if un and ca == "i" and cb == "i":
                sym = {"cgt": ">", "clt": "<"}[base]
                push("i", f"((unsigned)({a}) {sym} (unsigned)({b}))")
            elif un:
                inv = {"cgt": "<=", "clt": ">="}[base]
                push("i", f"(!({a} {inv} {b}))")
            else:
                sym = {"ceq": "==", "cgt": ">", "clt": "<"}[base]
                if ca in ("c", "m", "n", "q", "b", "x") or cb in ("c", "m", "n", "q", "b", "x"):
                    push("i", f"((void *)(intptr_t)({a}) {sym} (void *)(intptr_t)({b}))")
                else:
                    push("i", f"({a} {sym} {b})")
        elif op.startswith("conv."):
            c, a = pop()
            k = op[5:]
            if k == "r4":
                push("f", f"(float)({a})")
            elif k in ("r8", "r.un"):
                push("d", f"(double)({a})")
            elif k == "u1":
                push("i", f"(int)(unsigned char)({'conv_i(' + a + ')' if c in ('f', 'd') else a})")
            elif k == "i1":
                push("i", f"(int)(signed char)({'conv_i(' + a + ')' if c in ('f', 'd') else a})")
            elif k == "i2":
                push("i", f"(int)(short)({'conv_i(' + a + ')' if c in ('f', 'd') else a})")
            elif k == "u2":
                push("i", f"(int)(unsigned short)({'conv_i(' + a + ')' if c in ('f', 'd') else a})")
            elif k in ("i8", "u8"):
                push("i", f"conv_i({a})" if c in ("f", "d") else a)
            else:
                push("i", f"conv_i({a})" if c in ("f", "d") else f"(int)({a})")
        elif op in ("ldsfld", "ldsflda"):
            info = tok_info(arg)
            _, owner, name, ft = info
            if (owner, name) in SPECIAL_STATIC:
                c, e = SPECIAL_STATIC[(owner, name)]
                push(c, e)
            else:
                c = array_code(ft) if ft[0] == "sz" else code_of(ft)
                g = gname(owner, name)
                used_statics[g] = (c, owner, name)
                if op == "ldsflda":
                    pc = {"v": "pv", "R": "pR", "f": "pf", "d": "pd", "i": "pi"}.get(c, "x")
                    push(pc, f"&{g}")
                else:
                    push(c, g)
        elif op == "stsfld":
            info = tok_info(arg)
            _, owner, name, ft = info
            c, x = pop()
            if (owner, name) == ("WorldGen", "genRand"):
                E(f"netrand_seed(&g_genRand, {x});" if c == "i" else "/* genRand */")
            elif (owner, name) == ("Main", "statusText"):
                E(f"wg_status({x});")
            elif (owner, name) in SPECIAL_STATIC:
                pass
            else:
                fc = array_code(ft) if ft[0] == "sz" else code_of(ft)
                g = gname(owner, name)
                used_statics[g] = (fc, owner, name)
                if fc == c or (c in ("i", "f", "d") and fc in ("i", "f", "d")):
                    E(f"{g} = {self.conv_store(c, x, fc)};")
                elif c == "x":
                    E(f"{g} = {zero(fc)};")
                else:
                    self.warn.append(f"stsfld {g} {fc} <- {c}")
        elif op in ("ldfld", "ldflda"):
            info = tok_info(arg)
            _, owner, name, ft = info
            c, x = pop()
            fc = array_code(ft) if ft[0] == "sz" else code_of(ft)
            if c == "t" and name in TILE_FIELDS:
                push("i", f"wg_get_{name}({x})")
            elif c in ("v", "R") and op == "ldfld":
                push(fc, f"({x}).{name}")
            elif c in ("pv", "pR"):
                if op == "ldflda":
                    push({"f": "pf", "i": "pi"}.get(fc, "x"), f"&({x})->{name}")
                else:
                    push(fc, f"({x})->{name}")
            elif c in ("q", "b", "n", "m") and op == "ldfld":
                push(fc, f"({x})->{name}")
            elif c == "c" and name == "item":
                push("Am", f"({x})->item")
            else:
                push(fc if op == "ldfld" else "x", zero(fc) if op == "ldfld" else "0")
        elif op == "stfld":
            info = tok_info(arg)
            _, owner, name, ft = info
            cv, val = pop()
            co, obj = pop()
            fc = array_code(ft) if ft[0] == "sz" else code_of(ft)
            if co == "t" and name in TILE_FIELDS:
                E(f"wg_set_{name}({obj}, {self.conv_store(cv, val, 'i')});")
            elif co in ("pv", "pR"):
                E(f"({obj})->{name} = {self.conv_store(cv, val, fc)};")
            elif co in ("q", "b", "n", "m"):
                E(f"({obj})->{name} = {self.conv_store(cv, val, fc)};")
        elif op.startswith("ldelema"):
            ci, idx = pop()
            ca, a = pop()
            push("x", "0")
            self.warn.append("ldelema")
        elif op.startswith("ldelem"):
            ci, idx = pop()
            ca, a = pop()
            if ca in ("Ai", "Ab"):
                push("i", f"{a}[{idx}]")
            elif ca == "Af":
                push("f", f"{a}[{idx}]")
            elif ca == "Ad":
                push("d", f"{a}[{idx}]")
            elif ca == "Ac":
                push("c", f"{a}[{idx}]")
            elif ca in ("Am", "An", "Aq", "AB"):
                push({"Am": "m", "An": "n", "Aq": "q", "AB": "b"}[ca], f"&{a}[{idx}]")
            elif ca == "As":
                push("s", f"{a}[{idx}]")
            else:
                push("x" if op == "ldelem.ref" else "i", "0")
        elif op.startswith("stelem"):
            cv, val = pop()
            ci, idx = pop()
            ca, a = pop()
            if ca in ("Ai", "Ab"):
                E(f"{a}[{idx}] = {self.conv_store(cv, val, 'i')};")
            elif ca == "Af":
                E(f"{a}[{idx}] = {self.conv_store(cv, val, 'f')};")
            elif ca == "Ad":
                E(f"{a}[{idx}] = {self.conv_store(cv, val, 'd')};")
            else:
                self.warn.append(f"stelem into {ca} <- {cv} at {ins.offset:x} dropped")
        elif op.startswith("ldind"):
            c, a = pop()
            if c in ("pf", "pd", "pi"):
                push(c[1], f"*{a}")
            else:
                push("i", "0")
        elif op.startswith("stind"):
            cv, val = pop()
            c, a = pop()
            if c in ("pf", "pd", "pi"):
                E(f"*{a} = {self.conv_store(cv, val, c[1])};")
        elif op == "box":
            c, a = pop()
            if c == "i":
                push("s", f"wg_itoa({a})")
            elif c in ("f", "d"):
                push("s", f"wg_ftoa({a})")
            else:
                push("s", '""')
        elif op == "newobj":
            info = tok_info(arg)
            owner, name, hasthis, params, ret = info[1:]
            args = [pop() for _ in params][::-1]
            ax = [x for _, x in args]
            if owner == "Vector2":
                push("v", f"v2({self.conv_store(args[0][0], ax[0], 'f')}, {self.conv_store(args[1][0], ax[1], 'f')})")
            elif owner == "Rectangle":
                push("R", f"grect({', '.join(ax)})")
            elif owner == "Tile":
                push("x", "0")             # "new Tile()": only stored into the grid (a reset)
                st[-1] = "N"
            elif owner == "Random":
                push("i", ax[0] if ax else "0")
            else:
                push("x", "0")
        elif op in ("call", "callvirt"):
            info = tok_info(arg)
            if info[0] != "method":
                self.warn.append(f"call to {info}")
                return st, nxt
            owner, name, hasthis, params, ret = info[1:]
            args = [pop() for _ in params][::-1]
            this = pop() if hasthis else None
            ax = [x for _, x in args]
            rc = code_of(ret)

            def result(expr, c=None):
                c = c or rc
                if c == "void":
                    E(f"{expr};")
                else:
                    push(c, expr)

            codes = tuple((array_code(p) if p[0] == "sz" else code_of(p)) for p in params)
            if owner == "ARRAY" and name == "Get" and this and this[0] == "T":
                push("t", f"TH({ax[0]}, {ax[1]})")
            elif owner == "ARRAY" and name == "Set" and this and this[0] == "T":
                if args[2][0] == "N":
                    E(f"wg_tile_reset(TH({ax[0]}, {ax[1]}));")
                elif args[2][0] == "t":
                    E(f"wg_tile_copy(TH({ax[0]}, {ax[1]}), {ax[2]});")
                else:
                    self.warn.append(f"ARRAY::Set with {args[2][0]}")
            elif owner in OWN and (owner, name, codes) in all_methods:
                fn = cfunc(owner, name, codes)
                cargs = ([this[1]] if hasthis else []) + [self.conv_store(c, x, pc) for (c, x), pc in zip(args, codes)]
                result(f"{fn}({', '.join(cargs)})")
            elif owner == "Random" and name == "Next":
                r = this[1] if this and this[0] == "G" else "&g_mainRand"
                if len(ax) == 0:
                    result(f"netrand_next({r})", "i")
                elif len(ax) == 1:
                    result(f"netrand_next_max({r}, {ax[0]})", "i")
                else:
                    result(f"netrand_next_range({r}, {ax[0]}, {ax[1]})", "i")
            elif owner == "Random" and name == "NextDouble":
                r = this[1] if this and this[0] == "G" else "&g_mainRand"
                result(f"netrand_next_double({r})", "d")
            elif owner == "Math" and name == "Abs":
                c = args[0][0]
                result({"i": f"wg_absi({ax[0]})", "f": f"fabsf({ax[0]})", "d": f"fabs({ax[0]})"}.get(c, ax[0]), c)
            elif owner == "Math" and name == "Sqrt":
                result(f"sqrt({ax[0]})", "d")
            elif owner == "Math" and name == "Round":
                result(f"rint({ax[0]})", "d")
            elif owner == "Math" and name in ("Max", "Min"):
                c = arith_type(args[0][0], args[1][0])
                sym = ">" if name == "Max" else "<"
                result(f"(({ax[0]}) {sym} ({ax[1]}) ? ({ax[0]}) : ({ax[1]}))", c)
            elif owner == "String" and name == "Concat":
                result(f"wg_cat({len(ax)}, {', '.join(self.str_arg(c, x) for c, x in args)})", "s")
            elif owner == "Vector2" and name == ".ctor":
                E(f"*{this[1]} = v2({self.conv_store(args[0][0], ax[0], 'f')}, {self.conv_store(args[1][0], ax[1], 'f')});")
            elif owner == "Vector2" and name == "op_Addition":
                result(f"v2add({ax[0]}, {ax[1]})", "v")
            elif owner == "Vector2" and name == "op_Inequality":
                result(f"v2ne({ax[0]}, {ax[1]})", "i")
            elif owner == "Rectangle" and name == ".ctor":
                E(f"*{this[1]} = grect({', '.join(ax)});")
            elif owner == "Item" and name == "SetDefaults":
                if args and args[0][0] == "s":
                    E(f"wg_item_set_name({this[1]}, {ax[0]});")
                else:
                    E(f"wg_item_set({this[1]}, {ax[0]});")
            elif owner == "Chest" and name == "CreateChest":
                result(f"wg_chest_create({ax[0]}, {ax[1]})", "i")
            elif owner == "Chest" and name == "DestroyChest":
                result(f"wg_chest_destroy({ax[0]}, {ax[1]})", "i")
            elif owner == "NPC" and name == "NewNPC":
                result(f"wg_new_npc({', '.join(ax)})", "i")
            elif owner == "Collision" and name == "EmptyTile":
                result("1", "i")
            elif owner == "DateTime" and name == "get_Ticks":
                result("wg_time_ticks()", "i")
            elif owner == "DateTime" and name == "get_Now":
                push("x", "0")
            else:
                # sounds, dust, gore, network, dropped items, signs, console, players: no effect on the world
                if rc != "void":
                    push(rc, zero(rc))
        elif op == "ret":
            if st:
                c, x = pop()
                rc = code_of(self.ret)
                E(f"return {self.conv_store(c, x, rc)};")
            else:
                E("return;" if code_of(self.ret) == "void" else f"return {zero(code_of(self.ret))};")
            nxt = []
        elif op in ("br", "br.s", "leave", "leave.s"):
            if op.startswith("leave"):
                inner = sorted((h for h in self.ehs if h.try_start <= ins.offset < h.try_end and not (h.try_start <= arg < h.try_end)),
                               key=lambda h: h.try_end - h.try_start)
                for h in inner:
                    E(f"wg_try_pop(&jb{self.ehs.index(h)});")
            E(f"goto L_{arg:x};")
            nxt = [arg]
        elif op in ("brtrue", "brtrue.s", "brfalse", "brfalse.s"):
            c, x = pop()
            neg = "!" if "false" in op else ""
            E(f"if ({neg}({x})) goto L_{arg:x};")
            nxt = ["next", arg]
        elif op.split(".")[0] in ("beq", "bne", "blt", "ble", "bgt", "bge"):
            cb, b = pop()
            ca, a = pop()
            base = op.split(".")[0]
            un = ".un" in op
            if base == "bne":
                cond = f"{a} != {b}"
            elif base == "beq":
                cond = f"{a} == {b}"
            elif un and ca == "i" and cb == "i":
                sym = {"blt": "<", "ble": "<=", "bgt": ">", "bge": ">="}[base]
                cond = f"(unsigned)({a}) {sym} (unsigned)({b})"
            elif un:
                inv = {"blt": ">=", "ble": ">", "bgt": "<=", "bge": "<"}[base]
                cond = f"!({a} {inv} {b})"
            else:
                sym = {"blt": "<", "ble": "<=", "bgt": ">", "bge": ">="}[base]
                cond = f"{a} {sym} {b}"
            E(f"if ({cond}) goto L_{arg:x};")
            nxt = ["next", arg]
        elif op == "switch":
            c, x = pop()
            for k, tgt in enumerate(arg):
                E(f"if ({x} == {k}) goto L_{tgt:x};")
            nxt = ["next"] + list(arg)
        elif op == "newarr":
            info = tok_info(arg)
            c, n = pop()
            el = info[1] if info[0] == "type" else "?"
            ac = {"Int32": "Ai", "Boolean": "Ab", "Byte": "Ab", "Single": "Af", "Double": "Ad"}.get(el, "Ax")
            push(ac, f"wg_newarr_{ac[1]}({n})" if ac != "Ax" else "0")
        elif op == "throw":
            c, x = pop()
            E("wg_throw();")
            nxt = []
        else:
            self.warn.append(f"unhandled {op} at {ins.offset:x}")
        return st, nxt

    def str_arg(self, c, x):
        if c == "s":
            return x
        if c == "i":
            return f"wg_itoa({x})"
        return '""'

    @staticmethod
    def locnum(arg):
        if isinstance(arg, int):
            return arg
        s = str(arg)
        return int(s[s.index("(") + 1:s.index(")")], 16)


# ---------------- emit ----------------
out_c, out_h = sys.argv[2], sys.argv[3]
funcs, protos, warns = [], [], 0
for key in sorted(all_methods, key=lambda k: (k[0], k[1], k[2])):
    idx, m = all_methods[key]
    tr = Translator(key[0], key[1], key[2], idx, m)
    code = tr.run()
    for w in tr.warn[:8]:
        print("WARN", tr.cname, w, file=sys.stderr)
    warns += len(tr.warn)
    decl = []
    by = {}
    for c, d in sorted(tr.used):
        by.setdefault(c, []).append(d)
    for c, ds in sorted(by.items()):
        for d in ds:
            decl.append(f"  {ctype(c)} {c.replace('A', 'a')}_{d} = {zero(c)};")
    for n, c in enumerate(tr.locals):
        decl.append(f"  {'volatile ' if n in tr.volatile else ''}{ctype(c)} l{n} = {zero(c)};")
    for r in range(len(tr.ehs)):
        decl.append(f"  jmp_buf jb{r};")
    protos.append(tr.proto() + ";")
    funcs.append(tr.proto() + " {")
    funcs += decl
    funcs += code
    rc = code_of(tr.ret)
    funcs.append("  return;" if rc == "void" else f"  return {zero(rc)};")
    funcs.append("}")
    funcs.append("")

hdr = ["// Generated by tools/il2c_gen.py from Terraria 1.0.6.1 (WorldGen.generateWorld and the Liquid code).",
       "// Do not edit by hand: regenerate instead.",
       "#ifndef TERRAVIEW_WORLDGEN_GEN_H", "#define TERRAVIEW_WORLDGEN_GEN_H", '#include "worldgen_rt.h"', ""]
for g, (c, owner, name) in sorted(used_statics.items()):
    hdr.append(f"extern {ctype(c)} {g};")
hdr.append("")
hdr += protos
hdr += ["", "#endif"]
src = ["// Generated by tools/il2c_gen.py from Terraria 1.0.6.1 (WorldGen.generateWorld and the Liquid code).",
       "// Do not edit by hand: regenerate instead.", '#include "worldgen_gen.h"', ""]
for g, (c, owner, name) in sorted(used_statics.items()):
    src.append(f"{ctype(c)} {g}" + (" = { 0 };" if c in ("v", "R") else f" = {zero(c)};"))
src.append("")
src += funcs
# the game's other converted code has its own g_ globals: these get a prefix of their own
fix = lambda t: re.sub(r"\bg_([A-Za-z])", r"wgg_\1", t)
# "(float)(maxTilesX / 4200)" sizes the jungle, the deserts and the treasure loops. It is an
# integer division, so worlds under 4200 wide (Tiny, the phone version's size) get 0: no
# jungle at all. wg_width_scale keeps the game's value from 4200 up and uses the real
# fraction below it.
_ws = re.compile(r"(  i_0 = g_Main_maxTilesX;\n  i_1 = 4200;\n  i_0 = idiv_div\(i_0, i_1\);\n)  f_0 = \(float\)\(i_0\);")
_site = [0]
def _ws_rep(m):
    _site[0] += 1
    return m.group(1) + "  f_0 = wg_width_scale(i_0, %d);" % (_site[0] - 1)
src = _ws.sub(_ws_rep, "\n".join(src)).split("\n")
open(out_c, "w").write(fix("\n".join(src) + "\n"))
open(out_h, "w").write(fix("\n".join(hdr) + "\n"))
print(f"functions: {len(funcs and protos)}  statics: {len(used_statics)}  warnings: {warns}", file=sys.stderr)
