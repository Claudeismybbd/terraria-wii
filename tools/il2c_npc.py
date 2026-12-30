"""Translate Terraria 1.0.6.1's NPC code (enemies and town NPCs) from .NET IL to C.

Unlike il2c.py (which only needs tiles and ints), this one keeps track of real types:
floats, NPC and Player objects, Vector2 / Rectangle values, arrays and pointers. Each
IL stack slot becomes a C variable named by its type and depth (f3 = float at depth 3,
n1 = NPC* at depth 1...). Objects the Wii port doesn't have (dust, gore, sounds,
network) become dummies that swallow reads and writes.

Usage: python3 -I il2c_npc.py <Terraria.exe> <out.c> <out.h>
"""
import struct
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
method_owner, field_owner, type_fields = {}, {}, {}
for t in md.TypeDef.rows:
    for r in t.MethodList:
        method_owner[r.row_index] = str(t.TypeName)
    type_fields[str(t.TypeName)] = [r.row_index for r in t.FieldList]
    for r in t.FieldList:
        field_owner[r.row_index] = str(t.TypeName)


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
    """-> (type description tuple, next index). ('prim', code) / ('vt', name) / ('cls', name)
    / ('sz', elem) / ('md', elem) / ('ref', inner)"""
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
    if e == 0x14:                              # multi-dim array
        el, i = parse_type(b, i)
        rank, i = uncompress(b, i)
        nsz, i = uncompress(b, i)
        for _ in range(nsz):
            _, i = uncompress(b, i)
        nlo, i = uncompress(b, i)
        for _ in range(nlo):
            _, i = uncompress(b, i)
        return ("md", el), i
    if e == 0x15:                              # generic instance
        _, i = parse_type(b, i)
        n, i = uncompress(b, i)
        for _ in range(n):
            _, i = parse_type(b, i)
        return ("cls", "?generic"), i
    if e == 0x0F:
        el, i = parse_type(b, i)
        return ("ref", el), i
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
    b = bytes(blob)
    t, _ = parse_type(b, 1)
    return t


def local_types(tok):
    if tok is None or getattr(tok, "rid", 0) == 0:
        return []
    b = bytes(md.StandAloneSig.rows[tok.rid - 1].Signature.value)
    n, i = uncompress(b, 1)
    out = []
    for _ in range(n):
        while b[i] in (0x45, 0x1F, 0x20):     # pinned / modifiers
            i += 1
        t, i = parse_type(b, i)
        out.append(t)
    return out


# ---------------- type codes ----------------
VALUE_NAMES = {"Vector2": "v", "Rectangle": "R", "Color": "i"}
CLASS_CODES = {"NPC": "n", "Player": "p", "Tile": "t", "String": "o", "Projectile": "j", "Liquid": "l", "LiquidBuffer": "q", "Dust": "d", "Gore": "e"}
REAL_ARRAY_ELEMS = {"f", "i", "b", "n", "p", "o", "j", "l", "q", "d", "e"}


def code_of(t):
    k = t[0]
    if k == "prim":
        p = t[1]
        if p in ("r4", "r8"):
            return "f"
        if p == "string":
            return "o"
        if p in ("void",):
            return "void"
        if p == "object":
            return "x"
        return "i"
    if k == "vt":
        return VALUE_NAMES.get(t[1], "x")
    if k == "cls":
        if t[1] == "Texture2D":
            return "k"
        return CLASS_CODES.get(t[1], "x")
    if k == "sz":
        el = t[1]
        if el == ("prim", "bool") or el in (("prim", "u1"), ("prim", "i1")):
            return "Ab"
        c = code_of(el)
        if c == "k":
            return "Ak"
        if c == "v":
            return "Av"
        return "A" + (c if c in REAL_ARRAY_ELEMS else "x")
    if k == "md":
        return "T" if t[1] == ("cls", "Tile") else "x"
    if k == "ref":
        c = code_of(t[1])
        if c == "f":
            return "Pf" if t[1][1] == "r4" else "Pd"
        if c == "i":
            return "Pi"
        if c == "v":
            return "w"
        if c == "R":
            return "r"
        return "x"
    return "x"


PREFIX = {"i": "s", "f": "f", "o": "o", "n": "n", "p": "p", "v": "vv", "w": "w", "R": "R", "r": "r",
          "t": "t", "x": "x", "k": "k", "T": "x", "Af": "af", "Ai": "ai", "Ab": "ab", "An": "an",
          "Ap": "ap", "Aj": "aj", "j": "j", "Ao": "ao", "m": "m", "Am": "am", "l": "lq", "Al": "alq", "q": "lb", "Aq": "alb", "d": "du", "Ad": "adu", "e": "go", "Ae": "ago", "Ax": "ax", "Ak": "ak", "Av": "av", "Pf": "pf", "Pd": "pd", "Pi": "pi"}
CTYPE = {"s": "int", "f": "double", "o": "const char *", "n": "NPC *", "p": "GPlayer *", "vv": "V2",
         "w": "V2 *", "R": "Rect", "r": "Rect *", "t": "VTile *", "x": "int", "k": "int",
         "af": "float *", "ai": "int *", "ab": "unsigned char *", "an": "NPC *", "ap": "GPlayer *",
         "aj": "Projectile *", "j": "Projectile *", "m": "GItem *", "am": "GItem *",
         "lq": "Liquid *", "alq": "Liquid *", "lb": "LiquidBuffer *", "alb": "LiquidBuffer *",
         "du": "Dust *", "adu": "Dust *", "go": "Gore *", "ago": "Gore *",
         "ao": "const char **", "ax": "int", "ak": "int", "av": "V2 *", "pf": "float *", "pd": "double *",
         "pi": "int *"}
ZERO = {"s": "0", "f": "0", "o": '""', "n": "&g_npc_dummy", "p": "&g_player_dummy", "vv": "v2(0, 0)",
        "w": "&g_scr_v", "R": "rect4(0, 0, 0, 0)", "r": "&g_scr_r", "t": "&g_scr_tile", "x": "0", "k": "0",
        "af": "g_scr_af", "ai": "g_scr_ai", "ab": "g_scr_ab", "an": "g_npc", "ap": "g_player",
        "aj": "g_proj", "j": "&g_proj_dummy", "m": "&g_item_dummy", "am": "g_inv",
        "lq": "&g_liquid[0]", "alq": "g_liquid", "lb": "&g_liqbuf[0]", "alb": "g_liqbuf",
        "du": "&g_dust_tmp", "adu": "g_dust", "go": "&g_gore_tmp", "ago": "g_gore",
        "ao": "g_scr_ao", "ax": "0", "ak": "0", "av": "&g_scr_v", "pf": "&g_scr_f", "pd": "&g_scr_d",
        "pi": "&g_scr_i"}


def ctype_field(t):
    """C declaration type for a struct field / global of type t (without array size)."""
    k = t[0]
    if k == "prim":
        return {"r4": "float", "r8": "double", "string": "const char *"}.get(t[1], "int")
    if k == "vt":
        return {"Vector2": "V2", "Rectangle": "Rect", "Color": "unsigned int"}.get(t[1], "int")
    if k == "sz":
        el = t[1]
        if el[0] == "prim":
            return {"r4": "float", "r8": "double", "bool": "unsigned char", "u1": "unsigned char",
                    "i1": "signed char", "string": "const char *"}.get(el[1], "int")
        if el == ("vt", "Vector2"):
            return "V2"
        return None
    return None


