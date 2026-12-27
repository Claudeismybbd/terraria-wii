"""Disassemble selected methods of a .NET assembly to readable IL.
Usage: python3 -I ildis.py <assembly> <Type> <method-substring> [<method-substring>...]
"""
import sys
import dnfile
from dnfile.enums import MetadataTables
from dncil.cil.body import CilMethodBody
from dncil.cil.body.reader import CilMethodBodyReaderBase
from dncil.cil.error import MethodBodyFormatError
from dncil.clr.token import Token, StringToken, InvalidToken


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


def resolve(pe, tok):
    """Turn a metadata token into a readable name."""
    if isinstance(tok, StringToken):
        try:
            return repr(pe.net.user_strings.get(tok.rid).value)
        except Exception:
            return "str?"
    if not isinstance(tok, Token):
        return str(tok)
    tbl = {0x02: "TypeDef", 0x01: "TypeRef", 0x04: "Field", 0x06: "MethodDef",
           0x0A: "MemberRef", 0x1B: "TypeSpec", 0x2B: "MethodSpec"}.get(tok.table)
    try:
        t = getattr(pe.net.mdtables, tbl)
        row = t[tok.rid - 1]
        name = str(getattr(row, "Name", "") or getattr(row, "TypeName", ""))
        if tbl == "MemberRef":
            parent = row.Class.row
            pname = getattr(parent, "TypeName", None) or getattr(parent, "Name", "")
            return f"{pname}::{name}"
        if tbl == "Field":
            return f"fld {field_owner.get(tok.rid, '?')}::{name}"
        if tbl == "MethodDef":
            return f"{method_owner.get(tok.rid, '?')}::{name}"
        return name or f"{tbl}#{tok.rid}"
    except Exception:
        return f"tok{tok.table:02x}:{tok.rid}"


pe = dnfile.dnPE(sys.argv[1])
types = pe.net.mdtables.TypeDef.rows
nmeth = len(pe.net.mdtables.MethodDef.rows)
nfld = len(pe.net.mdtables.Field.rows)
method_owner, field_owner = {}, {}
for i, t in enumerate(types):
    ms = t.MethodList[0].row_index if t.MethodList else None
    fs = t.FieldList[0].row_index if t.FieldList else None
    for lst, owner, start in ((t.MethodList, method_owner, ms), (t.FieldList, field_owner, fs)):
        for r in lst:
            owner[r.row_index] = str(t.TypeName)

want_type = sys.argv[2]
subs = sys.argv[3:]
for idx, m in enumerate(pe.net.mdtables.MethodDef.rows, start=1):
    if method_owner.get(idx) != want_type:
        continue
    if not any(s == str(m.Name) or (s.endswith("*") and str(m.Name).startswith(s[:-1])) for s in subs):
        continue
    if not m.Rva:
        continue
    print(f"\n==== {want_type}::{m.Name} ====")
    try:
        body = CilMethodBody(Reader(pe, m.Rva))
    except MethodBodyFormatError as e:
        print("  <bad body>", e)
        continue
    for ins in body.instructions:
        op = ins.operand
        if isinstance(op, (Token, StringToken)):
            op = resolve(pe, op)
        elif isinstance(op, list):
            op = ",".join(hex(x) if isinstance(x, int) else str(x) for x in op)
        print(f"  {ins.offset:05x}: {ins.opcode.name} {op if op is not None else ''}")
