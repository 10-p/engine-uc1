"""Reader for Unreal Engine 2 script packages: UC1 (version 119, licensee 30; some animation packages 28) and UT2003
(120/28).

Parses the summary, name/import/export tables and the script objects (classes, states, functions, structs, enums,
consts, properties and text buffers) far enough to describe every class's fields in their stored order. The
licensee-30 deltas: name entries are an INT16 length + characters + NUL + flags, UProperty::ArrayDim is 16-bit,
property flag 0x80000000 is masked off.
"""
import struct

RF_HasStack = 0x02000000
RF_Native = 0x04000000

CPF_Net = 0x00000020
CPF_Parm = 0x00000080
CPF_OutParm = 0x00000100
CPF_ReturnParm = 0x00000400
CPF_Native = 0x00001000
CPF_Transient = 0x00002000
CPF_Config = 0x00004000
CPF_NoExport = 0x00800000
CPF_CommentString = 0x02000000
CPF_UC1Unused = 0x80000000

FUNC_Net = 0x00000040
FUNC_Native = 0x00000400
FUNC_Event = 0x00000800
FUNC_Delegate = 0x00100000

CLASS_Abstract = 0x00000001
CLASS_Transient = 0x00000008
CLASS_Config = 0x00000004
CLASS_NoExport = 0x00000100
CLASS_NativeReplication = 0x00000800
CLASS_ExportStructs = 0x00004000

STRUCT_Native = 0x00000001
STRUCT_Export = 0x00000002

LIC_UC1 = 30

EX_FirstNative = 0x70
EX_ExtendedNative = 0x60


class R:
    def __init__(self, data, pos=0):
        self.d = data
        self.p = pos

    def u8(self):
        v = self.d[self.p]
        self.p += 1
        return v

    def u16(self):
        v = struct.unpack_from('<H', self.d, self.p)[0]
        self.p += 2
        return v

    def i16(self):
        v = struct.unpack_from('<h', self.d, self.p)[0]
        self.p += 2
        return v

    def u32(self):
        v = struct.unpack_from('<I', self.d, self.p)[0]
        self.p += 4
        return v

    def i32(self):
        v = struct.unpack_from('<i', self.d, self.p)[0]
        self.p += 4
        return v

    def u64(self):
        v = struct.unpack_from('<Q', self.d, self.p)[0]
        self.p += 8
        return v

    def f32(self):
        v = struct.unpack_from('<f', self.d, self.p)[0]
        self.p += 4
        return v

    def idx(self):
        b = self.u8()
        neg = b & 0x80
        v = b & 0x3f
        if b & 0x40:
            sh = 6
            while True:
                b = self.u8()
                v |= (b & 0x7f) << sh
                sh += 7
                if not (b & 0x80):
                    break
        return -v if neg else v

    def fstring(self):
        n = self.idx()
        if n == 0:
            return ''
        if n > 0:
            s = self.d[self.p:self.p + n]
            self.p += n
            return s[:-1].decode('latin-1')
        n = -n
        s = self.d[self.p:self.p + 2 * n]
        self.p += 2 * n
        return s[:-2].decode('utf-16-le')


class Obj:
    """A parsed script object. kind: Class, State, Function, Struct, Enum, Const, TextBuffer or a property class."""

    def __init__(self, pkg, index, kind, name):
        self.pkg = pkg
        self.index = index
        self.kind = kind
        self.name = name
        self.flags = 0
        self.children = []