# ---------------- what gets translated ----------------
def mdef_info(idx):
    m = md.MethodDef.rows[idx - 1]
    hasthis, params, ret = method_sig(m.Signature.value)
    return m, method_owner.get(idx, "?"), str(m.Name), hasthis, params, ret


def method_key(owner, name, params):
    return (owner, name, tuple(code_of(p) for p in params))


def tok_info(tok):
    tbl = tok.table
    if tbl == 0x04:
        row = md.Field[tok.rid - 1]
        static = bool(row.Flags.fdStatic) if hasattr(row.Flags, "fdStatic") else bool(int(row.Flags) & 0x10)
        return ("field", field_owner.get(tok.rid, "?"), str(row.Name), field_type(row.Signature.value), static, tok.rid)
    if tbl == 0x06:
        m, owner, name, hasthis, params, ret = mdef_info(tok.rid)
        return ("method", owner, name, hasthis, params, ret, tok.rid)
    if tbl == 0x0A:
        row = md.MemberRef[tok.rid - 1]
        parent = row.Class.row
        pname = str(getattr(parent, "TypeName", "") or getattr(parent, "Name", "") or "") or "ARRAY"
        sig = bytes(row.Signature.value)
        if sig[0] & 0x0F == 0x06:
            return ("field", pname, str(row.Name), field_type(sig), False, None)
        hasthis, params, ret = method_sig(sig)
        return ("method", pname, str(row.Name), hasthis, params, ret, None)
    if tbl in (0x01, 0x02, 0x1B):
        if tbl == 0x02:
            return ("type", str(md.TypeDef.rows[tok.rid - 1].TypeName))
        if tbl == 0x01:
            return ("type", str(md.TypeRef.rows[tok.rid - 1].TypeName))
        return ("type", "?spec")
    return ("?",)


TRANSLATE_OWNERS = {"NPC", "Collision", "Projectile", "Liquid", "LiquidBuffer", "Dust", "Gore"}
EXTRA = {("Player", "FindClosest"), ("Main", "CalculateDamage"), ("Main", "DamageVar"),
         ("WorldGen", "RoomNeeds"), ("WorldGen", "QuickFindHome"), ("WorldGen", "StartRoomCheck"),
         ("WorldGen", "CheckRoom"), ("WorldGen", "ScoreRoom"), ("Main", "UpdateTime"), ("Main", "HelpText"),
         ("Chest", "SetupShop"), ("WorldGen", "UpdateWorld"), ("WorldGen", "SpawnNPC"),
         ("WorldGen", "SpreadGrass"), ("WorldGen", "PlayerLOS"), ("WorldGen", "GrowTree"), ("WorldGen", "GrowCactus"),
         ("WorldGen", "GrowAlch"), ("WorldGen", "GrowShroom"), ("WorldGen", "PlantAlch"), ("WorldGen", "CheckAlch"),
         ("WorldGen", "dropMeteor"), ("WorldGen", "meteor"), ("WorldGen", "EmptyTileCheck")}
TILE_FIELDS = {"active", "type", "frameX", "frameY", "wall", "liquid", "lava", "frameNumber", "checkingLiquid", "skipLiquid"}
GITEM_FIELDS = {"type": "i", "stack": "i", "name": "o", "pick": "i", "axe": "i", "hammer": "i", "ammo": "i",
                "useAmmo": "i", "createTile": "i", "createWall": "i", "damage": "i", "value": "i", "maxStack": "i"}
SKIP = set()
c_names = {}                           # method rid -> C name


def c_name(owner, name, params, hasthis):
    base = f"{owner}_{name}".replace(".", "")
    sig = "".join(code_of(p) for p in params)
    return base, sig


def body_of(rid):
    m = md.MethodDef.rows[rid - 1]
    if not m.Rva:
        return None
    return CilMethodBody(Reader(pe, m.Rva))


def collect(roots):
    seen, todo = [], list(roots)
    while todo:
        rid = todo.pop(0)
        if rid in seen:
            continue
        seen.append(rid)
        body = body_of(rid)
        if body is None:
            continue
        for ins in body.instructions:
            if ins.opcode.name in ("call", "callvirt", "newobj") and isinstance(ins.operand, Token) and ins.operand.table == 0x06:
                _, owner, name, *_ = tok_info(ins.operand)
                if (owner in TRANSLATE_OWNERS or (owner, name) in EXTRA) and (owner, name) not in SKIP:
                    todo.append(ins.operand.rid)
    return seen


def find_rids(owner, name):
    return [i for i in range(1, len(md.MethodDef.rows) + 1)
            if method_owner.get(i) == owner and str(md.MethodDef.rows[i - 1].Name) == name]


roots = []
for n in ("SetDefaults", "AI", "UpdateNPC", "FindFrame", "StrikeNPC", "NPCLoot", "SpawnNPC", "NewNPC",
          ".ctor", ".cctor", "TargetClosest", "CheckActive", "Transform", "AnyNPCs", "SpawnOnPlayer", "checkDead"):
    roots += find_rids("NPC", n)
for n in ("SetDefaults", "NewProjectile", "Update", "AI", "Kill", "Damage", "FindFrame", ".ctor"):
    roots += find_rids("Projectile", n)
for n in ("UpdateLiquid", "AddWater", "LavaCheck", "DelWater", "Update", ".ctor", ".cctor", "StartPanic", "QuickWater"):
    roots += find_rids("Liquid", n)
roots += find_rids("LiquidBuffer", "AddBuffer") + find_rids("LiquidBuffer", "DelBuffer") + find_rids("LiquidBuffer", ".ctor")
for n in ("NewDust", "UpdateDust", "GetAlpha", "GetColor", ".ctor"):
    roots += find_rids("Dust", n)
for n in ("NewGore", "Update", "GetAlpha", ".ctor"):
    roots += find_rids("Gore", n)
roots += find_rids("NPC", "GetChat") + find_rids("NPC", "SpawnSkeletron") + find_rids("Chest", "SetupShop") + find_rids("Main", "HelpText") + \
    find_rids("Main", "UpdateTime") + find_rids("WorldGen", "UpdateWorld")
for n in ("TileCollision", "WetCollision", "LavaCollision", "CanHit", "SolidTiles", "HurtTiles"):
    roots += find_rids("Collision", n)
RIDS = collect(roots)
# C names, with a suffix for overloads
by_base = {}
for rid in RIDS:
    m, owner, name, hasthis, params, ret = mdef_info(rid)
    base, sig = c_name(owner, name, params, hasthis)
    by_base.setdefault(base, []).append((rid, sig))
for base, lst in by_base.items():
    for rid, sig in lst:
        c_names[rid] = base if len(lst) == 1 else f"{base}_{sig or 'v'}"


# ---------------- globals used ----------------
def gname(owner, name):
    g = f"g_{owner}_{name}"
    return g if g in ("g_Main_maxTilesX", "g_Main_maxTilesY", "g_Main_myPlayer", "g_Main_netMode") else f"n_{owner}_{name}"


