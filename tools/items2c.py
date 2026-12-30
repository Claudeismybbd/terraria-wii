"""Extract every item from Terraria 1.0.6.1's Item.SetDefaults(int) and the named variants
from Item.SetDefaults(string), and write them as a C table (items_gen.c).

Usage: python3 -I items2c.py <Terraria.exe> <out.c> <out.json>
"""
import json
import sys

sys.path.insert(0, __import__("os").path.dirname(__import__("os").path.abspath(__file__)))
from ilmeta import *  # noqa: F401,F403  (pe, md, Reader, tok_info, method_owner)

FIELDS = {  # field -> C type kind
    "name": "s", "toolTip": "s", "toolTip2": "s",
    "maxStack": "i", "createTile": "i", "createWall": "i", "placeStyle": "i",
    "pick": "i", "axe": "i", "hammer": "i", "tileBoost": "i", "useTime": "i", "useAnimation": "i",
    "useStyle": "i", "holdStyle": "i", "width": "i", "height": "i", "damage": "i", "knockBack": "f",
    "value": "i", "rare": "i", "consumable": "i", "autoReuse": "i", "useTurn": "i", "potion": "i",
    "healLife": "i", "healMana": "i", "defense": "i", "headSlot": "i", "bodySlot": "i", "legSlot": "i",
    "accessory": "i", "ammo": "i", "useAmmo": "i", "shoot": "i", "shootSpeed": "f", "material": "i",
    "scale": "f", "alpha": "i", "noMelee": "i", "noUseGraphic": "i", "mana": "i", "buffType": "i",
    "buffTime": "i", "melee": "i", "magic": "i", "ranged": "i", "vanity": "i", "useSound": "i",
    "color": "c", "lifeRegen": "i", "manaIncrease": "i", "channel": "i", "noWet": "i", "social": "i",
}


def methods(owner, name):
    for idx, m in enumerate(md.MethodDef.rows, 1):
        if method_owner.get(idx) == owner and str(m.Name) == name and m.Rva:
            yield m


def ins_list(m):
    out = []
    for i in CilMethodBody(Reader(pe, m.Rva)).instructions:
        op = i.opcode.name
        arg = i.operand
        if isinstance(arg, (Token, StringToken)):
            if isinstance(arg, StringToken):
                arg = ("str", pe.net.user_strings.get(arg.rid).value)
            else:
                arg = ("tok", tok_info(arg))
        out.append((i.offset, op, arg))
    return out


def const(op, arg):
    if op in ("ldc.i4", "ldc.i4.s"):
        return int(arg)
    if op.startswith("ldc.i4."):
        s = op[7:]
        return -1 if s == "m1" else int(s)
    if op in ("ldc.r4", "ldc.r8"):
        return float(arg)
    if op == "ldstr":
        return arg[1]
    return None


def run_blocks(ins, key_of):
    """Walk the method; key_of(i) returns a new block key when instruction i starts one.
    Records `this.field = value` stores (value: constant, string, or new Color(r, g, b, a))."""
    data, cur = {}, None
    stack = []
    for k, (off, op, arg) in enumerate(ins):
        key = key_of(ins, k)
        if key is not None:
            cur = key
            data.setdefault(cur, {"_calls": []})
        v = const(op, arg)
        if v is not None:
            stack.append(v)
            continue
        if op == "newobj" and arg[0] == "tok" and arg[1][1] == "Color":
            n = arg[1][3][1]
            vals = stack[-n:] if len(stack) >= n else []
            del stack[-n:]
            if len(vals) == 4 and all(isinstance(x, (int, float)) for x in vals):
                stack.append(("color",) + tuple(int(x) for x in vals))
            elif len(vals) == 3 and all(isinstance(x, (int, float)) for x in vals):
                stack.append(("color",) + tuple(int(x) for x in vals) + (255,))
            else:
                stack.append(None)
            continue
        if op == "stfld" and arg[0] == "tok" and arg[1][1] == "Item":
            f = arg[1][2]
            val = stack.pop() if stack else None
            if cur is not None and f in FIELDS and val is not None:
                data[cur][f] = val
            stack = []
            continue
        if op in ("call", "callvirt") and arg[0] == "tok" and arg[1][0] == "method":
            info = arg[1]
            if info[1] == "Item" and info[2] == "SetDefaults" and cur is not None:
                n = info[3][1]
                data[cur]["_calls"].append(list(stack[-n:-n + 1] if n > 1 else stack[-1:]))
        if op.startswith(("ldarg", "ldfld", "ldsfld", "conv", "dup")):
            if op.startswith("conv") and stack:
                continue
            if op.startswith("ldarg"):
                continue
            stack.append(None)
            continue
        stack = []
    return data


