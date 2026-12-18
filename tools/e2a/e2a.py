# e2a.py <in> <out>: convert a thin arm64e Mach-O (iOS 17 SE 2 userland) to plain arm64 for the A10, in place, one for one.
#  - code: RETAA/RETAB -> RET; BRAA/BRAB/BRAAZ/BRABZ/BLRAA/... -> BR/BLR Xn; PAC*/AUT*/XPAC* data-processing ops -> NOP.
#    Hint-space PAC (PACIBSP, AUTIBSP, ...) already executes as NOP on ARMv8.0 and is left alone.
#  - LSE atomics LD{ADD,CLR,EOR,SET}/SWP (any size, any ordering) -> B to a stub doing the same with an LDAXR/STLXR loop
#    (acquire-release, at least as strong as the original), then B back. Stubs go at the end of the header padding (the gap
#    between the load commands and the first section, mapped r-x with __TEXT); the start of the gap stays free for later load
#    commands; if that's too small, the zero tail of __TEXT after its last section (2026-12-10, SE 2 18 daemons).
#    A stub lowers sp by 0x100 (past the 128-byte red zone), saves 3 scratch registers there, restores them.
#  - FMOV Hd,#imm (FP16) -> MOVI Vd.4H,#imm,LSL #8 when the half's low byte is 0 (e.g. 1.0); FMOV Wd,Hn / Hd,Wn ->
#    FMOV Wd,Sn / Sd,Wn; FCSEL Hd -> FCSEL Sd; FCMP/FCMPE Hn,{Hm,#0} -> a stub (fcvt to single in saved scratch
#    registers, compare); other FP16 scalar ops (ftype=half, any sf / bit 21) fail.
#  - CAS/CASA/CASL/CASAL (any size) -> B to a stub: LDAXR, compare, STLXR loop, CLREX on mismatch, old value to Rs;
#    NZCV saved and restored around the compare (CAS doesn't set flags). 2026-12-11, for the SE 2 18 fairplayd.H2.
#    Anything else ARMv8.1+ the A10 can't run (CASP, LD{S,U}{MAX,MIN}, LDAPR, LDRAA/LDRAB, PACGA, FJCVTZS) still fails.
#  - chained fixups: DYLD_CHAINED_PTR_ARM64E / ARM64E_USERLAND / ARM64E_USERLAND24 -> DYLD_CHAINED_PTR_64_OFFSET. Auth
#    rebases/binds become plain ones (diversity/key dropped: the arm64 dyld and the iPad cache never sign or authenticate).
#  - header: cpusubtype ARM64E (+ ptrauth ABI bits) -> ARM64_ALL.
# The code signature is left stale; re-sign the output (codesign -f -s - --entitlements ...).
import struct, sys

CPU_ARM64 = 0x0100000C
LC_SEGMENT_64, LC_DYLD_CHAINED_FIXUPS = 0x19, 0x80000034
S_ATTR_PURE_INSTRUCTIONS, S_ATTR_SOME_INSTRUCTIONS = 0x80000000, 0x400
NOP, RET = 0xD503201F, 0xD65F03C0
PTR_ARM64E, PTR_64_OFFSET, PTR_ARM64E_USERLAND, PTR_ARM64E_USERLAND24 = 1, 6, 9, 12


def die(msg):
    sys.exit('e2a: ' + msg)


def unsupported(w):
    # instructions with no in-place arm64 equivalent
    if (w & 0x3F207C00) == 0x08207C00: return 'CAS/CASP'            # compare-and-swap (LSE)
    if (w & 0x3F200C00) == 0x38200000: return 'LSE atomic'          # LDADD/LDCLR/LDEOR/LDSET/LD{S,U}{MAX,MIN}/SWP (o3/opc)
    if (w & 0x3FFFFC00) == 0x38BFC000: return 'LDAPR'
    if (w & 0xFF200400) == 0xF8200400: return 'LDRAA/LDRAB'
    if (w & 0xFFE0FC00) == 0x9AC03000: return 'PACGA'
    if (w & 0xFFFFFC00) == 0x1E7E0000: return 'FJCVTZS'
    if (w & 0x7FC00000) == 0x1EC00000 and (w & 0xFFFFFC00) not in (0x1EE24000, 0x1EE2C000) \
            and rewrite(w) is None and fcmp16_kind(w) is None:
        return 'FP16 scalar'      # any scalar FP op with ftype=half (sf 0/1, bit 21 0/1); FCVT Sd/Dd,Hn are v8.0
    return None