class Package:
    def __init__(self, path):
        self.path = path
        self.d = open(path, 'rb').read()
        r = R(self.d)
        tag = r.u32()
        if tag != 0x9E2A83C1:
            raise ValueError('%s: not a package' % path)
        fv = r.u32()
        self.ver = fv & 0xffff
        self.lic = fv >> 16
        self.pkgflags = r.u32()
        ncount, noff, ecount, eoff, icount, ioff = (r.i32() for _ in range(6))
        self.guid = self.d[r.p:r.p + 16]
        r.p += 16
        self.name = path.replace('\\', '/').rsplit('/', 1)[-1].rsplit('.', 1)[0]
        # Names.
        r.p = noff
        self.names = []
        self.nameflags = []
        for _ in range(ncount):
            if self.ver == 119 and self.lic >= 28:
                n = r.i16()
                if n >= 0:
                    s = self.d[r.p:r.p + n].decode('latin-1')
                    if self.d[r.p + n] != 0:
                        raise ValueError('%s: name entry without NUL at %d' % (path, r.p))
                    r.p += n + 1
                else:
                    s = self.d[r.p:r.p - 2 * n].decode('utf-16-le')
                    r.p += -2 * n + 2
            else:
                s = r.fstring()
            self.names.append(s)
            self.nameflags.append(r.u32())
        # Imports.
        r.p = ioff
        self.imports = []
        for _ in range(icount):
            cp = r.idx()
            cn = r.idx()
            pk = r.i32()
            on = r.idx()
            self.imports.append((self.names[cp], self.names[cn], pk, self.names[on]))
        # Exports.
        r.p = eoff
        self.exports = []
        for _ in range(ecount):
            ci = r.idx()
            si = r.idx()
            pk = r.i32()
            on = r.idx()
            fl = r.u32()
            sz = r.idx()
            of = r.idx() if sz else 0
            self.exports.append(dict(cls=ci, sup=si, pkg=pk, name=self.names[on], flags=fl, size=sz, off=of))
        self.objs = {}

    # Object references: >0 export i-1, <0 import -i-1, 0 none.
    def ref_name(self, ref):
        if ref > 0:
            return self.exports[ref - 1]['name']
        if ref < 0:
            return self.imports[-ref - 1][3]
        return None

    def ref_class(self, ref):
        if ref > 0:
            c = self.exports[ref - 1]['cls']
            return self.ref_name(c) if c else 'Class'
        if ref < 0:
            return self.imports[-ref - 1][1]
        return None

    def ref_outer(self, ref):
        if ref > 0:
            return self.exports[ref - 1]['pkg']
        if ref < 0:
            return self.imports[-ref - 1][2]
        return 0

    def ref_path(self, ref):
        parts = []
        while ref:
            parts.append(self.ref_name(ref))
            ref = self.ref_outer(ref)
        return '.'.join(reversed(parts))

    def ref_package(self, ref):
        """Top-level package name of an object reference."""
        last = None
        while ref:
            last = ref
            ref = self.ref_outer(ref)
        return self.ref_name(last) if last else None

    def class_exports(self):
        return [i + 1 for i, e in enumerate(self.exports) if e['cls'] == 0]

    # Script object parsing.
    def obj(self, ref):
        """Parse export `ref` (1-based) into an Obj; cached."""
        if ref in self.objs:
            return self.objs[ref]
        e = self.exports[ref - 1]
        kind = self.ref_class(ref)
        o = Obj(self, ref, kind, e['name'])
        o.objflags = e['flags']
        self.objs[ref] = o
        r = R(self.d, e['off'])
        end = e['off'] + e['size']
        self._parse(o, r, e)
        o.parsed_end = r.p
        o.end = end
        return o

    def _name(self, r):
        return self.names[r.idx()]

    def _head(self, o, r, e):
        if e['flags'] & RF_HasStack:
            node = r.idx()
            r.idx()
            r.u64()
            r.i32()
            if node:
                r.idx()
        if o.kind != 'Class':
            # Tagged properties of the object's class: script classes of fields have none (a single None).
            n = self._name(r)
            if n != 'None':
                raise ValueError('%s: tagged properties on field %s' % (self.path, o.name))

    def _parse(self, o, r, e):
        self._head(o, r, e)
        k = o.kind
        if k == 'TextBuffer':
            r.i32()
            r.i32()
            o.text = r.fstring()
            return
        if k == 'Package':
            return
        # UField
        o.super = r.idx()
        o.next = r.idx()
        if k == 'Const':
            o.value = r.fstring()
            return
        if k == 'Enum':
            n = r.idx()
            o.values = [self._name(r) for _ in range(n)]
            return
        if k.endswith('Property'):
            if self.ver == 119 and self.lic >= 28:
                o.arraydim = r.u16()
            else:
                o.arraydim = r.i32()
            fl = r.u32()
            o.rawflags = fl
            o.flags = fl & ~CPF_UC1Unused
            o.category = self._name(r)
            if fl & CPF_Net:
                o.repoffset = r.u16()
            if fl & CPF_CommentString:
                o.comment = r.fstring()
            if k == 'ByteProperty':
                o.enum = r.idx()
            elif k in ('ObjectProperty', 'ClassProperty'):
                o.propclass = r.idx()
                if k == 'ClassProperty':
                    o.metaclass = r.idx()
            elif k == 'StructProperty':
                o.struct = r.idx()
            elif k == 'ArrayProperty':
                o.inner = r.idx()
            elif k == 'FixedArrayProperty':
                o.inner = r.idx()
                o.count = r.i32()
            elif k == 'MapProperty':
                o.key = r.idx()
                o.value = r.idx()
            elif k == 'DelegateProperty':
                o.function = r.idx()
            elif k in ('IntProperty', 'FloatProperty', 'BoolProperty', 'NameProperty', 'StrProperty',
                       'StringProperty', 'PointerProperty'):
                pass
            else:
                raise ValueError('%s: unknown property class %s' % (self.path, k))
            return
        if k in ('Struct', 'Function', 'State', 'Class'):
            o.scripttext = r.idx()
            o.child = r.idx()
            o.friendly = self._name(r)
            o.structflags = r.u32() if self.lic >= 0x1A else 0
            o.line = r.i32()
            o.textpos = r.i32()
            size = r.i32()
            o.scriptsize = size
            ic = 0
            while ic < size:
                ic = self._expr(r, ic, size)[1]
            if ic != size:
                raise ValueError('%s: script size mismatch in %s: %d/%d' % (self.path, o.name, ic, size))
            if k == 'Function':
                o.inative = r.u16()
                o.operprec = r.u8()
                o.funcflags = r.u32()
                if o.funcflags & FUNC_Net:
                    o.repoffset = r.u16()
                return
            if k == 'Struct':
                return
            o.probemask = r.u64()
            o.ignoremask = r.u64()
            o.labeltable = r.u16()
            o.stateflags = r.u32()
            if k == 'State':
                return
            o.classflags = r.u32()
            r.p += 16
            n = r.idx()
            o.deps = []
            for _ in range(n):
                o.deps.append((r.idx(), r.i32(), r.u32()))
            n = r.idx()
            o.pkgimports = [self._name(r) for _ in range(n)]
            o.within = r.idx()
            o.configname = self._name(r)
            if self.ver >= 99:
                n = r.idx()
                o.hidecats = [self._name(r) for _ in range(n)]
            o.defaults_pos = r.p
            return
        raise ValueError('%s: unknown object kind %s (%s)' % (self.path, k, o.name))

    def _peek_debug(self, r, ic, size):
        """HANDLE_OPTIONAL_DEBUG_INFO: serialize a following EX_DebugInfo of version 100."""
        if ic < size:
            p = r.p
            if self.d[p] == 0x42:
                ver = struct.unpack_from('<i', self.d, p + 1)[0]
                if ver == 100:
                    return self._expr(r, ic, size)[1]
        return ic

    def _expr(self, r, ic, size):
        t = r.u8()
        ic += 1
        X = self._expr
        if t >= EX_FirstNative:
            while True:
                tt, ic = X(r, ic, size)
                if tt == 0x16:
                    break
            ic = self._peek_debug(r, ic, size)
        elif t >= EX_ExtendedNative:
            r.u8()
            ic += 1
            while True:
                tt, ic = X(r, ic, size)
                if tt == 0x16:
                    break
            ic = self._peek_debug(r, ic, size)
        elif t == 0x39:  # PrimitiveCast
            r.u8(); ic += 1
            ic = X(r, ic, size)[1]
        elif t in (0x0F, 0x14, 0x45):  # Let, LetBool, LetDelegate
            ic = X(r, ic, size)[1]
            ic = X(r, ic, size)[1]
        elif t == 0x06:  # Jump
            r.u16(); ic += 2
        elif t in (0x00, 0x01, 0x02):  # Local/Instance/DefaultVariable
            r.idx(); ic += 4
        elif t == 0x42:  # DebugInfo
            r.i32(); r.i32(); r.i32(); ic += 12
            while True:
                b = r.u8(); ic += 1
                if b == 0:
                    break
        elif t in (0x2D, 0x0B, 0x16, 0x25, 0x26, 0x27, 0x28, 0x2A, 0x17, 0x30, 0x08, 0x31):
            pass
        elif t in (0x0E, 0x04):  # EatString, Return
            ic = X(r, ic, size)[1]
        elif t == 0x1C:  # FinalFunction
            r.idx(); ic += 4
            while True:
                tt, ic = X(r, ic, size)
                if tt == 0x16:
                    break
            ic = self._peek_debug(r, ic, size)
        elif t in (0x1B, 0x38):  # VirtualFunction, GlobalFunction
            r.idx(); ic += 4
            while True:
                tt, ic = X(r, ic, size)
                if tt == 0x16:
                    break
            ic = self._peek_debug(r, ic, size)
        elif t == 0x43:  # DelegateFunction
            r.idx(); ic += 4
            r.idx(); ic += 4
        elif t == 0x29:  # NativeParm
            r.idx(); ic += 4
        elif t in (0x12, 0x19):  # ClassContext, Context
            ic = X(r, ic, size)[1]
            r.u16(); r.u8(); ic += 3
            ic = X(r, ic, size)[1]
        elif t in (0x1A, 0x10):  # ArrayElement, DynArrayElement
            ic = X(r, ic, size)[1]
            ic = X(r, ic, size)[1]
        elif t == 0x37:  # DynArrayLength
            ic = X(r, ic, size)[1]
        elif t in (0x40, 0x41):  # DynArrayInsert/Remove
            for _ in range(3):
                ic = X(r, ic, size)[1]
        elif t == 0x11:  # New
            for _ in range(4):
                ic = X(r, ic, size)[1]
        elif t in (0x1D, 0x1E):
            r.u32(); ic += 4
        elif t == 0x1F:  # StringConst
            while True:
                b = r.u8(); ic += 1
                if b == 0:
                    break
        elif t == 0x34:  # UnicodeStringConst
            while True:
                w = r.u16(); ic += 2
                if w == 0:
                    break
        elif t == 0x20:  # ObjectConst
            r.idx(); ic += 4
        elif t == 0x21:  # NameConst
            r.idx(); ic += 4
        elif t == 0x22:  # RotationConst
            r.p += 12; ic += 12
        elif t == 0x23:  # VectorConst
            r.p += 12; ic += 12
        elif t in (0x24, 0x2C):
            r.u8(); ic += 1
        elif t in (0x13, 0x2E):  # MetaCast, DynamicCast
            r.idx(); ic += 4
            ic = X(r, ic, size)[1]
        elif t == 0x07:  # JumpIfNot
            r.u16(); ic += 2
            ic = X(r, ic, size)[1]
        elif t == 0x2F:  # Iterator
            ic = X(r, ic, size)[1]
            r.u16(); ic += 2
        elif t == 0x05:  # Switch
            r.u8(); ic += 1
            ic = X(r, ic, size)[1]
        elif t == 0x09:  # Assert
            r.u16(); ic += 2
            ic = X(r, ic, size)[1]
        elif t == 0x0A:  # Case
            w = r.u16(); ic += 2
            if w != 0xFFFF:
                ic = X(r, ic, size)[1]
        elif t == 0x0C:  # LabelTable
            while True:
                n = r.idx(); r.i32(); ic += 8
                if self.names[n] == 'None':
                    break
        elif t == 0x0D:  # GotoLabel
            ic = X(r, ic, size)[1]
        elif t == 0x18:  # Skip
            r.u16(); ic += 2
            ic = X(r, ic, size)[1]
        elif t in (0x32, 0x33):  # StructCmpEq/Ne
            r.idx(); ic += 4
            ic = X(r, ic, size)[1]
            ic = X(r, ic, size)[1]
        elif t == 0x36:  # StructMember
            r.idx(); ic += 4
            ic = X(r, ic, size)[1]
        elif t == 0x44:  # DelegateProperty
            r.idx(); ic += 4
        else:
            raise ValueError('%s: bad expr token %02x at %d' % (self.path, t, r.p - 1))
        return t, ic

    def fields(self, o):
        """Children of a struct/function/state/class in stored (linked-list) order, as parsed objects."""
        out = []
        ref = o.child
        seen = set()
        while ref:
            if ref < 0:
                raise ValueError('%s: imported child in %s' % (self.path, o.name))
            if ref in seen:
                raise ValueError('%s: child loop in %s' % (self.path, o.name))
            seen.add(ref)
            c = self.obj(ref)
            out.append(c)
            ref = c.next
        return out