# ---- SetDefaults(int): blocks start at "this.type == N" checks ----
int_m = [m for m in methods("Item", "SetDefaults") if bytes(m.Signature.value)[3] == 0x08][0]
ins = ins_list(int_m)


def type_key(ins, k):
    off, op, arg = ins[k]
    if op == "ldfld" and arg[0] == "tok" and arg[1][2] == "type" and k + 2 < len(ins):
        v = const(*ins[k + 1][1:])
        if isinstance(v, int) and ins[k + 2][1].startswith("bne"):
            return v
    return None


# defaults: stores before the first type block
defaults = run_blocks(ins[:next(k for k in range(len(ins)) if type_key(ins, k) is not None)],
                      lambda ins, k: "default" if k == 0 else None).get("default", {})
items = run_blocks(ins, type_key)

# ---- SetDefaults(string): named variants ("Gold Pickaxe" = base item + changes) ----
str_m = [m for m in methods("Item", "SetDefaults") if bytes(m.Signature.value)[3] == 0x0E][0]
sins = ins_list(str_m)


def name_key(ins, k):
    off, op, arg = ins[k]
    if op == "ldstr" and k + 1 < len(ins) and ins[k + 1][1] == "call" and ins[k + 1][2][1][2] == "op_Equality":
        return arg[1]
    return None


variants = run_blocks(sins, name_key)
var_out = []
for name, d in variants.items():
    base = d["_calls"][0][0] if d["_calls"] and d["_calls"][0] else None
    if not isinstance(base, int):
        continue
    d = {k: v for k, v in d.items() if not k.startswith("_")}
    d["name"] = name
    var_out.append({"name": name, "base": base, "set": d})

# ---- write C ----
names = {}
rows = []
for t in range(364):
    d = dict(defaults)
    d.update({k: v for k, v in items.get(t, {}).items() if not k.startswith("_")})
    if t == 0:
        d["name"] = ""
    rows.append(d)
    names[d.get("name", "")] = t


def cval(kind, v):
    if kind == "s":
        return json.dumps(v if isinstance(v, str) else "")
    if kind == "f":
        return f"{float(v) if isinstance(v, (int, float)) else 0.0}f"
    if kind == "c":
        if isinstance(v, tuple) and v[0] == "color":
            r, g, b, a = v[1:]
            return f"0x{r & 255:02X}{g & 255:02X}{b & 255:02X}{a & 255:02X}u"
        return "0u"
    if isinstance(v, bool):
        return "1" if v else "0"
    if isinstance(v, (int, float)):
        return str(int(v))
    return "0"


order = list(FIELDS)
lines = ["// Generated by items2c.py from Terraria 1.0.6.1 Item.SetDefaults. Do not edit by hand.",
         '#include "items.h"', "", f"const ItemDef item_defs[ITEM_TYPES] = {{"]
for t, d in enumerate(rows):
    vals = ", ".join(f".{f} = {cval(FIELDS[f], d.get(f, 0 if FIELDS[f] != 's' else ''))}" for f in order
                     if f in d or FIELDS[f] in "if")
    lines.append(f"\t[{t}] = {{ .type = {t}, {vals} }},")
for k, v in enumerate(var_out):
    d = dict(rows[v["base"]])
    d.update(v["set"])
    vals = ", ".join(f".{f} = {cval(FIELDS[f], d.get(f, 0 if FIELDS[f] != 's' else ''))}" for f in order
                     if f in d or FIELDS[f] in "if")
    lines.insert(len(lines), f"\t[{364 + k}] = {{ .type = {v['base']}, {vals} }},")
lines.append("};")
lines.append(f"const int item_def_count = {364 + len(var_out)};")
lines[3] = f"const ItemDef item_defs[ITEM_DEFS] = {{"
open(sys.argv[2], "w").write("\n".join(lines) + "\n")
json.dump({"items": {t: rows[t].get("name", "") for t in range(364)},
           "variants": [v["name"] for v in var_out]}, open(sys.argv[3], "w"), indent=0)
print(f"{len([r for r in rows if r.get('name')])} named item types, {len(var_out)} variants")
print("defaults:", {k: v for k, v in defaults.items() if not k.startswith('_')})
for t in (1, 2, 8, 9, 22, 29, 71, 99, 363):
    print(t, {k: v for k, v in rows[t].items() if k in ('name', 'maxStack', 'createTile', 'pick', 'useTime', 'value', 'damage', 'consumable')})
print("variant sample:", var_out[:2])
