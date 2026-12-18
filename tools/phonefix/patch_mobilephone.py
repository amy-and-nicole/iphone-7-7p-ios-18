#!/usr/bin/env python3
"""patch_mobilephone.py <MobilePhone>: hide the keypad's line pill (SE 2 18.7.8 Phone app, 22H352), in place.

The pill top left of the keypad is the dual-SIM line picker ("Select the line you would like to use now."). On the
iPhone 7 (one SIM, blank line label) it showed empty, and its menu offered "Use USER_LABEL_PRIMARY Line".
-[PHHandsetDialerLCDView pillView] creates the TPPillView visible; only the dual-SIM path (refreshLocalizedSenderIdentity,
gated on MobileGestalt's Dual SIM policy) ever hides or fills it, so on a single-SIM phone it stays up. Two patches:
1. pillView getter: its second setContentHuggingPriority:forAxis: call (axis 0, pointless on a hidden view) becomes
   setHidden:YES (mov x2,#1; bl to the app's own setHidden: selector stub 0x10020e6a0).
2. -[PHHandsetDialerLCDView setSenderIdentity:]: cbz x21 -> b, so nothing un-hides it later. The selected identity is
   still set, so calls use the SIM line as before.
"""
import struct, sys
p = sys.argv[1]; d = bytearray(open(p, 'rb').read())
assert struct.unpack_from('<I', d, 0)[0] == 0xfeedfacf, 'not a thin 64-bit Mach-O'
u = lambda a: struct.unpack_from('<I', d, a)[0]     # __TEXT at file offset 0, vmaddr 0x100000000
STUB = 0x20e6a0
assert (u(STUB), u(STUB + 4)) == (0xf0000681, 0xf9463c21), 'setHidden: stub not where expected (not 22H352?)'
bl = lambda at, to: 0x94000000 | (((to - at) >> 2) & 0x3ffffff)
patches = [  # (offset, original, new, context offset, context word)
    (0x99840, 0xd2800002, 0xd2800022, 0x9983c, 0x1e204100),        # mov x2,#0 -> #1 (after fmov s0,s8)
    (0x99844, 0x9405cfdf, bl(0x99844, STUB), 0x99848, 0xf8756a68),   # bl setContentHuggingPriority -> bl setHidden:
    (0x97998, 0xb4000215, 0x14000010, 0x9799c, 0x52800002),         # cbz x21,+0x40 -> b +0x40 (setHidden:YES path)
]
if all(u(o) == n for o, _, n, _, _ in patches):
    print('already patched'); sys.exit(0)
for o, old, new, c, cv in patches:
    assert u(o) in (old, new), f'unexpected instruction {u(o):#x} at {o:#x} (not the 22H352 MobilePhone?)'
    assert u(c) == cv, f'context mismatch at {c:#x}'
for o, _, new, _, _ in patches:
    struct.pack_into('<I', d, o, new)
open(p, 'wb').write(d); print('line pill hidden')