used_statics = {}       # cname -> (owner, name, type, rid)
used_npc_fields = set()
used_player_fields = set()
stubs = {}

SPECIAL_STATICS = {("Main", "npc"): ("An", "g_npc"), ("Main", "player"): ("Ap", "g_player"),
                   ("Main", "projectile"): ("Aj", "g_proj"),
                   ("Main", "dust"): ("Ad", "g_dust"), ("Main", "gore"): ("Ae", "g_gore"),
                   ("Main", "goreTexture"): ("Ak", "10000"),
                   ("Main", "liquid"): ("Al", "g_liquid"), ("Main", "liquidBuffer"): ("Aq", "g_liqbuf"), ("Main", "mouseState"): ("x", "0"),
                   ("Main", "tile"): ("T", "0"), ("Main", "npcTexture"): ("Ak", "0"),
                   ("Main", "tileSolid"): ("Ab", "tileSolid"), ("Main", "tileSolidTop"): ("Ab", "tileSolidTop"),
                   ("Main", "rand"): ("x", "0")}
DUMMY_STATIC_ARRAYS = {"dust", "item", "combatText", "itemText", "chest", "sign"}


class Translator:
    def __init__(self, rid):
        m, owner, name, hasthis, params, ret = mdef_info(rid)
        self.rid, self.owner, self.name = rid, owner, name
        self.hasthis, self.params, self.ret = hasthis, params, ret
        self.args = ([("cls", owner)] if hasthis else []) + params
        self.out = []
        self.warn = []
        self.depth_codes = set()
        body = body_of(rid)
        self.body = body
        self.locals = local_types(body.local_var_sig_tok) if body else []

    def v(self, code, depth):
        p = PREFIX[code]
        self.depth_codes.add((p, depth))
        return f"{p}{depth}"

    def emit(self, s):
        self.out.append("  " + s)

    def run(self):
        ins_list = list(self.body.instructions)
        targets = set()
        for ins in ins_list:
            if ins.opcode.name.startswith(("b", "leave")) and isinstance(ins.operand, int):
                targets.add(ins.operand)
            if ins.opcode.name == "switch":
                targets.update(ins.operand)
        order = {ins.offset: k for k, ins in enumerate(ins_list)}
        self.stack_at = {}
        work = [(ins_list[0].offset, ())]
        while work:
            off, st = work.pop()
            if off in self.stack_at:
                if self.stack_at[off] != st:
                    old = self.stack_at[off]
                    if len(old) != len(st):
                        self.warn.append(f"stack depth mismatch at {off:x}: {old} vs {st}")
                continue
            self.stack_at[off] = st
            k = order[off]
            st2, nxt = self.effect(ins_list[k], list(st), dry=True)
            for n in nxt:
                tgt = ins_list[k + 1].offset if n == "next" else n
                work.append((tgt, tuple(st2)))
        for ins in ins_list:
            if ins.offset not in self.stack_at:
                continue
            if ins.offset in targets:
                self.out.append(f"L_{ins.offset:x}:;")
            self.effect(ins, list(self.stack_at[ins.offset]), dry=False)
        return self.out

    # field access on an object expression
    def field_load(self, objcode, obj, owner, name, ftype, addr):
        c = code_of(ftype)
        if objcode == "p" and name == "inventory":
            return "Am", "g_inv"
        if owner == "Chest" and name == "item":
            return "Am", "g_shop"
        if objcode == "m":
            if name in GITEM_FIELDS and not addr:
                return GITEM_FIELDS[name], f"{obj}->{name}"
            return ("o", '""') if name == "name" else ("i", "0")
        if objcode in ("n", "p", "j", "l", "q", "d", "e") and ctype_field(ftype) is None:
            objcode = "x"
        if objcode in ("n", "p", "j", "l", "q", "d", "e"):
            (used_player_fields if objcode == "p" else used_npc_fields).add(name)
            e = f"{obj}->{name}"
            if addr:
                return self.addr_code(c, ftype), f"&{e}"
            if c.startswith("A"):
                return c, e
            return c, e
        if objcode in ("v", "w", "R", "r", "Pf"):
            sep = "." if objcode in ("v", "R") else "->"
            if addr:
                return "Pf" if objcode in ("v", "w") else "Pi", f"&({obj}){sep}{name}"
            return ("f" if objcode in ("v", "w") else "i"), f"({obj}){sep}{name}"
        if objcode == "t":
            if name in TILE_FIELDS:
                return "i", f"{obj}->{name}"
            return "i", "0"
        # dummy object
        if addr:
            return self.addr_code(c, ftype), ZERO[PREFIX[self.addr_code(c, ftype)]]
        return c, ZERO[PREFIX[c]] if c in PREFIX else "0"

    def addr_code(self, c, ftype):
        if c == "f":
            return "Pf" if ftype == ("prim", "r4") else "Pd"
        if c == "i":
            return "Pi"
        if c == "v":
            return "w"
        if c == "R":
            return "r"
        return c

    def effect(self, ins, st, dry):
        op = ins.opcode.name
        arg = ins.operand
        E = (lambda s: None) if dry else self.emit
        nxt = ["next"]

        def push(c, expr):
            d = len(st)
            st.append(c)
            if c == "T":
                return
            E(f"{self.v(c, d)} = {expr};")

        def pop():
            c = st.pop()
            return c, (self.v(c, len(st)) if c != "T" else "0")

        def num(c, x):           # value as a number
            return x if c in ("i", "f", "x", "k") else "0"

        if op == "nop":
            pass
        elif op.startswith("ldarga"):
            n = getattr(arg, "index", arg)
            c = code_of(self.args[n])
            push(self.addr_code(c, self.args[n]) if c in ("f", "i", "v", "R") else c, f"&a{n}")
        elif op.startswith("ldarg"):
            n = int(op.split(".")[1]) if op.split(".")[-1].isdigit() else getattr(arg, "index", arg)
            push(code_of(self.args[n]), f"a{n}")
        elif op.startswith("starg"):
            n = getattr(arg, "index", arg)
            c, x = pop()
            E(f"a{n} = {x};")
        elif op.startswith("ldloca"):
            n = self.locnum(arg)
            t = self.locals[n]
            c = code_of(t)
            pc = self.addr_code(c, t)
            push(pc, f"&l{n}")
        elif op.startswith("ldloc"):
            n = int(op.split(".")[1]) if op.split(".")[-1].isdigit() else self.locnum(arg)
            push(code_of(self.locals[n]), f"l{n}")
        elif op.startswith("stloc"):
            n = int(op.split(".")[1]) if op.split(".")[-1].isdigit() else self.locnum(arg)
            c, x = pop()
            lc = code_of(self.locals[n])
            if lc == c or (lc in ("i", "f") and c in ("i", "f", "x", "k")):
                E(f"l{n} = {x};")
            elif lc in ("i", "x", "k"):
                E(f"l{n} = 0;")
            else:
                E(f"l{n} = {ZERO[PREFIX[lc]] if c in ('x', 'o') and lc not in ('o',) else x};")
        elif op.startswith("ldc.i4"):
            val = -1 if op == "ldc.i4.m1" else int(arg) if op in ("ldc.i4", "ldc.i4.s") else int(op.split(".")[2])
            push("i", str(val))
        elif op == "ldc.i8":
            push("i", str(int(arg)))
        elif op in ("ldc.r4", "ldc.r8"):
            f = float(arg)
            push("f", repr(f) if f == f and abs(f) != float("inf") else "0")
        elif op == "ldstr":
            s = pe.net.user_strings.get(arg.rid).value
            esc = s.replace("\\", "\\\\").replace('"', '\\"')
            push("o", f'"{esc}"')
        elif op == "ldnull":
            push("x", "0")
        elif op == "initobj":
            c, x = pop()
            if c == "w":
                E(f"*{x} = v2(0, 0);")
            elif c == "r":
                E(f"*{x} = rect4(0, 0, 0, 0);")
            elif c in ("Pi", "Pf", "Pd"):
                E(f"*{x} = 0;")
        elif op == "dup":
            c = st[-1]
            push(c, self.v(c, len(st) - 1) if c != "T" else "0")
        elif op == "pop":
            pop()
        elif op in ("add", "sub", "mul", "and", "or", "xor", "div", "rem", "shl", "shr", "div.un", "rem.un", "shr.un"):
            cb, b = pop()
            ca, a = pop()
            base = op.split(".")[0]
            sym = {"add": "+", "sub": "-", "mul": "*", "and": "&", "or": "|", "xor": "^",
                   "div": "/", "rem": "%", "shl": "<<", "shr": ">>"}[base]
            isf = "f" in (ca, cb)
            a, b = num(ca, a), num(cb, b)
            if base in ("div", "rem") and not isf:
                push("i", f"({b} ? {a} {sym} {b} : 0)")
            elif base == "rem" and isf:
                push("f", f"fmod({a}, {b})")
            elif isf and base in ("and", "or", "xor", "shl", "shr"):
                push("i", f"(int)({a}) {sym} (int)({b})")
            else:
                push("f" if isf else "i", f"{a} {sym} {b}")
        elif op == "neg":
            c, a = pop()
            push("f" if c == "f" else "i", f"-({num(c, a)})")
        elif op == "not":
            c, a = pop()
            push("i", f"~({num(c, a)})")
        elif op in ("ceq", "cgt", "clt", "cgt.un", "clt.un"):
            cb, b = pop()
            ca, a = pop()
            sym = {"ceq": "==", "cgt": ">", "clt": "<", "cgt.un": ">", "clt.un": "<"}[op]
            if ca in ("i", "f", "k", "x") and cb in ("i", "f", "k", "x"):
                push("i", f"({a} {sym} {b})")
            elif ca == cb and ca in ("n", "p", "o", "j", "l", "q", "d", "e"):
                push("i", f"({a} {sym} {b})")
            else:   # comparing an object with null
                nonnull = ca if ca not in ("x",) else cb
                push("i", "(1)" if op == "cgt.un" else "(0)")
        elif op.startswith("conv."):
            c, a = pop()
            a = num(c, a)
            kind = op[5:].replace("ovf.", "").replace(".un", "")
            if kind == "r4":
                push("f", f"(float)({a})")
            elif kind in ("r8", "r"):
                push("f", f"(double)({a})")
            elif kind == "u1":
                push("i", f"(int)(unsigned char)({a})")
            elif kind == "i1":
                push("i", f"(int)(signed char)({a})")
            elif kind == "i2":
                push("i", f"(int)(short)({a})")
            elif kind == "u2":
                push("i", f"(int)(unsigned short)({a})")
            else:
                push("i", f"conv_i({a})" if c == "f" else f"(int)({a})")
        elif op in ("ldsfld", "ldsflda"):
            info = tok_info(arg)
            _, owner, name, ftype = info[:4]
            if (owner, name) in SPECIAL_STATICS:
                c, e = SPECIAL_STATICS[(owner, name)]
                push(c, e)
            elif owner == "Vector2" and name in ("Zero", "zeroVector"):
                push("v", "v2(0, 0)")
            elif name in DUMMY_STATIC_ARRAYS and owner == "Main":
                push("Ax", "0")
            else:
                c = code_of(ftype)
                g = gname(owner, name)
                if c in ("x", "k", "Ax", "Ak") or ctype_field(ftype) is None and not c.startswith("A") and c not in ("i", "f", "o", "v", "R"):
                    push(c if c in PREFIX else "x", ZERO.get(PREFIX.get(c, "x"), "0"))
                else:
                    used_statics[g] = (owner, name, ftype, info[5])
                    if op == "ldsflda":
                        push(self.addr_code(c, ftype), f"&{g}")
                    else:
                        push(c, g)
        elif op == "stsfld":
            info = tok_info(arg)
            _, owner, name, ftype = info[:4]
            c, x = pop()
            fc = code_of(ftype)
            if fc in ("i", "f", "o", "v", "R") and (owner, name) not in SPECIAL_STATICS:
                g = gname(owner, name)
                used_statics[g] = (owner, name, ftype, info[5])
                if fc == c or (fc in ("i", "f") and c in ("i", "f")):
                    E(f"{g} = {x};")
        elif op in ("ldfld", "ldflda"):
            info = tok_info(arg)
            _, owner, name, ftype = info[:4]
            c, x = pop()
            rc, e = self.field_load(c, x, owner, name, ftype, op == "ldflda")
            push(rc, e)
        elif op == "stfld":
            info = tok_info(arg)
            _, owner, name, ftype = info[:4]
            cv, val = pop()
            co, obj = pop()
            fc = code_of(ftype)
            if co == "m":
                if name in GITEM_FIELDS and (GITEM_FIELDS[name] == cv or (cv in ("i", "f") and GITEM_FIELDS[name] == "i")):
                    E(f"{obj}->{name} = {num(cv, val) if cv != 'o' else val};")
            elif co in ("n", "p", "j", "l", "q", "d", "e") and ctype_field(ftype) is None:
                pass
            elif co in ("n", "p", "j", "l", "q", "d", "e"):
                (used_player_fields if co == "p" else used_npc_fields).add(name)
                if fc.startswith("A"):
                    if cv.startswith("A") and val not in ("0",) and not val.startswith("g_scr") and cv == fc:
                        E(f"/* array field {name} replaced */")
                    # new arrays: the C struct already has the storage; clear it
                    E(f"memset({obj}->{name}, 0, sizeof {obj}->{name});")
                elif fc == cv or (fc in ("i", "f") and cv in ("i", "f", "x", "k")):
                    E(f"{obj}->{name} = {num(cv, val) if fc in ('i', 'f') else val};")
                elif fc == "o" and cv == "x":
                    E(f'{obj}->{name} = "";')
            elif co in ("w", "r", "v", "R"):
                if co in ("w", "r"):
                    E(f"{obj}->{name} = {num(cv, val)};")
            elif co == "t":
                if name in TILE_FIELDS:
                    E(f"{obj}->{name} = {num(cv, val)}; nt_store({obj});")
        elif op == "ldlen":
            c, a = pop()
            push("i", {"An": "MAX_NPCS", "Ap": "MAX_PLAYERS", "Aj": "MAX_PROJ", "Al": "MAX_LIQUID", "Aq": "MAX_LIQBUF", "Ad": "MAX_DUST", "Ae": "MAX_GORE"}.get(c, "256"))
        elif op.startswith("ldelema"):
            ci, idx = pop()
            ca, a = pop()
            if ca == "Av":
                push("w", f"&{a}[{idx}]")
            elif ca in ("An", "Ap", "Aj", "Al", "Aq", "Ad", "Ae"):
                push(ca[1], f"&{a}[{idx}]")
            elif ca == "Af":
                push("Pf", f"&{a}[{idx}]")
            elif ca == "Ai":
                push("Pi", f"&{a}[{idx}]")
            else:
                push("x", "0")
        elif op.startswith("ldelem"):
            ci, idx = pop()
            ca, a = pop()
            if ca in ("Af", "Ai", "Ab", "Ao"):
                push({"Af": "f", "Ai": "i", "Ab": "i", "Ao": "o"}[ca], f"{a}[{idx}]")
            elif ca in ("An", "Ap", "Aj", "Am", "Al", "Aq", "Ad", "Ae"):
                push(ca[1], f"&{a}[{idx}]")
            elif ca == "Ak":
                push("k", idx if a == "0" else f"({a} + {idx})")
            elif ca == "Av":
                push("v", f"{a}[{idx}]")
            else:
                push("i" if op != "ldelem.ref" else "x", "0")
        elif op.startswith("stelem"):
            cv, val = pop()
            ci, idx = pop()
            ca, a = pop()
            if ca in ("Af", "Ai", "Ab") and cv in ("i", "f", "x", "k"):
                E(f"{a}[{idx}] = {num(cv, val)};")
            elif ca in ("An", "Ap", "Aj", "Al", "Aq", "Ad", "Ae") and cv == ca[1]:
                E(f"{a}[{idx}] = *{val};")
            elif ca == "Ao" and cv == "o":
                E(f"{a}[{idx}] = {val};")
        elif op.startswith("ldind"):
            c, a = pop()
            if c in ("Pf", "Pd"):
                push("f", f"*{a}")
            elif c == "Pi":
                push("i", f"*{a}")
            elif c == "w":
                push("v", f"*{a}")
            else:
                push("i", "0")
        elif op.startswith("stind"):
            cv, val = pop()
            c, a = pop()
            if c in ("Pf", "Pd", "Pi"):
                E(f"*{a} = {num(cv, val)};")
        elif op == "ldobj":
            c, a = pop()
            push("v" if c == "w" else "R" if c == "r" else "i", f"*{a}" if c in ("w", "r") else "0")
        elif op == "stobj":
            cv, val = pop()
            c, a = pop()
            if c in ("w", "r"):
                E(f"*{a} = {val};")
        elif op == "newarr":
            pop()
            push("Ax", "0")
        elif op in ("box", "unbox", "unbox.any", "castclass", "isinst"):
            if op != "box":
                pass
        elif op == "ldtoken":
            push("x", "0")
        elif op == "newobj":
            info = tok_info(arg)
            owner, name, hasthis, params = info[1], info[2], info[3], info[4]
            args = [pop() for _ in params][::-1]
            ax = [num(c, x) if c in ("i", "f", "x", "k") else x for c, x in args]
            if owner == "Vector2" and len(ax) == 2:
                push("v", f"v2({ax[0]}, {ax[1]})")
            elif owner == "Rectangle" and len(ax) == 4:
                push("R", f"rect4({', '.join(ax)})")
            elif owner == "Color":
                fl = any(code_of(p) == "f" for p in params)
                vals = [f"(int)(({a}) * 255)" if fl else a for a in ax] + ["255"] * (4 - len(ax))
                push("i", f"rgba({', '.join(vals[:4])})")
            elif owner == "NPC":
                push("n", "npc_new_object()")
            elif owner == "Projectile":
                push("j", "proj_new_object()")
            elif owner == "Dust":
                push("d", "&g_dust_tmp")
            elif owner == "Gore":
                push("e", "&g_gore_tmp")
            elif owner in ("Liquid", "LiquidBuffer"):
                push("l" if owner == "Liquid" else "q", "&g_liq_tmp" if owner == "Liquid" else "&g_liqbuf_tmp")
            elif owner == "Tile":
                push("t", "&g_scr_tile")
            else:
                push("x", "0")
        elif op in ("call", "callvirt"):
            self.do_call(arg, st, E, push, pop, num)
        elif op == "ret":
            rc = code_of(self.ret)
            if st:
                c, x = pop()
                if rc in ("i", "f"):
                    E(f"return {num(c, x)};")
                elif rc == c:
                    E(f"return {x};")
                else:
                    E(f"return {ZERO[PREFIX[rc]]};")
            else:
                E("return;" if rc == "void" else f"return {ZERO[PREFIX[rc]]};")
            nxt = []
        elif op in ("br", "br.s", "leave", "leave.s"):
            E(f"goto L_{arg:x};")
            nxt = [arg]
        elif op in ("brtrue", "brtrue.s", "brfalse", "brfalse.s"):
            c, x = pop()
            neg = "!" if "false" in op else ""
            if c in ("i", "f", "k", "x") or c in ("n", "p", "o", "t", "j", "l", "q", "d", "e"):
                E(f"if ({neg}({x})) goto L_{arg:x};")
            nxt = ["next", arg]
        elif op.split(".")[0] in ("beq", "bne", "blt", "ble", "bgt", "bge"):
            cb, b = pop()
            ca, a = pop()
            sym = {"beq": "==", "bne": "!=", "blt": "<", "ble": "<=", "bgt": ">", "bge": ">="}[op.split(".")[0]]
            E(f"if ({num(ca, a)} {sym} {num(cb, b)}) goto L_{arg:x};")
            nxt = ["next", arg]
        elif op == "switch":
            c, x = pop()
            for k, tgt in enumerate(arg):
                E(f"if ({x} == {k}) goto L_{tgt:x};")
            nxt = ["next"] + list(arg)
        elif op in ("endfinally", "throw", "rethrow"):
            nxt = [] if op != "endfinally" else ["next"]
        else:
            self.warn.append(f"unhandled {op} at {ins.offset:x}")
        return st, nxt

    def do_call(self, arg, st, E, push, pop, num):
        info = tok_info(arg)
        if info[0] != "method":
            return
        _, owner, name, hasthis, params, ret, rid = info
        args = [pop() for _ in params][::-1]
        this = pop() if hasthis else None
        rc = code_of(ret)
        ax = [num(c, x) if c in ("i", "f", "x", "k") else x for c, x in args]

        def result(expr):
            if rc == "void":
                E(f"{expr};")
            else:
                push(rc, expr)

        def zero():
            if rc != "void":
                push(rc, ZERO[PREFIX[rc]] if rc in PREFIX else "0")

        if rid in c_names:
            allargs = ([this[1]] if hasthis else []) + [
                x if c not in ("x",) or code_of(p) in ("i", "f") else ZERO.get(PREFIX.get(code_of(p), "x"), "0")
                for (c, x), p in zip(args, params)]
            result(f"{c_names[rid]}({', '.join(allargs)})")
            return
        key = (owner, name)
        if owner == "ARRAY" and name == "Get":
            push("t", f"nt_get({ax[0]}, {ax[1]})")
        elif owner == "ARRAY":
            zero()
        elif key == ("Vector2", ".ctor"):
            E(f"*{this[1]} = v2({ax[0]}, {ax[1]});")
        elif key == ("Rectangle", ".ctor"):
            E(f"*{this[1]} = rect4({', '.join(ax)});")
        elif key == ("Vector2", "op_Addition"):
            push("v", f"v2add({ax[0]}, {ax[1]})")
        elif key == ("Vector2", "op_Subtraction"):
            push("v", f"v2sub({ax[0]}, {ax[1]})")
        elif key == ("Vector2", "op_Multiply"):
            if args[1][0] == "v":
                push("v", f"v2mul2({ax[0]}, {ax[1]})")
            else:
                push("v", f"v2mul({ax[0]}, {ax[1]})")
        elif key == ("Vector2", "op_Division"):
            push("v", f"v2mul({ax[0]}, 1.0 / ({ax[1]}))")
        elif key in (("Vector2", "op_Inequality"), ("Vector2", "op_Equality")):
            eq = f"(({ax[0]}).X == ({ax[1]}).X && ({ax[0]}).Y == ({ax[1]}).Y)"
            push("i", eq if name == "op_Equality" else f"!{eq}")
        elif key == ("Vector2", "Normalize") and hasthis:
            E(f"v2normalize({this[1]});")
        elif key == ("Vector2", "Length"):
            push("f", f"v2len(*{this[1]})" if this[0] == "w" else f"v2len({this[1]})")
        elif key == ("Vector2", "Distance"):
            push("f", f"v2len(v2sub({ax[0]}, {ax[1]}))")
        elif key == ("Rectangle", "Intersects"):
            other = ax[0] if args[0][0] == "R" else f"*{ax[0]}"
            push("i", f"rect_hit(*{this[1]}, {other})" if this[0] == "r" else f"rect_hit({this[1]}, {other})")
        elif owner == "Random":
            if name == "Next":
                if len(ax) == 1:
                    push("i", f"rand_next(0, {ax[0]})")
                elif len(ax) == 2:
                    push("i", f"rand_next({ax[0]}, {ax[1]})")
                else:
                    push("i", "rand_next(0, 0x7fffffff)")
            elif name == "NextDouble":
                push("f", "rand_double()")
            else:
                zero()
        elif owner == "Math":
            fl = any(code_of(p) == "f" for p in params)
            fn = {"Abs": "fabs" if fl else "abs", "Sqrt": "sqrt", "Atan2": "atan2", "Cos": "cos", "Sin": "sin",
                  "Max": "fmax" if fl else "imax", "Min": "fmin" if fl else "imin", "Pow": "pow",
                  "Floor": "floor", "Ceiling": "ceil", "Round": "round_even", "Sign": "sign"}.get(name)
            if fn:
                push(rc, f"{fn}({', '.join(ax)})")
            else:
                zero()
        elif owner == "MathHelper" and name == "Clamp":
            push("f", f"fclamp({', '.join(ax)})")
        elif owner == "String" and name in ("op_Equality", "op_Inequality"):
            a = ax[0] if args[0][0] == "o" else '""'
            b = ax[1] if args[1][0] == "o" else '""'
            push("i", f"{'' if name == 'op_Equality' else '!'}str_eq({a}, {b})")
        elif owner == "Texture2D" and name in ("get_Height", "get_Width") and this and this[0] == "k":
            push("i", f"npc_tex_{'h' if name == 'get_Height' else 'w'}({this[1]})")
        elif key == ("Item", "NewItem"):
            result(f"rt_new_item({', '.join(ax[:7])}{', 0' * (7 - len(ax))})")
        elif key == ("Item", "SetDefaults") and this and this[0] == "m":
            if args and args[0][0] == "o":
                E(f"item_set_name({this[1]}, {ax[0]});")
            elif args:
                E(f"item_set_type({this[1]}, {ax[0]});")
        elif owner == "String" and name == "Concat":
            parts = []
            for c, x in args:
                parts.append(x if c == "o" else f"str_int({x})" if c in ("i", "k") else f"str_float({x})" if c == "f" else '""')
            push("o", f"str_cat({len(parts)}, {', '.join(parts)})")
        elif owner == "MouseState" and name in ("get_X", "get_Y"):
            push("i", f"rt_mouse_{name[-1].lower()}()")
        elif key == ("WorldGen", "SquareTileFrame"):
            result(f"rt_square_frame({ax[0]}, {ax[1]})")
        elif key == ("WorldGen", "PlaceTile"):
            dflt = ["0", "0", "-1", "0"]
            rest = list(ax[3:7]) + dflt[len(ax[3:7]):]
            result(f"rt_wg_place_tile({ax[0]}, {ax[1]}, {ax[2]}, {', '.join(rest)})")
        elif key == ("WorldGen", "PlaceAlch"):
            result(f"rt_place_alch({ax[0]}, {ax[1]}, {ax[2]})")
        elif key == ("WorldGen", "RangeFrame"):
            result(f"rt_range_frame({ax[0]}, {ax[1]}, {ax[2]}, {ax[3]})")
        elif key == ("WorldGen", "SquareWallFrame"):
            result(f"rt_square_frame({ax[0]}, {ax[1]})")
        elif key == ("WorldGen", "KillWall"):
            result(f"rt_proj_kill_wall({ax[0]}, {ax[1]})")
        elif key == ("Player", "AddBuff") and this:
            result(f"rt_player_add_buff({this[1]}, {ax[0]}, {ax[1]})")
        elif key == ("Player", "getDeathMessage"):
            push("o", '""')
        elif key == ("WorldGen", "OpenDoor"):
            result(f"rt_npc_door(1, {ax[0]}, {ax[1]}, {ax[2]})")
        elif key == ("WorldGen", "CloseDoor"):
            result(f"rt_npc_door(0, {ax[0]}, {ax[1]}, 0)")
        elif key == ("WorldGen", "KillTile"):
            result(f"rt_npc_kill_tile({ax[0]}, {ax[1]}, {ax[2] if len(ax) > 2 else 0})")
        elif key == ("NPC", "HitEffect"):
            result(f"rt_npc_hit_effect({this[1]}, {', '.join(ax) or '0, 0'})")
        elif key == ("CombatText", "NewText"):
            result(f"rt_combat_text({ax[0]}, {ax[1]}, {ax[2]}, {ax[3] if len(ax) > 3 else 0})")
        elif key == ("Main", "NewText"):
            result(f"rt_new_text({ax[0] if args[0][0] == 'o' else chr(34) * 2})")
        elif key == ("Lighting", "addLight"):
            result(f"rt_add_light({', '.join(ax)})")
        elif key == ("Main", "PlaySound"):
            sa = list(ax[:4]) + ["-1", "-1", "1"][len(ax[:4]) - 1:] if len(ax) < 4 else list(ax[:4])
            result(f"rt_sound({', '.join(sa)})")
        elif owner == "Color" and name in ("get_R", "get_G", "get_B", "get_A") and this:
            sh = {"get_R": 24, "get_G": 16, "get_B": 8, "get_A": 0}[name]
            push("i", f"((int)(*(unsigned int *)({this[1]}) >> {sh}) & 255)")
        elif owner == "Color" and name == ".ctor" and this:
            fl = any(code_of(p) == "f" for p in params)
            vals = [f"(int)(({x}) * 255)" if fl else x for x in ax] + ["255"] * (4 - len(ax))
            E(f"*(unsigned int *)({this[1]}) = rgba({', '.join(vals[:4])});")
        elif key == ("Lighting", "GetColor"):
            result(f"rt_light_color({ax[0]}, {ax[1]})")
        elif key == ("Main", "StartInvasion"):
            E("rt_start_invasion();")
        elif key == ("Sign", "ReadSign"):
            result(f"rt_read_sign({ax[0]}, {ax[1]})")
        elif key == ("Sign", "TextSign"):
            E(f"rt_text_sign({ax[0]}, {ax[1]});")
        elif key == ("Player", "Hurt") and this:
            result(f"rt_player_hurt({this[1]}, {', '.join(ax)})")
        else:
            stubs[f"{owner}::{name}"] = stubs.get(f"{owner}::{name}", 0) + 1
            zero()

    @staticmethod
    def locnum(arg):
        if isinstance(arg, int):
            return arg
        if hasattr(arg, "index"):
            return arg.index
        s = str(arg)
        return int(s[s.index("(") + 1:s.index(")")], 16)


