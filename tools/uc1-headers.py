#!/usr/bin/env python3
"""Generate the native class headers (<Pkg>Classes.h) from UC1's compiled script packages.

The packages' stored field order is the layout (UC1's compiler sorted each class's members by type before storing
them); the output follows the format of the engine's own header exporter (Editor/Src/UnEdExp.cpp), with this port's
conventions: GCC_PACK(4) on a class's first member, PTRINT for the script ints that stand in for pointers.
cpptext is not stored in the packages: a class's C++ declarations come from Source/<Pkg>/Inc/<ClassCPP>.h when that
file exists (included inside the class), else the class gets NO_DEFAULT_CONSTRUCTOR.

  uc1-headers.py --sys <dir with the .u files> [--src Source] [--pkg Engine ...] [--check]
  uc1-headers.py --sys <dir> --layout [--bits 64]  class sizes as UStruct::Link computes them (default 32-bit)
  uc1-headers.py --sys <dir> --mirror <Class>  the members of a class as C++ (noexport mirrors)
  uc1-headers.py --sys <dir> --checks <file>    static_asserts of the C++ size and member offsets of every native class
                                                and of the script structs C++ declares, at 32 and 64 bits
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import uc1pkg as U  # noqa: E402

# Packages with native classes, in load order.
PACKAGES = ['Core', 'Engine', 'Fire', 'Editor', 'IpDrv', 'UnrealEd', 'XGame', 'XInterface']
# Every package a native class's members can reference (resolves class names and Actor ancestry).
ALL_PACKAGES = PACKAGES + ['GamePlay', 'UnrealGame', 'XEffects', 'XWeapons', 'XPickups', 'XInterfaceCommon',
                           'XInterfaceHuds', 'XInterfaceLive', 'XInterfaceMP', 'XInterfaceSP', 'XInterfaceSettings']

# Script ints that hold C++ pointers: the headers declare them PTRINT (the 64-bit build widens them).
PTRINT_MEMBERS = {
    ('FileLog', 'LogAr'), ('KConstraint', 'KConstraintData'), ('xProcMesh', 'pProcData'),
    ('xEmitter', 'mpParticles'), ('xEmitter', 'mpIterator'), ('xEmitter', 'mpSprings'),
    ('ShadowBitmapMaterial', 'TextureInterfaces'), ('ScriptedTexture', 'RenderTarget'),
    ('KarmaParamsCollision', 'KarmaData'), ('KarmaParams', 'KAng3'), ('KarmaParams', 'KTriList'),
    ('InternetLink', 'Socket'), ('InternetLink', 'RemoteSocket'), ('InternetLink', 'PrivateResolveInfo'),
    ('MasterServerLink', 'LinkPtr'), ('MasterServerClient', 'MSLinkPtr'), ('MenuVirtualKeyboard', 'pEditBox'),
    # AMenuBase's focus/click pointers (FMenuActiveWidget*, UStructProperty*) and a scroll bar's page areas.
    ('MenuBase', 'WidgetInFocus'), ('MenuBase', 'StructInFocus'), ('MenuBase', 'WidgetInAutoFocus'),
    ('MenuBase', 'StructInAutoFocus'), ('MenuBase', 'DefaultFocusWidget'), ('MenuBase', 'DefaultFocusStruct'),
    ('MenuBase', 'ClickWidget'), ('MenuScrollBar', 'PageUpArea'), ('MenuScrollBar', 'PageDownArea'),
}
PTRINT_ARRAYS = {('Actor', 'OctreeNodes')}

# Script structs a native member uses that the package does not mark native: exported like native ones.
EXTRA_STRUCTS = {('GameInfo', 'VoiceChannel')}

# C++ names of the noexport mirrors' and hand-written structs' members where they differ from the script's (None: no
# C++ member).
MIRROR_NAMES = {
    ('FMatrix', 'XPlane'): 'M[0]', ('FMatrix', 'YPlane'): 'M[1]', ('FMatrix', 'ZPlane'): 'M[2]',
    ('FMatrix', 'WPlane'): 'M[3]', ('FTerrainLayer', 'TerrainMatrix'): 'TextureMatrix',
    ('FParticleBeamEndPoint', 'offset'): 'Offset', ('FOrientation', 'EaseIntime'): 'EaseInTime',
    ('FActorRenderDataPtr', 'Ptr'): None, ('FLightRenderDataPtr', 'Ptr'): None, ('FProjectorRenderInfoPtr', 'Ptr'): None,
    ('FStaticMeshProjectorRenderInfoPtr', 'Ptr'): None,
    ('UCanvas', 'DrawColor'): 'Color', ('UEngine', 'AudioDevice'): 'AudioDeviceClass',
    ('UEngine', 'Console'): 'ConsoleClass', ('UEngine', 'C_VolumeBrush'): 'C_Volume',
    ('UEngine', 'DefaultMenu'): 'DefaultMenuClass', ('UEngine', 'DefaultPlayerMenu'): 'DefaultPlayerMenuClass',
    ('UEngine', 'Language'): 'LanguageClass', ('UEngine', 'NetworkDevice'): 'NetworkDriverClass',
    ('UFireTexture', 'NumSparks'): None, ('UGameEngine', 'DummyArray'): 'PackageValidation',
    ('UIceTexture', 'LocalSource'): 'LocalSourceBitmap', ('UIceTexture', 'OldUDisplace'): None,
    ('UIceTexture', 'OldVDisplace'): None, ('UObject', 'ObjectInternal'): None, ('UPlayer', 'vfExec'): None,
    ('UPlayer', 'vfOut'): None, ('USubsystem', 'ExecVtbl'): None, ('UTexture', 'AnimCurrent'): 'AnimCur',
    ('UTexture', 'CompFormat'): 'OLDCompFormat', ('UTexture', 'DetailTexture'): 'OLDDetailTexture',
    ('UTexture', 'EnvironmentMap'): 'OLDEnvironmentMap', ('UTexture', 'EnvMapTransformType'): 'OLDEnvMapTransformType',
    ('UTexture', 'InternalTime'): 'LastUpdateTime', ('UTexture', 'Specular'): 'OLDSpecular',
    ('UWaterTexture', 'WaterParity'): 'WaveParity', ('UWaterTexture', 'WaterTable'): 'WaveTable',
}

# Engine hardcoded names 300..363 (Core/Inc/UnNames.h): events with a probe bit.
PROBE_NAMES = None

# Order of native classes from a previous header (the object order the engine's exporter walked), and the C++
# intrinsic classes it registers.
OBJECT_ORDER = {}
INTRINSIC = {}

NL = '\r\n'


def load_probe_names(src):
    global PROBE_NAMES
    PROBE_NAMES = set()
    path = os.path.join(src, 'Core', 'Inc', 'UnNames.h')
    for m in re.finditer(r'REGISTER_NAME\(\s*(\d+)\s*,\s*(\w+)\s*\)', open(path, errors='replace').read()):
        if 300 <= int(m.group(1)) < 364:
            PROBE_NAMES.add(m.group(2))


class World:
    """Every loaded package; resolves object references across packages by path."""

    def __init__(self, sysdir, names):
        self.pkgs = {}
        for n in names:
            path = os.path.join(sysdir, n + '.u')
            if os.path.exists(path):
                self.pkgs[n] = U.Package(path)
        self.pkgnames = {n.lower(): n for n in self.pkgs}
        self.paths = {}
        self.classes = {}
        for n, p in self.pkgs.items():
            for ref in p.class_exports():
                self.classes[(n, p.exports[ref - 1]['name'].lower())] = (p, ref)

    def resolve(self, p, ref):
        """(package, export ref) of an object reference, following imports."""
        if ref > 0:
            return p, ref
        if ref == 0:
            return None
        path = p.ref_path(ref).lower()
        top, _, rest = path.partition('.')
        q = self.pkgs.get(self.pkgnames.get(top))
        if q is None:
            raise KeyError('package %s not loaded (for %s)' % (top, path))
        idx = self.paths.get(q.name)
        if idx is None:
            idx = self.paths[q.name] = {q.ref_path(i + 1).lower(): i + 1 for i in range(len(q.exports))}
        if rest not in idx:
            raise KeyError('%s not found' % path)
        return q, idx[rest]

    def cls(self, p, ref):
        try:
            q, r = self.resolve(p, ref)
        except KeyError:
            # C++ intrinsic classes (Core.Class, Engine.Viewport, ...) have no export.
            path = p.ref_path(ref)
            o = U.Obj(None, 0, 'Class', path.split('.')[-1])
            o.super = 0
            o.intrinsic = path
            return o
        return q.obj(r)

    def super_of(self, o):
        if not o.super or o.pkg is None:
            return None
        return self.cls(o.pkg, o.super)

    def is_actor(self, o):
        while o is not None:
            if o.name == 'Actor' and o.pkg.name == 'Engine':
                return True
            o = self.super_of(o)
        return False

    def name_cpp(self, o):
        if o.kind == 'Class':
            return ('A' if self.is_actor(o) else 'U') + o.name
        return 'F' + o.name


def is_bool(f):
    return f.kind == 'BoolProperty'


def props(p, o):
    return [f for f in p.fields(o) if f.kind.endswith('Property')]


class Gen:
    def __init__(self, world, pkgname, src):
        self.w = world
        self.p = world.pkgs[pkgname]
        self.pkg = pkgname
        self.api = pkgname.upper()
        self.src = src
        self.out = []

    def item(self, f, is_param=False, owner=None):
        """ExportCppItem."""
        k = f.kind
        w = self.w
        if k == 'ByteProperty':
            return 'BYTE'
        if k == 'IntProperty':
            if owner is not None and (owner.name, f.name) in PTRINT_MEMBERS:
                return 'PTRINT'
            return 'INT'
        if k == 'BoolProperty':
            return 'BITFIELD'
        if k == 'FloatProperty':
            return 'FLOAT'
        if k == 'NameProperty':
            return 'FName'
        if k in ('StrProperty', 'StringProperty'):
            return 'FString'
        if k in ('ObjectProperty', 'ClassProperty'):
            return 'class %s*' % w.name_cpp(w.cls(f.pkg, f.propclass))
        if k == 'StructProperty':
            return w.name_cpp(w.cls(f.pkg, f.struct))
        if k == 'DelegateProperty':
            return 'FScriptDelegate'
        if k == 'ArrayProperty':
            inner = f.pkg.obj(f.inner)
            if owner is not None and (owner.name, f.name) in PTRINT_ARRAYS:
                it = 'PTRINT'
            else:
                it = self.item(inner)
            return ('TArray<%s>' if is_param else 'TArrayNoInit<%s>') % it
        if k == 'FixedArrayProperty':
            return '%s[%d]' % (self.item(f.pkg.obj(f.inner)), f.count)
        if k == 'MapProperty':
            return 'TMap<%s,%s>' % (self.item(f.pkg.obj(f.key)), self.item(f.pkg.obj(f.value)))
        raise ValueError('no C++ type for %s %s' % (k, f.name))

    def cpp(self, f, is_local, is_parm, is_event, is_struct, owner=None):
        """ExportCpp."""
        s = ''
        if is_parm and f.kind == 'StrProperty' and not (f.flags & U.CPF_OutParm):
            s += 'const '
        s += self.item(f, is_event or is_struct, owner)
        arr = '[%d]' % f.arraydim if f.arraydim != 1 else ''
        n = f.name
        if f.kind == 'BoolProperty':
            if f.arraydim == 1 and not is_local and not is_parm:
                s += ' %s%s:1' % (n, arr)
            elif is_parm and (f.flags & U.CPF_OutParm):
                s += '& %s%s' % (n, arr)
            else:
                s += ' %s%s' % (n, arr)
        elif f.kind == 'StrProperty':
            if is_parm and f.arraydim > 1:
                s += '* %s' % n
            elif is_parm:
                s += '& %s' % n
            elif is_local:
                s += ' %s' % n
            elif is_struct:
                s += ' %s%s' % (n, arr)
            else:
                s += 'NoInit %s%s' % (n, arr)
        else:
            if is_parm and f.arraydim > 1:
                s += '* %s' % n
            elif is_parm and (f.flags & U.CPF_OutParm):
                s += '& %s%s' % (n, arr)
            else:
                s += ' %s%s' % (n, arr)
        return s

    def w_(self, s):
        self.out.append(s)

    def native_classes(self):
        """Native classes of this package in object order."""
        refs = [r for r in self.p.class_exports() if self.p.exports[r - 1]['flags'] & U.RF_Native]
        order = OBJECT_ORDER.get(self.pkg, [])

        def key(r):
            n = self.p.exports[r - 1]['name']
            return (order.index(n), 0) if n in order else (len(order), r)
        return [self.p.obj(r) for r in sorted(refs, key=key)]

    def tagged(self, o):
        return (o.pkg is self.p and (o.objflags & U.RF_Native) and o.scripttext
                and not (o.classflags & U.CLASS_NoExport))

    def events(self, o):
        out = []
        for f in self.p.fields(o):
            if f.kind == 'Function' and (f.funcflags & (U.FUNC_Event | U.FUNC_Delegate)) and not f.super:
                out.append(f)
        return out

    def should_export_natives(self, o):
        if self.tagged(o):
            return True
        if (o.objflags & U.RF_Native) and o.scripttext and o.pkg is self.p:
            return any(f.kind == 'Function' and f.funcflags & U.FUNC_Native for f in self.p.fields(o))
        return False

    def gen(self):
        api = self.api
        classes = self.native_classes()
        tagged = [c for c in classes if self.tagged(c)]
        if not tagged:
            return None
        W = self.w_
        W('/*===========================================================================' + NL)
        W('    C++ class definitions exported from UnrealScript.' + NL)
        W('    This is automatically generated by the tools.' + NL)
        W('    DO NOT modify this manually! Edit the corresponding .uc files instead!' + NL)
        W('===========================================================================*/' + NL)
        W('#if SUPPORTS_PRAGMA_PACK' + NL + '#pragma pack (push,4)' + NL + '#endif' + NL + NL)
        W('#ifndef %s_API' % api + NL + '#define %s_API DLL_IMPORT' % api + NL + '#endif' + NL + NL)
        W('#ifndef NAMES_ONLY' + NL)
        W('#define AUTOGENERATE_NAME(name) extern %s_API FName %s_##name;' % (api, api) + NL)
        W('#define AUTOGENERATE_FUNCTION(cls,idx,name)' + NL + '#endif' + NL + NL)
        names = set()
        for c in tagged:
            for f in self.events(c):
                names.add(f.name)
        for n in sorted(names, key=lambda s: s.upper()):
            W('AUTOGENERATE_NAME(%s)' % n + NL)
        W(NL + '#ifndef NAMES_ONLY' + NL + NL)

        # Class tree walk from Object in object order.
        tagged_set = {id(c) for c in tagged}
        children = {}
        allclasses = self.world_classes_in_order()
        for c in allclasses:
            s = self.w.super_of(c)
            children.setdefault(id(s) if s else None, []).append(c)
        root = self.w.cls(self.w.pkgs['Core'], [r for r in self.w.pkgs['Core'].class_exports()
                                                 if self.w.pkgs['Core'].exports[r - 1]['name'] == 'Object'][0])

        def walk(c):
            if id(c) in tagged_set:
                self.export_class(c)
            for ch in children.get(id(c), []):
                walk(ch)
        walk(root)

        W('#endif' + NL + NL)
        for c in classes:
            if not self.tagged(c):
                continue
            for f in self.p.fields(c):
                if f.kind == 'Function' and f.funcflags & U.FUNC_Native:
                    W('AUTOGENERATE_FUNCTION(%s,%d,exec%s);' % (self.w.name_cpp(c), f.inative or -1, f.name) + NL)
        W(NL + '#ifndef NAMES_ONLY' + NL + '#undef AUTOGENERATE_NAME' + NL + '#undef AUTOGENERATE_FUNCTION' + NL)
        W('#endif' + NL + NL + '#if SUPPORTS_PRAGMA_PACK' + NL + '#pragma pack (pop)' + NL + '#endif' + NL)
        P = self.pkg
        W(NL + '#if __STATIC_LINK' + NL + '#ifndef %s_NATIVE_DEFS' % api + NL + '#define %s_NATIVE_DEFS' % api + NL + NL)
        for c in classes:
            if self.should_export_natives(c):
                W('DECLARE_NATIVE_TYPE(%s,%s);' % (P, self.w.name_cpp(c)) + NL)
        W(NL + '#define AUTO_INITIALIZE_REGISTRANTS_%s \\' % api + NL)
        bycpp = {c.name: c for c in classes}
        regs = []
        for n in OBJECT_ORDER.get(self.pkg, []):
            if n in bycpp:
                regs.append(bycpp.pop(n))
            elif n in INTRINSIC.get(self.pkg, {}):
                regs.append(INTRINSIC[self.pkg][n])
        regs += [c for c in classes if c.name in bycpp]
        for c in regs:
            if isinstance(c, str):
                W(c + NL)
                continue
            W('\t%s::StaticClass(); \\' % self.w.name_cpp(c) + NL)
            if self.should_export_natives(c) and any(
                    f.kind == 'Function' and f.funcflags & U.FUNC_Native for f in self.p.fields(c)):
                W('\tGNativeLookupFuncs[Lookup++] = &Find%s%sNative; \\' % (P, self.w.name_cpp(c)) + NL)
        W(NL + '#endif // %s_NATIVE_DEFS' % P + NL + NL)
        W('#ifdef NATIVES_ONLY' + NL)
        for c in classes:
            if not self.should_export_natives(c):
                continue
            nat = [f for f in self.p.fields(c) if f.kind == 'Function' and f.funcflags & U.FUNC_Native]
            if not nat:
                continue
            cn = self.w.name_cpp(c)
            W('NATIVE_INFO(%s) G%s%sNatives[] = ' % (cn, P, cn) + NL + '{ ' + NL)
            for f in nat:
                W('\tMAP_NATIVE(%s,exec%s)' % (cn, f.name) + NL)
            W('\t{NULL,NULL}' + NL + '};' + NL + 'IMPLEMENT_NATIVE_HANDLER(%s,%s);' % (P, cn) + NL + NL)
        W('#endif // NATIVES_ONLY' + NL + '#endif // __STATIC_LINK' + NL)
        return ''.join(self.out)

    def world_classes_in_order(self):
        """Every class of the loaded packages: package load order, native classes in object order first."""
        out = []
        for pn in ALL_PACKAGES:
            p = self.w.pkgs.get(pn)
            if p is None:
                continue
            refs = p.class_exports()
            order = OBJECT_ORDER.get(pn, [])

            def key(r, p=p, order=order):
                e = p.exports[r - 1]
                nat = 0 if e['flags'] & U.RF_Native else 1
                n = e['name']
                return (nat, order.index(n) if n in order else len(order), r)
            out += [p.obj(r) for r in sorted(refs, key=key)]
        return out

    def has_const(self, c):
        while c is not None:
            if any(f.kind == 'Const' for f in c.pkg.fields(c)):
                return True
            c = self.w.super_of(c)
        return False

    def export_class(self, c):
        W = self.w_
        api = self.api
        p = c.pkg
        fields = p.fields(c)
        cn = self.w.name_cpp(c)
        for e in fields:
            if e.kind != 'Enum':
                continue
            W('enum %s' % e.name + NL + '{' + NL)
            for i, v in enumerate(e.values):
                W('    %-24s=%i,' % (v, i) + NL)
            if '_' in e.values[0]:
                W('    %-24s=%i,' % (e.values[0][:e.values[0].index('_')] + '_MAX', len(e.values)) + NL)
            W('};' + NL)
        structs = [s for s in fields if s.kind == 'Struct' and (
            (s.objflags & U.RF_Native) or (c.classflags & U.CLASS_ExportStructs) or (s.structflags & U.STRUCT_Native)
            or (c.name, s.name) in EXTRA_STRUCTS)]
        for s in reversed(structs):
            W('struct %s_API %s' % (api, self.w.name_cpp(s)))
            if s.super:
                W(' : public %s' % self.w.name_cpp(self.w.cls(p, s.super)))
            W(NL + '{' + NL)
            last = None
            for f in props(p, s):
                line = '    ' + self.cpp(f, 0, 0, 0, 1 if s.structflags & U.STRUCT_Export else 0, s)
                if is_bool(f):
                    if last is None or not is_bool(last):
                        line += ' GCC_PACK(4)'
                elif last is not None and is_bool(last):
                    line += ' GCC_PACK(4)'
                last = f
                W(line + ';' + NL)
            if s.structflags & U.STRUCT_Export:
                W('    friend %s_API FArchive& operator<<(FArchive& Ar,%s& My%s)' % (api, self.w.name_cpp(s), s.name) + NL)
                W('    {' + NL + '        return Ar')
                for f in props(p, s):
                    if f.arraydim > 1:
                        for i in range(f.arraydim):
                            W(' << My%s.%s[%d]' % (s.name, f.name, i))
                    else:
                        W(' << My%s.%s' % (s.name, f.name))
                W(';' + NL + '    }' + NL)
            W('};' + NL + NL)
        for k in fields:
            if k.kind == 'Const':
                v = k.value.lstrip(' ')
                if len(v) > 1 and v[0] == "'" and v[-1] == "'":
                    v = v[1:-1]
                W('#define UCONST_%s %s' % (k.name, v) + NL)
        if self.has_const(c):
            W(NL)
        events = self.events(c)
        for f in events:
            W('struct %s_event%s_Parms' % (cn, f.name) + NL + '{' + NL)
            for a in props(p, f):
                if not (a.flags & U.CPF_Parm):
                    break
                W('    ' + self.cpp(a, 1, 0, 1, 0) + ';' + NL)
            W('};' + NL)
        sup = self.w.super_of(c)
        W('class %s_API %s' % (api, cn))
        if sup is not None:
            W(' : public %s' % self.w.name_cpp(sup) + NL)
        W('{' + NL + 'public:' + NL)
        last = None
        for f in props(p, c):
            line = '    ' + self.cpp(f, 0, 0, 0, 0, c)
            if last is None:
                line += ' GCC_PACK(4)'
            elif is_bool(f) != is_bool(last):
                line += ' GCC_PACK(4)'
            last = f
            W(line + ';' + NL)
        for f in fields:
            if f.kind == 'Function' and f.funcflags & U.FUNC_Native:
                W('    DECLARE_FUNCTION(exec%s);' % f.name + NL)
        for f in events:
            parms = [a for a in props(p, f) if a.flags & U.CPF_Parm]
            ret = [a for a in parms if a.flags & U.CPF_ReturnParm]
            ret = ret[0] if ret else None
            args = [a for a in parms if not (a.flags & U.CPF_ReturnParm)]
            s = '    ' + (self.item(ret) if ret else 'void')
            deleg = f.funcflags & U.FUNC_Delegate
            s += (' delegate%s(' if deleg else ' event%s(') % f.name
            s += ', '.join(self.cpp(a, 0, 1, 1, 0) for a in args)
            W(s + ')' + NL + '    {' + NL)
            probe = f.name in PROBE_NAMES
            if args or ret:
                W('        %s_event%s_Parms Parms;' % (cn, f.name) + NL)
                if ret and ret.kind != 'StrProperty':
                    W('        Parms.%s=0;' % ret.name + NL)
            if probe:
                W('        if(IsProbing(NAME_%s)) {' % f.name + NL)
            if args or ret:
                for a in args:
                    if a.arraydim > 1:
                        W('        appMemcpy(&Parms.%s,&%s,sizeof(Parms.%s));' % (a.name, a.name, a.name) + NL)
                    else:
                        W('        Parms.%s=%s;' % (a.name, a.name) + NL)
                if deleg:
                    W('        ProcessDelegate(%s_%s,&__%s__Delegate,&Parms);' % (api, f.name, f.name) + NL)
                else:
                    W('        ProcessEvent(FindFunctionChecked(%s_%s),&Parms);' % (api, f.name) + NL)
            else:
                if deleg:
                    W('        ProcessDelegate(%s_%s,&__%s__Delegate,NULL);' % (api, f.name, f.name) + NL)
                else:
                    W('        ProcessEvent(FindFunctionChecked(%s_%s),NULL);' % (api, f.name) + NL)
            if probe:
                W('        }' + NL)
            for a in args:
                if a.flags & U.CPF_OutParm:
                    if a.arraydim > 1:
                        W('        appMemcpy(&%s,&Parms.%s,sizeof(%s));' % (a.name, a.name, a.name) + NL)
                    else:
                        W('        %s=Parms.%s;' % (a.name, a.name) + NL)
            if ret:
                W('        return Parms.%s;' % ret.name + NL)
            W('    }' + NL)
        fl = ''
        if c.classflags & U.CLASS_Transient:
            fl += '|CLASS_Transient'
        if c.classflags & U.CLASS_Config:
            fl += '|CLASS_Config'
        if c.classflags & U.CLASS_NativeReplication:
            fl += '|CLASS_NativeReplication'
        W('    DECLARE_CLASS(%s,%s,0%s,%s)' % (cn, self.w.name_cpp(sup), fl, self.pkg) + NL)
        inc = os.path.join(self.src, self.pkg, 'Inc', cn + '.h')
        if os.path.exists(inc) and os.path.getsize(inc) > 0:
            W('    #include "%s.h"' % cn + NL)
        else:
            W('    NO_DEFAULT_CONSTRUCTOR(%s)' % cn + NL)
        W('};' + NL + NL)


def read_object_order(src):
    """Object order of native classes from the current headers' AUTO_INITIALIZE_REGISTRANTS lists, and the C++
    intrinsic classes registered there (neither defined nor declared native by the header)."""
    for pkg in PACKAGES:
        path = os.path.join(src, pkg, 'Inc', pkg + 'Classes.h')
        if not os.path.exists(path):
            continue
        t = open(path, errors='replace', newline='').read()
        m = re.search(r'#define AUTO_INITIALIZE_REGISTRANTS_\w+ \\\r?\n(.*?)\r?\n\r?\n', t, re.S)
        if not m:
            continue
        defined = set(re.findall(r'^class \w+_API (\w+)', t, re.M))
        defined |= set(re.findall(r'^DECLARE_NATIVE_TYPE\(\w+,(\w+)\);', t, re.M))
        OBJECT_ORDER[pkg] = []
        INTRINSIC[pkg] = {}
        for line in m.group(1).replace('\r', '').split('\n'):
            n = re.match(r'\t(\w+)::StaticClass\(\)', line)
            if not n:
                continue
            OBJECT_ORDER[pkg].append(n.group(1)[1:])
            if n.group(1) not in defined:
                INTRINSIC[pkg][n.group(1)[1:]] = line


class Abi:
    """The C++ sizes UStruct::Link lays script properties out with at one pointer width: a pointer, an FArray/FString,
    a TMap, an FScriptDelegate, and the stand-ins it widens ((package, struct, property) -> bytes, all members)."""

    def __init__(self, bits, ptr, array, tmap, delegate, placeholders):
        self.bits = bits
        self.ptr = ptr
        self.array = array
        self.tmap = tmap
        self.delegate = delegate
        self.placeholders = placeholders


ABI32 = Abi(32, 4, 12, 20, 8, {})

# The 64-bit C++ sizes (LP64 and LLP64) of the types the 64-bit layout and the stand-ins' size expressions in
# Core/Src/UnClass.cpp use; the 64-bit checks assert each of them.
SIZES64 = {
    'void*': 8, 'UObject*': 8, 'UClass*': 8, 'DWORD': 4, 'INT': 4, 'FName': 4, 'FArray': 16, 'FString': 16,
    'TMap<BYTE,BYTE>': 32, 'FScriptDelegate': 16, 'UObject': 72, 'FExec': 8, 'FOutputDevice': 8,
    'TLazyArray<BYTE>': 40, 'TMap<FString,FString>': 32, 'TMultiMap<FString,FString>': 32,
}


def abi64(src):
    """The 64-bit Abi: the stand-ins and their size expressions from GNativePlaceholders (Core/Src/UnClass.cpp),
    evaluated with SIZES64. Returns (Abi, the sizeof() terms used)."""
    text = open(os.path.join(src, 'Core', 'Src', 'UnClass.cpp'), errors='replace').read()
    body = text[text.index('GNativePlaceholders[] ='):]
    body = body[:body.index('};')]
    used = {'void*', 'FName', 'FArray', 'FString', 'TMap<BYTE,BYTE>', 'FScriptDelegate'}
    ph = {}
    for m in re.finditer(r'\{\s*TEXT\("(\w+)"\),\s*TEXT\("(\w+)"\),\s*TEXT\("(\w+)"\),\s*(.+?),\s*(PH_Member|PH_ArrayElement)\s*\}',
                         body):
        pkg, struct, prop, expr, kind = m.groups()

        def size_of(t):
            t = t.group(1).replace(' ', '')
            if t not in SIZES64:
                raise KeyError('no 64-bit size for sizeof(%s) (GNativePlaceholders): add it to SIZES64' % t)
            used.add(t)
            return str(SIZES64[t])
        e = re.sub(r'sizeof\(([^()]+)\)', size_of, expr).replace('(INT)', '')
        if not re.fullmatch(r'[\d\s()+\-*,]*(Align[\d\s()+\-*,]*)*', e):
            raise ValueError('cannot evaluate the stand-in size %s' % expr)
        size = eval(e, {'__builtins__': {}, 'Align': lambda a, b: (a + b - 1) // b * b})
        if kind == 'PH_Member':
            ph[(pkg.lower(), struct.lower(), prop.lower())] = size
    if not ph:
        raise ValueError('GNativePlaceholders not found in Core/Src/UnClass.cpp')
    a = SIZES64
    return Abi(64, a['void*'], a['FArray'], a['TMap<BYTE,BYTE>'], a['FScriptDelegate'], ph), used


def layout(world, o, cache, abi=ABI32):
    """PropertiesSize of a class or struct as UStruct::Link computes it with `abi`; also fills member offsets."""
    key = (abi.bits, o.pkg.name, o.index)
    if key in cache:
        return cache[key]
    sup = world.super_of(o) if o.super else None
    size = (layout(world, sup, cache, abi)[0] + 3) & ~3 if sup is not None else 0
    offs = []
    prevbool = None
    for f in props(o.pkg, o):
        k = f.kind
        if k == 'BoolProperty':
            if prevbool is not None and prevbool[1] < 31:
                offs.append((f.name, prevbool[0], k))
                prevbool = (prevbool[0], prevbool[1] + 1)
                continue
            al, es = 4, 4
        elif k == 'ByteProperty':
            al, es = 1, 1
        elif k in ('StrProperty', 'ArrayProperty'):
            al, es = 4, abi.array
        elif k == 'MapProperty':
            al, es = 4, abi.tmap
        elif k == 'DelegateProperty':
            al, es = 4, abi.delegate
        elif k in ('ObjectProperty', 'ClassProperty'):
            al, es = 4, abi.ptr
        elif k == 'StructProperty':
            es = layout(world, world.cls(f.pkg, f.struct), cache, abi)[0]
            al = 2 if es == 2 else 4 if es >= 4 else 1
        else:
            al, es = 4, 4
        off = (size + al - 1) & ~(al - 1)
        offs.append((f.name, off, k))
        wide = abi.placeholders.get((o.pkg.name.lower(), o.name.lower(), f.name.lower())) \
            if k in ('IntProperty', 'ByteProperty') else None
        size = off + (wide if wide is not None else es * f.arraydim)
        prevbool = (off, 0) if k == 'BoolProperty' else None
    size = (size + 3) & ~3
    cache[key] = (size, offs)
    return cache[key]


# Script structs whose C++ type has another name, and those not checked (None).
STRUCT_NAMES = {('TerrainInfo', 'NormalPair'): 'FTerrainNormalPair'}


def cpp_types(src):
    """Names of the structs, classes and typedefs the checked packages' headers declare."""
    out = set()
    for pn in CHECK_PACKAGES:
        d = os.path.join(src, pn, 'Inc')
        for fn in sorted(os.listdir(d)):
            if fn.endswith('.h'):
                t = open(os.path.join(d, fn), errors='replace').read()
                out |= set(re.findall(r'^\s*(?:struct|class)\s+(?:\w+_API\s+)?(F\w+)\b[^;]*$', t, re.M))
                out |= set(re.findall(r'^\s*typedef\s+[^;]*\b(F\w+)\s*;', t, re.M))
    return out


