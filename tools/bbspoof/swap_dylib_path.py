# swap_dylib_path.py <in> <out> <old path> <new path>: rewrite the path of an existing LC_LOAD(_WEAK)_DYLIB in place
# (thin arm64 Mach-O). The load-command count, sizes and order stay the same, so library ordinals (two-level
# namespace binds) are untouched. Used to make bbspoof.dylib take the first dependency slot of CommCenter
# (/usr/appleinternal/lib/liblinkguard.dylib, weak, absent on device: its only import, __linkguard_init, is weak),
# so its initializer runs before any telephony library's. Appending a new LC instead runs it last; inserting one
# first shifts every ordinal (dyld: "Symbol not found").
import struct, sys
src, dst, old, new = sys.argv[1], sys.argv[2], sys.argv[3].encode(), sys.argv[4].encode()
b = bytearray(open(src, 'rb').read())
magic, cpu, sub, ft, ncmds, sizeofcmds = struct.unpack_from('<6I', b, 0)
assert magic == 0xfeedfacf
off = 32
for i in range(ncmds):
    cmd, sz = struct.unpack_from('<II', b, off)
    if cmd in (0xc, 0x80000018):
        noff = struct.unpack_from('<I', b, off + 8)[0]
        p = bytes(b[off+noff:off+sz]).split(b'\0')[0]
        if p == old:
            assert len(new) < sz - noff, 'new path too long'
            b[off+noff:off+sz] = new + b'\0' * (sz - noff - len(new))
            open(dst, 'wb').write(b)
            print(f'swapped LC {i}: {old.decode()} -> {new.decode()} -> {dst}'); sys.exit(0)
    off += sz
sys.exit('path not found: ' + old.decode())