# ---------------- generate ----------------
funcs, protos, warns = [], [], []
for rid in RIDS:
    tr = Translator(rid)
    if tr.body is None:
        continue
    code = tr.run()
    rcode = code_of(tr.ret)
    rtype = "void" if rcode == "void" else CTYPE[PREFIX[rcode]]
    params = ", ".join(f"{CTYPE[PREFIX[code_of(a)]] if code_of(a) in PREFIX else 'int'} a{k}"
                       for k, a in enumerate(tr.args)) or "void"
    proto = f"{rtype} {c_names[rid]}({params})"
    protos.append(proto + ";")
    decl = []
    bycode = {}
    for p, d in tr.depth_codes:
        bycode.setdefault(p, set()).add(d)
    for p, ds in sorted(bycode.items()):
        z = ZERO[p] if p in ZERO else "0"
        ct = CTYPE[p]
        if ct.endswith("*"):
            decl.append(f"  {ct[:-1].rstrip()} " + ", ".join(f"*{p}{d} = {z}" for d in sorted(ds)) + ";")
        else:
            decl.append(f"  {ct} " + ", ".join(f"{p}{d} = {z}" for d in sorted(ds)) + ";")
    for n, t in enumerate(tr.locals):
        c = code_of(t)
        ct = ctype_field(t) if t[0] in ("prim", "vt") else None
        if ct is None:
            ct = CTYPE[PREFIX[c]] if c in PREFIX else "int"
        z = ZERO.get(PREFIX.get(c, "x"), "0") if not (t[0] == "prim") else "0"
        if ct == "const char *":
            z = '""'
        decl.append(f"  {ct} l{n} = {z};")
    funcs.append(proto + " {")
    funcs += decl
    funcs += code
    if rcode != "void":
        funcs.append(f"  return {ZERO[PREFIX[rcode]] if rcode in PREFIX else 0};")
    funcs.append("}")
    funcs.append("")
    for w in tr.warn[:10]:
        warns.append(f"{c_names[rid]}: {w}")