LSE_OPS = {0: 'add', 1: 'clr', 2: 'eor', 3: 'set'}


def lse_kind(w):
    # LDADD/LDCLR/LDEOR/LDSET/SWP (+A/L/AL, B/H/W/X) -> (size, op, Rs, Rn, Rt); None for anything else
    if (w & 0x3F200C00) != 0x38200000 or (w >> 26) & 1: return None
    o3, opc = (w >> 15) & 1, (w >> 12) & 7
    op = 'swp' if (o3, opc) == (1, 0) else LSE_OPS.get(opc) if not o3 else None
    if op is None: return None
    return w >> 30, op, (w >> 16) & 31, (w >> 5) & 31, w & 31


def cas_kind(w):
    # CAS/CASA/CASL/CASAL (B/H/W/X) -> (size, Rs, Rn, Rt); None for anything else (CASP has bit 23 clear)
    if (w & 0x3FA07C00) != 0x08A07C00: return None
    return w >> 30, (w >> 16) & 31, (w >> 5) & 31, w & 31


def cas_stub(site, stub, size, rs, rn, rt):
    # same as the CAS at <site>: ldaxr; compare with Rs (zero-extended to the size); stlxr Rt on match, clrex on mismatch;
    # Rs = the loaded value. Acquire on every path (ldaxr), release on the store: at least CASAL's ordering.
    if rn == 31: die('CAS on [sp] at 0x%x' % site)
    st, old, cv, fl = [r for r in range(9, 18) if r not in (rs, rn, rt)][:4]
    sf = 1 if size == 3 else 0
    w = [0xD10403FF,                                        # sub sp, sp, #0x100
         0xA9000000 | (old << 10) | (31 << 5) | st,          # stp x<st>, x<old>, [sp]
         0xA9010000 | (fl << 10) | (31 << 5) | cv,           # stp x<cv>, x<fl>, [sp, #16]
         0xD53B4200 | fl]                                    # mrs x<fl>, nzcv
    if size == 0: w.append(0x53001C00 | (rs << 5) | cv)     # uxtb w<cv>, w<rs>
    elif size == 1: w.append(0x53003C00 | (rs << 5) | cv)   # uxth w<cv>, w<rs>
    else: w.append((sf << 31) | 0x2A0003E0 | (rs << 16) | cv)  # mov cv, rs
    loop = len(w)
    w.append((size << 30) | 0x085FFC00 | (rn << 5) | old)   # ldaxr{b,h,} old, [xn]
    w.append((sf << 31) | 0x6B00001F | (cv << 16) | (old << 5))  # cmp old, cv
    bne = len(w); w.append(0)                               # b.ne fail (patched below)
    w.append((size << 30) | 0x0800FC00 | (st << 16) | (rn << 5) | rt)  # stlxr{b,h,} wst, rt, [xn]
    w.append(0x35000000 | (((loop - len(w)) & 0x7FFFF) << 5) | st)     # cbnz wst, loop
    w.append(0x14000002)                                    # b done (over the clrex)
    w[bne] = 0x54000001 | (((len(w) - bne) & 0x7FFFF) << 5)            # b.ne fail
    w.append(0xD503305F)                                    # fail: clrex
    if rs != 31:
        w.append((sf << 31) | 0x2A0003E0 | (old << 16) | rs)            # done: mov rs, old
    w += [0xD51B4200 | fl,                                   # msr nzcv, x<fl>
          0xA9400000 | (old << 10) | (31 << 5) | st,          # ldp x<st>, x<old>, [sp]
          0xA9410000 | (fl << 10) | (31 << 5) | cv,           # ldp x<cv>, x<fl>, [sp, #16]
          0x910403FF]                                         # add sp, sp, #0x100
    back = site + 4 - (stub + 4*len(w))
    w.append(0x14000000 | ((back >> 2) & 0x3FFFFFF))           # b site+4
    return w


def fcmp16_kind(w):
    # FCMP/FCMPE Hn,Hm / Hn,#0.0 (FP16) -> (n, m or None, e); None for anything else
    if (w & 0xFFE0FC07) != 0x1EE02000: return None
    return (w >> 5) & 31, None if w & 8 else (w >> 16) & 31, (w >> 4) & 1


