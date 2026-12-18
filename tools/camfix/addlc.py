# addlc.py <in> <out> <dylib path>: add LC_LOAD_WEAK_DYLIB <dylib path> to a thin arm64 Mach-O in its header padding.
import struct,sys
src,dst,path=sys.argv[1],sys.argv[2],sys.argv[3]
d=bytearray(open(src,'rb').read())
assert struct.unpack_from('<I',d,0)[0]==0xfeedfacf, 'not a thin 64-bit Mach-O'
assert path.encode() not in d, 'already patched'
ncmds,sizeofcmds=struct.unpack_from('<II',d,16)
end=32+sizeofcmds
off=32; first=len(d)
for _ in range(ncmds):
    cmd,sz=struct.unpack_from('<II',d,off)
    if cmd==0x19:
        nsect=struct.unpack_from('<I',d,off+64)[0]
        for i in range(nsect):
            so=struct.unpack_from('<I',d,off+72+i*80+48)[0]
            ssz=struct.unpack_from('<Q',d,off+72+i*80+40)[0]
            if so and ssz: first=min(first,so)
    off+=sz
name=path.encode()+b'\0'
lsz=(24+len(name)+7)&~7
assert first-end>=lsz and all(b==0 for b in d[end:end+lsz]), f'no room: {first-end} < {lsz}'
lc=struct.pack('<IIIIII',0x80000018,lsz,24,2,0x10000,0x10000)+name
d[end:end+lsz]=lc+b'\0'*(lsz-len(lc))
struct.pack_into('<II',d,16,ncmds+1,sizeofcmds+lsz)
open(dst,'wb').write(d)
print(f'added LC_LOAD_WEAK_DYLIB {path} ({lsz} bytes, {first-end-lsz} header bytes left)')
