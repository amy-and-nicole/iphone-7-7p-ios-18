# add_weak_dylib.py <in> <out> <dylib path>: append an LC_LOAD_WEAK_DYLIB into the header slack (thin arm64 Mach-O).
import struct, sys
src, dst, path = sys.argv[1], sys.argv[2], sys.argv[3].encode()
b = bytearray(open(src, 'rb').read())
magic, cpu, sub, ft, ncmds, sizeofcmds, flags, res = struct.unpack_from('<8I', b, 0)
assert magic == 0xfeedfacf
off = 32; first = None
for i in range(ncmds):
    cmd, sz = struct.unpack_from('<II', b, off)
    if cmd in (0xc, 0x80000018) and path in bytes(b[off:off+sz]): sys.exit('already has ' + path.decode())
    if cmd == 0x19:
        nsect = struct.unpack_from('<I', b, off + 64)[0]
        for s in range(nsect):
            sfo = struct.unpack_from('<I', b, off + 72 + 80*s + 48)[0]
            if sfo and (first is None or sfo < first): first = sfo
    off += sz
name = path + b'\0'; size = (24 + len(name) + 7) & ~7
lc = struct.pack('<IIIIII', 0x80000018, size, 24, 2, 0x10000, 0x10000) + name
lc += b'\0' * (size - len(lc))
end = 32 + sizeofcmds
assert end + size <= first, 'no header slack'
assert b[end:end+size] == b'\0' * size, 'slack not zero'
b[end:end+size] = lc
struct.pack_into('<II', b, 16, ncmds + 1, sizeofcmds + size)
open(dst, 'wb').write(b)
print(f'added LC_LOAD_WEAK_DYLIB {path.decode()} ({size} B) -> {dst}')