def fcmp16_stub(site, stub, n, m, e):
    # widen both halves to single in two scratch registers (saved on the stack) and compare those; NZCV is the same
    a, c = [r for r in (28, 29, 30, 31) if r not in (n, m)][:2]
    w = [0xD10083FF,                                        # sub sp, sp, #0x20
         0x6D0003E0 | (c << 10) | a,                         # stp d<a>, d<c>, [sp]
         0x1EE24000 | (n << 5) | a]                          # fcvt s<a>, h<n>
    if m is not None: w.append(0x1EE24000 | (m << 5) | c)    # fcvt s<c>, h<m>
    w.append(0x1E202000 | ((c if m is not None else 0) << 16) | (a << 5) | (8 if m is None else 0) | (e << 4))  # fcmp(e)
    w += [0x6D4003E0 | (c << 10) | a,                        # ldp d<a>, d<c>, [sp]
          0x910083FF]                                        # add sp, sp, #0x20
    back = site + 4 - (stub + 4*len(w))
    w.append(0x14000000 | ((back >> 2) & 0x3FFFFFF))         # b site+4
    return w


def lse_stub(site, stub, size, op, rs, rn, rt):
    # instruction words for one stub at address <stub>, replacing the LSE op at <site>
    if rn == 31: die('LSE op on [sp] at 0x%x' % site)
    t = [r for r in range(9, 18) if r not in (rs, rn, rt)][:3]
    st, old, new = t                                        # status, loaded value, value to store
    sf = 1 if size == 3 else 0
    alu = {'add': 0x0B000000, 'clr': 0x0A200000, 'eor': 0x4A000000, 'set': 0x2A000000}
    w = [0xD10403FF,                                        # sub sp, sp, #0x100
         0xA9000000 | (old << 10) | (31 << 5) | st,          # stp x<st>, x<old>, [sp]
         0xF9000800 | (31 << 5) | new]                       # str x<new>, [sp, #16]
    loop = len(w)
    w.append((size << 30) | 0x085FFC00 | (rn << 5) | old)   # ldaxr{b,h,} old, [xn]
    if op == 'swp':
        w.append((sf << 31) | 0x2A0003E0 | (rs << 16) | new)          # mov new, rs
    else:
        w.append((sf << 31) | alu[op] | (rs << 16) | (old << 5) | new)  # new = old OP rs (clr: old & ~rs)
    w.append((size << 30) | 0x0800FC00 | (st << 16) | (rn << 5) | new)  # stlxr{b,h,} wst, new, [xn]
    w.append(0x35000000 | (((loop - len(w)) & 0x7FFFF) << 5) | st)     # cbnz wst, loop
    if rt != 31:
        w.append((sf << 31) | 0x2A0003E0 | (old << 16) | rt)            # mov rt, old
    w += [0xA9400000 | (old << 10) | (31 << 5) | st,          # ldp x<st>, x<old>, [sp]
          0xF9400800 | (31 << 5) | new,                       # ldr x<new>, [sp, #16]
          0x910403FF]                                         # add sp, sp, #0x100
    back = site + 4 - (stub + 4*len(w))
    w.append(0x14000000 | ((back >> 2) & 0x3FFFFFF))           # b site+4
    return w


def rewrite(w):
    if (w & 0xFFE00C00) == 0x1EE00C00:                     # FCSEL Hd,Hn,Hm,cond -> FCSEL Sd,Sn,Sm: a bit copy, the low
        return w ^ 0x00C00000                               # 16 bits of the result are the selected half
    if (w & 0xFFFFFC00) in (0x1EE60000, 0x1EE70000):      # FMOV Wd,Hn / FMOV Hd,Wn (FP16) -> FMOV Wd,Sn / FMOV Sd,Wn:
        return w ^ 0x00C00000                               # an H write zeroes bits 16+, so the low 16 bits move unchanged
    if (w & 0xFFE01FE0) == 0x1EE01000:                     # FMOV Hd, #imm (FP16, v8.2) -> MOVI Vd.4H, #hi, LSL #8
        i8 = (w >> 13) & 0xFF                               # half = a:~b:bb:cd:efgh:000000; one MOVI needs gh == 0
        a, b_, cd, efgh = i8 >> 7, (i8 >> 6) & 1, (i8 >> 4) & 3, i8 & 15
        h = (a << 15) | ((b_ ^ 1) << 14) | (b_ << 13) | (b_ << 12) | (cd << 10) | (efgh << 6)
        if h & 0xFF == 0:                                   # every lane = h (scalar FMOV zeroes lanes 1-7; callers read lane 0)
            hi = h >> 8
            return 0x0F00A400 | ((hi >> 5) << 16) | ((hi & 31) << 5) | (w & 31)
    if w in (0xD65F0BFF, 0xD65F0FFF):                       # RETAA / RETAB
        return RET
    if (w & 0xFEDFF800) == 0xD61F0800:                      # BRAA/BRAB/BRAAZ/BRABZ/BLRAA/BLRAB/BLRAAZ/BLRABZ
        return 0xD61F0000 | (w & 0x00200000) | (w & 0x3E0)  # BR / BLR Xn (bit 21 = link)
    if (w & 0xFFFF0000) == 0xDAC10000 and ((w >> 10) & 0x3F) <= 0x11:   # PACIA..AUTDZB, XPACI, XPACD
        return NOP
    return None