# NPC struct from the class's own fields (instance only)
def struct_fields(tname, only=None):
    lines = []
    for frid in type_fields[tname]:
        row = md.Field[frid - 1]
        if row.Flags.fdStatic:          # static
            continue
        name = str(row.Name)
        if only is not None and name not in only:
            continue
        t = field_type(row.Signature.value)
        ct = ctype_field(t)
        if t[0] == "sz":
            if ct is None:
                continue
            size = ARRAY_SIZES.get((tname, name), 32)
            lines.append(f"\t{ct} {name}[{size}];")
        elif ct is None:
            c = code_of(t)
            if c in ("n", "p"):
                lines.append(f"\tint {name}_ref;")
            continue
        else:
            lines.append(f"\t{ct} {name};")
    return lines


ARRAY_SIZES = {("NPC", "ai"): 4, ("NPC", "buffImmune"): 27, ("NPC", "buffType"): 5, ("NPC", "buffTime"): 5,
               ("NPC", "oldPos"): 10, ("Player", "buffType"): 10, ("Player", "buffTime"): 10,
               ("Player", "npcTypeNoAggro"): 1, ("Player", "grappling"): 20, ("Player", "adjTile"): 128}

# array sizes from the constructors (ldc N; newarr T; stfld field)
for tname in ("NPC", "Player", "Projectile"):
    for rid in find_rids(tname, ".ctor"):
        ins = list(body_of(rid).instructions)
        for k, i in enumerate(ins):
            if i.opcode.name != "newarr" or k + 1 >= len(ins) or ins[k + 1].opcode.name != "stfld":
                continue
            p = ins[k - 1]
            n = p.opcode.name
            if n in ("ldc.i4", "ldc.i4.s"):
                size = int(p.operand)
            elif n.startswith("ldc.i4."):
                size = int(n.split(".")[2])
            elif n == "ldsfld" and tok_info(p.operand)[2] == "maxAI":
                size = 4
            else:
                continue
            ARRAY_SIZES[(tname, tok_info(ins[k + 1].operand)[2])] = size


