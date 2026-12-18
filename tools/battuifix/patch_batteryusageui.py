#!/usr/bin/env python3
"""patch_batteryusageui <in> <out>: Battery Health page spins forever on the iPhone 7 (iOS 18.7.12, 22H390 BatteryUsageUI).

+[BatteryUIResourceClass genuineBatteryStatus] (0x35d28):
    MGGetBoolAnswer("D6/BMDrlb8V3WSiqL8gL+w") false        -> 0   (no battery authentication on this device)
    getAuthData (IOPMPowerSource / AppleAuthCPRelay) nil    -> -1
    isTrustedForUI true / false                             -> 1 / 2
-[BatteryHealthUIController headerSpecifiers] shows only a spinner while the status is -1 (waiting for the auth data).
The iPad userland's MobileGestalt answers that key true on the D10x/D11x, but the iPhone 7 battery has no auth chip,
so there is never any auth data: the page stays on the spinner. Fix: the "no auth data" result becomes 0, the same as
"device has no battery authentication" (the stock iPhone 7 case), so the page loads normally.
    0x35dbc  mov w20, #-1 (0x12800014)  ->  mov w20, #0 (0x52800014)
"""
import struct, sys

SITE, OLD, NEW = 0x35dbc, 0x12800014, 0x52800014
CONTEXT = {0x35db4: 0x52800014,   # mov w20, #0  (the MG-false branch)
           0x35da8: 0x52800028,   # mov w8, #1
           0x35dac: 0x1a881514}   # cinc w20, w8, eq

src, dst = sys.argv[1], sys.argv[2]
b = bytearray(open(src, "rb").read())
w = lambda a: struct.unpack_from("<I", b, a)[0]
for a, v in CONTEXT.items():
    assert w(a) == v, f"{a:#x}: {w(a):#x} != {v:#x} (not the 22H390 BatteryUsageUI)"
assert w(SITE) == OLD, f"{SITE:#x}: {w(SITE):#x} != {OLD:#x}"
struct.pack_into("<I", b, SITE, NEW)
open(dst, "wb").write(b)
print(f"patched {SITE:#x}: {OLD:#x} -> {NEW:#x}")