def main(src, dst):
    b = bytearray(open(src, 'rb').read())
    magic, cpu, sub, ftype, ncmds, sizeofcmds = struct.unpack_from('<IiIIII', b, 0)
    if magic != 0xFEEDFACF or cpu != CPU_ARM64: die('not a thin 64-bit arm64 Mach-O')
    if (sub & 0xFF) != 2: die('not arm64e (cpusubtype 0x%x)' % sub)
    struct.pack_into('<I', b, 8, 0)                         # CPU_SUBTYPE_ARM64_ALL

    segs, fixups, codesecs, textend = [], None, [], 0
    off = 32
    for _ in range(ncmds):
        cmd, size = struct.unpack_from('<II', b, off)
        if cmd == LC_SEGMENT_64:
            name = b[off+8:off+24].rstrip(b'\0').decode()
            vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<QQQQ', b, off+24)
            nsects = struct.unpack_from('<I', b, off+64)[0]
            segs.append((name, vmaddr, vmsize, fileoff, filesize))
            for i in range(nsects):
                s = off + 72 + i*80
                sname = b[s:s+16].rstrip(b'\0').decode()
                addr, ssize, soff = struct.unpack_from('<QQI', b, s+32)
                flags = struct.unpack_from('<I', b, s+64)[0]
                if name == '__TEXT' and soff: textend = max(textend, soff + ssize)
                if flags & (S_ATTR_PURE_INSTRUCTIONS | S_ATTR_SOME_INSTRUCTIONS):
                    codesecs.append((name + ',' + sname, soff, ssize))
        elif cmd == LC_DYLD_CHAINED_FIXUPS:
            fixups = struct.unpack_from('<II', b, off+8)
        off += size
    base = next(s[1] for s in segs if s[0] == '__TEXT')

    # --- code ---
    nrw, bad, lse = {}, {}, []
    for name, soff, ssize in codesecs:
        for p in range(soff, soff + ssize - 3, 4):
            w = struct.unpack_from('<I', b, p)[0]
            k = lse_kind(w)
            if k:
                lse.append((p, lse_stub, k))
                continue
            k = fcmp16_kind(w)
            if k:
                lse.append((p, fcmp16_stub, k))
                continue
            k = cas_kind(w)
            if k:
                lse.append((p, cas_stub, k))
                continue
            u = unsupported(w)
            if u:
                bad[u] = bad.get(u, 0) + 1
                continue
            n = rewrite(w)
            if n is not None:
                struct.pack_into('<I', b, p, n)
                k = 'ret' if n == RET else 'nop' if n == NOP else 'fp16' if (n & 0xFFF8FC00) == 0x0F00A400 or (w & 0x7FC00000) == 0x1EC00000 else 'br/blr'
                nrw[k] = nrw.get(k, 0) + 1
    if bad: die('unsupported instructions: %s' % bad)
    if lse:
        tseg = next(s for s in segs if s[0] == '__TEXT')
        if tseg[3] != 0: die('__TEXT does not start at file offset 0')
        if any(not c[0].startswith('__TEXT,') or c[1] + c[2] > tseg[4] for c in codesecs): die('code outside __TEXT')
        cave_lo = 32 + sizeofcmds + 256                         # keep room for later load commands
        cave_hi = min(c[1] for c in codesecs)
        stubs = [g(base + p, 0, *k) for p, g, k in lse]         # sizes only
        need = 4 * sum(len(x) for x in stubs)
        top = cave_hi & ~3
        at = top - need
        if at < cave_lo:
            # 18 SE 2 binaries with little header padding: use the zero tail of __TEXT after its last section instead
            # (same r-x mapping; it's inside __TEXT's filesize, so it's in the file and covered by the signature).
            tail_lo, tail_hi = (textend + 15) & ~15, tseg[3] + tseg[4]
            if tail_hi - tail_lo < need:
                die('no room for %d stubs (%d bytes needed, %d free in the header, %d at the end of __TEXT)'
                    % (len(lse), need, top - cave_lo, tail_hi - tail_lo))
            at, top = tail_lo, tail_lo + need
            nrw['tail_cave'] = need
        if any(b[at:top]): die('stub cave is not empty')
        for p, g, k in lse:
            words = g(base + p, base + at, *k)
            for i, x in enumerate(words): struct.pack_into('<I', b, at + 4*i, x)
            struct.pack_into('<I', b, p, 0x14000000 | (((at - p) >> 2) & 0x3FFFFFF))   # b stub
            at += 4 * len(words)
        for g, nm in ((lse_stub, 'lse'), (fcmp16_stub, 'fcmp16'), (cas_stub, 'cas')):
            n = sum(1 for x in lse if x[1] is g)
            if n: nrw[nm] = n

    # --- chained fixups ---
    if not fixups: die('no LC_DYLD_CHAINED_FIXUPS')
    fo = fixups[0]
    ver, starts_off, imports_off, symbols_off, nimports, ifmt, sfmt = struct.unpack_from('<IIIIIII', b, fo)
    si = fo + starts_off
    nseg = struct.unpack_from('<I', b, si)[0]
    stats = {'rebase': 0, 'auth_rebase': 0, 'bind': 0, 'auth_bind': 0}
    for i in range(nseg):
        so = struct.unpack_from('<I', b, si + 4 + 4*i)[0]
        if not so: continue
        ss = si + so
        size, page_size, pfmt, seg_off, maxp, npages = struct.unpack_from('<IHHQIH', b, ss)
        if pfmt not in (PTR_ARM64E, PTR_ARM64E_USERLAND, PTR_ARM64E_USERLAND24): die('pointer format %d' % pfmt)
        struct.pack_into('<H', b, ss + 6, PTR_64_OFFSET)
        seg = next(s for s in segs if s[1] - base <= seg_off < s[1] - base + s[2])
        seg_file = seg[3] + (seg_off - (seg[1] - base))
        for pg in range(npages):
            start = struct.unpack_from('<H', b, ss + 22 + 2*pg)[0]
            if start == 0xFFFF: continue
            if start & 0x8000: die('multi-start pages')
            p = seg_file + pg*page_size + start
            while True:
                v = struct.unpack_from('<Q', b, p)[0]
                nxt = (v >> 51) & 0x7FF
                isbind, isauth = (v >> 62) & 1, (v >> 63) & 1
                if isbind:
                    ordinal = v & (0xFFFFFF if pfmt == PTR_ARM64E_USERLAND24 else 0xFFFF)
                    addend = 0
                    if not isauth:
                        addend = (v >> 32) & 0x7FFFF
                        if addend & 0x40000: addend -= 0x80000
                    if not 0 <= addend <= 0xFF: die('bind addend %d does not fit' % addend)
                    nv = ordinal | (addend << 24) | (1 << 63)
                    stats['auth_bind' if isauth else 'bind'] += 1
                else:
                    if isauth:
                        target, high8 = v & 0xFFFFFFFF, 0
                    else:
                        target, high8 = v & 0x7FFFFFFFFFF, (v >> 43) & 0xFF
                        if pfmt == PTR_ARM64E: target -= base           # format 1: vmaddr; 64_OFFSET wants an offset
                    if not 0 <= target < (1 << 36): die('rebase target 0x%x out of range' % target)
                    nv = target | (high8 << 36)
                    stats['auth_rebase' if isauth else 'rebase'] += 1
                nv |= (nxt * 2) << 51                               # stride 8 -> stride 4
                struct.pack_into('<Q', b, p, nv)
                if not nxt: break
                p += nxt * 8
    open(dst, 'wb').write(b)
    print('e2a: %s: code %s, fixups %s' % (src.split('/')[-1], nrw, stats))


if __name__ == '__main__':
    if len(sys.argv) != 3: die('usage: e2a.py <in> <out>')
    main(sys.argv[1], sys.argv[2])