# static globals: find their starting values in the owner's static constructor / Main.Initialize
def static_inits():
    vals = {}
    srcs = find_rids("NPC", ".cctor") + find_rids("Main", ".cctor") + find_rids("Main", "Initialize") + \
        find_rids("Collision", ".cctor") + find_rids("Player", ".cctor") + find_rids("WorldGen", ".cctor") + \
        find_rids("Projectile", ".cctor") + find_rids("Dust", ".cctor") + find_rids("Gore", ".cctor") + find_rids("Liquid", ".cctor") + find_rids("LiquidBuffer", ".cctor")
    for rid in srcs:
        body = body_of(rid)
        if body is None:
            continue
        ins = list(body.instructions)
        for k, i in enumerate(ins):
            if i.opcode.name != "stsfld":
                continue
            info = tok_info(i.operand)
            g = gname(info[1], info[2])
            if g in vals:
                continue
            p = ins[k - 1]
            n = p.opcode.name
            if n.startswith("ldc.i4"):
                v = -1 if n == "ldc.i4.m1" else int(p.operand) if n in ("ldc.i4", "ldc.i4.s") else int(n.split(".")[2])
                vals[g] = str(v)
            elif n in ("ldc.r4", "ldc.r8"):
                vals[g] = repr(float(p.operand))
            elif n == "call" and k >= 4 and ins[k - 2].opcode.name == "ldtoken":
                ftok = ins[k - 2].operand
                size_ins = ins[k - 5]
                cnt = int(size_ins.operand) if size_ins.opcode.name in ("ldc.i4", "ldc.i4.s") else int(size_ins.opcode.name.split(".")[2])
                frow = None
                for r in md.FieldRva.rows:
                    if r.Field.row_index == ftok.rid:
                        frow = r
                ft = field_type(md.Field[info[5] - 1].Signature.value) if info[5] else None
                el = ft[1][1] if ft and ft[0] == "sz" else "i4"
                width = {"i4": 4, "u4": 4, "r4": 4, "bool": 1, "u1": 1, "i2": 2, "u2": 2}.get(el, 4)
                data = pe.get_data(frow.Rva, cnt * width)
                fmt = {"i4": "i", "u4": "I", "r4": "f", "bool": "B", "u1": "B", "i2": "h", "u2": "H"}.get(el, "i")
                arr = struct.unpack("<" + fmt * cnt, data)
                vals[g] = "{" + ", ".join(repr(x) for x in arr) + "}"
                vals[g + "#len"] = cnt
            elif n == "newarr" and k >= 2:
                size_ins = ins[k - 2]
                try:
                    cnt = int(size_ins.operand) if size_ins.opcode.name in ("ldc.i4", "ldc.i4.s") else int(size_ins.opcode.name.split(".")[2])
                    vals[g + "#len"] = cnt
                except Exception:
                    pass
        # element stores: ldsfld arr; ldc idx; ldc val; stelem
        for k, i in enumerate(ins):
            if not i.opcode.name.startswith("stelem") or k < 3 or ins[k - 3].opcode.name != "ldsfld":
                continue
            info = tok_info(ins[k - 3].operand)
            g = gname(info[1], info[2])
            def cval(p):
                n = p.opcode.name
                if n.startswith("ldc.i4"):
                    return -1 if n == "ldc.i4.m1" else int(p.operand) if n in ("ldc.i4", "ldc.i4.s") else int(n.split(".")[2])
                if n in ("ldc.r4", "ldc.r8"):
                    return float(p.operand)
                return None
            idx, val = cval(ins[k - 2]), cval(ins[k - 1])
            if idx is None or val is None:
                continue
            vals.setdefault(g + "#elems", {}).setdefault(idx, val)
    for g in list(vals):
        if g.endswith("#elems") and g[:-6] not in vals:
            el = vals[g]
            n = vals.get(g[:-6] + "#len", max(el) + 1)
            vals[g[:-6]] = "{" + ", ".join(repr(el.get(i, 0)) for i in range(n)) + "}"
    return vals


