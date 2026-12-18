#!/usr/bin/env python3
"""lc_room.py <raw dyldex output> <file> [bytes] : make header room for later load commands in <file>, in place.

iOS 18 SE 2 cache images come out of dyldex with no padding between the load commands and the first section, and
uncache adds LC_DYLD_CHAINED_FIXUPS (16 bytes), so the load commands run into __text; codesign's LC_CODE_SIGNATURE then
overwrites the first instructions too (NTKAegirFaceBundleCompanion: SIGILL at the start of __text, the Watch app's
face loading, 2026-12-10). cache_xplant.sh runs it on the raw file itself (<file> = <raw>) right after dyldex, so
uncache's command and the signature fit: it drops load commands dyld doesn't need to load an image (LC_SOURCE_VERSION,
then LC_DATA_IN_CODE, then an empty LC_FUNCTION_STARTS; uncache reads a real one) until there are <bytes> (default 32: uncache's 16 plus the
signature's 16) between the load commands and the first section. On a file whose load commands already cover the start
of a section it copies those bytes back from the raw file (same __TEXT layout, checked); only right for code no tool
rewrote there (uncache rewrites ADRPs), so that path is a fallback.
"""
import struct, sys

LC_SEGMENT_64 = 0x19
DROP = (0x2A, 0x29)                # LC_SOURCE_VERSION, LC_DATA_IN_CODE


def header(b):
    ncmds, sz = struct.unpack_from('<II', b, 16)
    off, cmds, first, text = 32, [], None, None
    for _ in range(ncmds):
        c, s = struct.unpack_from('<II', b, off)
        cmds.append((off, c, s))
        if c == LC_SEGMENT_64:
            name = b[off+8:off+24].rstrip(b'\0')
            fo = struct.unpack_from('<Q', b, off + 40)[0]
            if name == b'__TEXT': text = fo
            for i in range(struct.unpack_from('<I', b, off + 64)[0]):
                so = off + 72 + 80 * i
                size, sfo = struct.unpack_from('<QI', b, so + 40)
                if sfo and size and (first is None or sfo < first): first = sfo
        off += s
    return ncmds, sz, cmds, first, text


def main(rawp, outp, need=32):
    raw = open(rawp, 'rb').read()
    b = bytearray(open(outp, 'rb').read())
    ncmds, sz, cmds, first, text = header(b)
    real = sum(s for off, c, s in cmds)
    if real != sz:            # dyldex wrote sizeofcmds 8 short (EventKitSyncServices: uncache then put its command over
        print(f'lc_room: sizeofcmds {sz:#x} -> {real:#x} (sum of the load commands)')   # the last one, 2026-12-10)
        sz = real; struct.pack_into('<I', b, 20, sz)
        if rawp == outp: raw = bytes(b)
    end0 = 32 + sz
    if first - end0 >= need:
        if real != struct.unpack_from('<I', open(outp, 'rb').read(), 20)[0]: open(outp, 'wb').write(b)
        print(f'lc_room: {first - end0} bytes free, nothing to do'); return
    dropped = []
    for kind in DROP + (0x26,):
        for off, c, s in cmds:
            if kind == 0x26 and struct.unpack_from('<II', b, off + 8) != (0, 0): continue   # only an empty FUNCTION_STARTS
            if c == kind and first - (32 + sz) < need:
                dropped.append((off, s))
                sz -= s
    if not dropped:
        sys.exit(f'lc_room: only {first - end0} bytes free and nothing to drop')
    keep = b''.join(bytes(b[off:off+s]) for off, c, s in cmds if (off, s) not in dropped)
    b[32:end0] = keep + b'\0' * (end0 - 32 - len(keep))
    struct.pack_into('<II', b, 16, ncmds - len(dropped), sz)
    if end0 > first:                                    # load commands had covered the start of a section
        _, _, _, rfirst, rtext = header(raw)
        if rfirst != first or rtext != 0 or text != 0:
            sys.exit(f'lc_room: raw layout differs (first section {rfirst:#x} vs {first:#x}), cannot restore')
        b[first:end0] = raw[first:end0]
    open(outp, 'wb').write(b)
    print(f'lc_room: dropped {len(dropped)} load command(s), {first - (32 + sz)} bytes free'
          + (f', restored {end0 - first} section byte(s) from the raw file' if end0 > first else ''))


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 32)