# Packages whose native classes the checks cover (the ones the checks' includes declare).
CHECK_PACKAGES = ['Core', 'Engine', 'Fire', 'IpDrv', 'XGame', 'XInterface']


def check_lines(w, abi, types, structs):
    """CHECK_SIZE/CHECK_OFFSET lines of every native class (structs=False) or of the script structs of native classes
    that C++ declares (structs=True), at `abi`'s width."""
    cache = {}
    out = []
    for pn in CHECK_PACKAGES:
        p = w.pkgs.get(pn)
        if not p:
            continue
        for r in p.class_exports():
            o = p.obj(r)
            if not (o.objflags & U.RF_Native):
                continue
            if structs:
                items = []
                for s in p.fields(o):
                    if s.kind != 'Struct':
                        continue
                    cn = STRUCT_NAMES.get((o.name, s.name), 'F' + s.name)
                    if cn is not None and cn in types:
                        items.append((s, cn))
            else:
                items = [(o, w.name_cpp(o))]
            for s, cn in items:
                size, offs = layout(w, s, cache, abi)
                out.append('CHECK_SIZE(%s, %d)' % (cn, size))
                for n, off, k in offs:
                    if k == 'BoolProperty':
                        continue
                    n = MIRROR_NAMES.get((cn, n), n)
                    if n is not None:
                        out.append('CHECK_OFFSET(%s, %s, %d)' % (cn, n, off))
    # Script structs of one C++ type (declared by more than one class) are checked once where they agree.
    return list(dict.fromkeys(out))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--sys', required=True)
    ap.add_argument('--src', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'Source'))
    ap.add_argument('--pkg', nargs='*')
    ap.add_argument('--out', help='write headers under this directory instead of Source/<Pkg>/Inc')
    ap.add_argument('--layout', action='store_true')
    ap.add_argument('--bits', type=int, choices=(32, 64), default=32, help='--layout at this pointer width')
    ap.add_argument('--mirror', nargs='*')
    ap.add_argument('--checks')
    a = ap.parse_args()
    load_probe_names(a.src)
    read_object_order(a.src)
    w = World(a.sys, ALL_PACKAGES)
    if a.layout:
        cache = {}
        abi = abi64(a.src)[0] if a.bits == 64 else ABI32
        for pn in PACKAGES:
            p = w.pkgs.get(pn)
            if not p:
                continue
            for r in p.class_exports():
                o = p.obj(r)
                if o.objflags & U.RF_Native:
                    print('%s\t%s\t%d' % (pn, w.name_cpp(o), layout(w, o, cache, abi)[0]))
        return
    if a.checks:
        a64, used = abi64(a.src)
        types = cpp_types(a.src)
        out = ['/*=============================================================================',
               '\tUC1LayoutChecks.cpp: the C++ size and member offsets (bools excepted) of every native class and of the',
               '\tscript structs C++ declares, against UC1\'s script layout as UStruct::Link computes it at the build\'s',
               '\tpointer width. Generated by tools/uc1-headers.py --checks; compiled without access control.',
               '=============================================================================*/', '',
               '#include <cstddef>',
               '#include "XInterface.h"', '#include "EnginePrivate.h"', '#include "UnFractal.h"', '',
               '#define CHECK_SIZE(C,S) static_assert(sizeof(C)==S, #C " size");',
               '#define CHECK_OFFSET(C,M,O) static_assert(offsetof(C,M)==O, #C "." #M);', '',
               '#if !PLATFORM_64BITS', '']
        out += check_lines(w, ABI32, types, False)
        out += ['', '// Script structs.']
        out += check_lines(w, ABI32, types, True)
        out += ['', '#else', '',
                '// The C++ sizes the 64-bit layout and the widened stand-ins of GNativePlaceholders are computed with.']
        for n in sorted(used, key=str.lower):
            out.append('static_assert(sizeof(%s)==%d, "sizeof(%s)");' % (n, SIZES64[n], n))
        out.append('')
        out += check_lines(w, a64, types, False)
        out += ['', '// Script structs.']
        out += check_lines(w, a64, types, True)
        out.append('#endif')
        with open(a.checks, 'w', newline='') as f:
            f.write('\r\n'.join(out) + '\r\n')
        print('wrote', a.checks)
        return
    if a.mirror:
        cache = {}
        for name in a.mirror:
            for pn, p in w.pkgs.items():
                for r in p.class_exports():
                    o = p.obj(r)
                    if o.name.lower() != name.lower():
                        continue
                    g = Gen(w, pn, a.src)
                    size, offs = layout(w, o, cache)
                    print('// %s.%s: size %d' % (pn, w.name_cpp(o), size))
                    om = {n: off for n, off, k in offs}
                    for f in props(p, o):
                        print('    %-50s // 0x%03x' % (g.cpp(f, 0, 0, 0, 0, o) + ';', om[f.name]))
        return
    for pn in a.pkg or PACKAGES:
        if pn not in w.pkgs:
            continue
        g = Gen(w, pn, a.src)
        text = g.gen()
        if text is None:
            continue
        d = a.out or os.path.join(a.src, pn, 'Inc')
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, pn + 'Classes.h'), 'w', newline='') as f:
            f.write(text)
        print('wrote', os.path.join(d, pn + 'Classes.h'))


if __name__ == '__main__':
    main()