inits = static_inits()
# globals the block-shaping runtime (frame_rt.c) already defines
SHARED = {"g_Main_maxTilesX", "g_Main_maxTilesY", "g_Main_myPlayer", "g_Main_netMode"}
gdecl, gdef = [], []
for g, (owner, name, t, frid) in sorted(used_statics.items()):
    ct = ctype_field(t)
    if ct is None:
        continue
    if t[0] == "sz":
        n = inits.get(g + "#len", 256)
        gdecl.append(f"extern {ct} {g}[{n}];")
        init = inits.get(g)
        gdef.append(f"{ct} {g}[{n}]" + (f" = {init};" if init else ";"))
    else:
        gdecl.append(f"extern {ct} {g};")
        if g in SHARED:
            continue
        init = inits.get(g)
        if init and ct in ("int", "unsigned int") and "." in init:
            init = None
        gdef.append(f"{ct} {g}" + (f" = {init};" if init else ";"))

npc_struct = ["typedef struct NPC {"] + struct_fields("NPC") + ["} NPC;"]
proj_struct = ["typedef struct Projectile {"] + struct_fields("Projectile") + ["} Projectile;"]
proj_struct += ["", "typedef struct Liquid {"] + struct_fields("Liquid") + ["} Liquid;", "",
                "typedef struct LiquidBuffer {"] + struct_fields("LiquidBuffer") + ["} LiquidBuffer;", "",
                "typedef struct Dust {"] + struct_fields("Dust") + ["} Dust;", "",
                "typedef struct Gore {"] + struct_fields("Gore") + ["} Gore;"]
