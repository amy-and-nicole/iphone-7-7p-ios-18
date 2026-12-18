#!/usr/bin/env python3
"""dylib_rename.py <macho> <old> <new>: rewrite LC_ID_DYLIB / LC_(LOAD|WEAK|REEXPORT|LAZY)_DYLIB names in place.
install_name_tool refuses binaries extracted from the dyld cache ("chained fixups out of place"); this only works when
<new> fits in the load command's existing string space. Re-sign afterwards."""
import struct, sys
p, old, new = sys.argv[1], sys.argv[2].encode(), sys.argv[3].encode()
b = bytearray(open(p, 'rb').read()); assert b[:4] == b'\xcf\xfa\xed\xfe', 'not a 64-bit Mach-O'
off, n = 32, 0
for _ in range(struct.unpack_from('<I', b, 16)[0]):
    c, s = struct.unpack_from('<II', b, off)
    if c in (0xd, 0xc, 0x80000018, 0x8000001f, 0x20):
        so = off + struct.unpack_from('<I', b, off + 8)[0]
        if bytes(b[so:off + s]).split(b'\0')[0] == old:
            assert len(new) < off + s - so, 'new name does not fit'
            b[so:off + s] = new + b'\0' * (off + s - so - len(new)); n += 1
    off += s
open(p, 'wb').write(b); print(f'dylib_rename: {n} load command(s) in {p.rsplit("/", 1)[-1]}')
sys.exit(0 if n else 1)
