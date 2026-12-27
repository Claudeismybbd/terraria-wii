"""Shared .NET metadata helpers for the IL tools (Reader, tok_info)."""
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