pl_fields = set(used_player_fields) | {"position", "velocity", "width", "height", "active", "dead",
                                       "direction", "statLife", "statLifeMax", "immune", "immuneTime",
                                       "zoneEvil", "zoneMeteor", "zoneDungeon", "zoneJungle", "townNPCs",
                                       "activeNPCs", "talkNPC", "wet", "whoAmi", "statDefense", "male"}
pl_struct = ["typedef struct GPlayer {"] + struct_fields("Player", pl_fields) + ["} GPlayer;"]

hdr = ["// Generated by il2c_npc.py from Terraria 1.0.6.1 (NPC, Collision). Do not edit by hand.",
       "#ifndef TERRAVIEW_NPC_GEN_H", "#define TERRAVIEW_NPC_GEN_H", '#include "npc_rt.h"', ""]
hdr += npc_struct + [""] + proj_struct + [""] + pl_struct + [""]
hdr += ["#define MAX_NPCS 1001", "#define MAX_PLAYERS 256", "#define MAX_PROJ 1001",
        "extern Projectile g_proj[MAX_PROJ];", "#define MAX_LIQUID 5000", "#define MAX_LIQBUF 10000",
        "extern Liquid g_liquid[MAX_LIQUID], g_liq_tmp;", "#define MAX_DUST 1001", "extern Dust g_dust[MAX_DUST], g_dust_tmp;",
        "#define MAX_GORE 201", "extern Gore g_gore[MAX_GORE], g_gore_tmp;", "extern LiquidBuffer g_liqbuf[MAX_LIQBUF], g_liqbuf_tmp;", "extern Projectile g_proj_dummy;", "Projectile *proj_new_object(void);",
        "extern NPC g_npc[MAX_NPCS];", "extern GPlayer g_player[MAX_PLAYERS];",
        "extern NPC g_npc_dummy;", "extern GPlayer g_player_dummy;", ""]
hdr += gdecl + [""] + protos + ["", "#endif", ""]
src = ["// Generated by il2c_npc.py from Terraria 1.0.6.1 (NPC, Collision). Do not edit by hand.",
       '#include <math.h>', '#include <string.h>', '#include "npc_gen.h"', "",
       "NPC g_npc[MAX_NPCS];", "Projectile g_proj[MAX_PROJ];", "Liquid g_liquid[MAX_LIQUID], g_liq_tmp;", "Dust g_dust[MAX_DUST], g_dust_tmp;", "Gore g_gore[MAX_GORE], g_gore_tmp;",
       "LiquidBuffer g_liqbuf[MAX_LIQBUF], g_liqbuf_tmp;", "Projectile g_proj_dummy;", "GPlayer g_player[MAX_PLAYERS];", "NPC g_npc_dummy;", "GPlayer g_player_dummy;", ""]
src += gdef + [""] + funcs
open(sys.argv[2], "w").write("\n".join(src) + "\n")
open(sys.argv[3], "w").write("\n".join(hdr) + "\n")
print("functions:", len(protos))
print("stubs:", ", ".join(f"{k}({v})" for k, v in sorted(stubs.items(), key=lambda x: -x[1])))
print("player fields:", sorted(used_player_fields))
for w in warns[:40]:
    print("WARN", w)
