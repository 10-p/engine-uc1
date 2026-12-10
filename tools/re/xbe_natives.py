#!/usr/bin/env python3
"""Lists the static-link native tables of an Xbox executable: every UTF-16 "int<Class>exec<Function>" name and
the function address stored after its pointer ({name, function} pairs, ended by a zero pair).

  xbe_natives.py <file.xbe>   ->  <function address hex>\t<Class>::exec<Function>   (one per line, sorted by name)
"""
import re, struct, sys


def sections(d):
    base, = struct.unpack_from('<I', d, 0x104)
    count, table = struct.unpack_from('<II', d, 0x11c)
    out = []
    for i in range(count):
        flags, va, vsize, raw, rsize, name = struct.unpack_from('<IIIIII', d, table - base + i * 0x38)
        out.append((va, vsize, raw, rsize, flags))
    return out


def main():
    d = open(sys.argv[1], 'rb').read()
    if d[:4] != b'XBEH':
        sys.exit('not an XBE')
    secs = sections(d)
    text = secs[0]

    def to_va(off):
        for va, vs, raw, rs, fl in secs:
            if raw <= off < raw + rs:
                return va + off - raw
    pat = re.compile(rb'i\0n\0t\0((?:[A-Za-z0-9_]\0){2,120}?)e\0x\0e\0c\0((?:[A-Za-z0-9_]\0)+)\0\0')
    rows = {}
    for m in pat.finditer(d):
        if m.start() & 1:
            continue
        cls = m.group(1).decode('utf-16le')
        fn = m.group(2).decode('utf-16le')
        va = to_va(m.start())
        p = d.find(struct.pack('<I', va))
        while p != -1 and p & 3:
            p = d.find(struct.pack('<I', va), p + 1)
        if p == -1:
            continue
        f, = struct.unpack_from('<I', d, p + 4)
        if text[0] <= f < text[0] + text[1]:
            rows['%s::exec%s' % (cls, fn)] = f
    for name, f in sorted(rows.items()):
        print('%08x\t%s' % (f, name))


if __name__ == '__main__':
    main()
