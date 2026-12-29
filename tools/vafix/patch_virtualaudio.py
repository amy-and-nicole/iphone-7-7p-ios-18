#!/usr/bin/env python3
"""patch_virtualaudio.py <VirtualAudio>: two iOS 18 compatibility fixes for iOS 15.8's VirtualAudio (19H366), in place.

1. 0x3c2574 (Device_BluetoothUnified_Aspen.cpp, 'avap' query): removes a premature CFRelease(x21) before CACFArray
   reads x21 via CFArrayGetCount at 0x3c25a0 and releases it at 0x3c25a8. Under iOS 18's BTAudioHALPlugin the
   returned CFArray can have retain count 1, so the UAF zeroes isa and crash-loops audiomxd ("CF objects must have
   a non-zero isa"), breaking Bluetooth audio and stalling the system.
2. 0x188518 (kAudioDevicePropertyIOThreadOSWorkgroup / 'oswg'): skips registering VirtualAudio's iOS 15 workgroup
   on iOS 18's HALS_IOThread, which otherwise fails os_workgroup_interval_start with EINVAL (22) every IO buffer
   and can keep VAD [vzzz] (Actuator) streaming and blocking deep sleep.

Leaves the binary untouched if the Mach-O header or context words don't match (tested on iPhone9,2 / D11AP).
Re-sign ad hoc afterwards with -i com.apple.audio.CoreAudio.VirtualAudio.
"""
import struct, sys

PATCHES = [
    # (name, offset, old, new, context dict)
    (
        "bt-avap-uaf",
        0x3c2574,
        0x97f50e41,  # bl 0x105e78 (CFRelease(x21))
        0xd503201f,  # nop (0x3c25a8 releases x21 after 0x3c25a0 reads it)
        {
            0x3c2564: 0xf9400115,  # ldr x21, [x8]
            0x3c2568: 0xf900011f,  # str xzr, [x8]
            0x3c256c: 0xa90557e9,  # stp x9, x21, [sp, #0x50]
            0x3c2570: 0x910143e0,  # add x0, sp, #0x50
            0x3c2578: 0x910023e0,  # add x0, sp, #0x8
            0x3c25a0: 0x97f29a4b,  # bl 0x68ecc (CFArrayGetCount)
            0x3c25a8: 0x97f232ce,  # bl 0x4f0e0 (CFRelease)
        },
    ),
    (
        "oswg-workgroup",
        0x188518,
        0xf941ee68,  # ldr x8, [x19, #0x3d8]
        0x14000069,  # b 0x1886bc (skip setting 'oswg')
        {
            0x188510: 0xf9400b60,  # ldr x0, [x27, #0x10]
            0x188514: 0xf901c660,  # str x0, [x19, #0x388]
            0x18851c: 0xb4000d08,  # cbz x8, 0x1886bc
            0x18868c: 0xf941ee68,  # ldr x8, [x19, #0x3d8]
            0x1886b4: 0x97fc203a,  # bl 0x9079c (AudioObjectSetPropertyData 'oswg')
        },
    ),
]

path = sys.argv[1]
d = bytearray(open(path, "rb").read())
if len(d) < 0x400000 or struct.unpack_from("<I", d, 0)[0] != 0xfeedfacf:
    print("VirtualAudio signature not recognized (not 19H366 arm64 Mach-O), left alone")
    sys.exit(0)

u = lambda a: struct.unpack_from("<I", d, a)[0]
if all(u(o) == new for _, o, _, new, _ in PATCHES):
    print("VirtualAudio already patched")
    sys.exit(0)

for name, o, old, new, ctx in PATCHES:
    if u(o) not in (old, new) or any(u(a) != v for a, v in ctx.items()):
        print(f"VirtualAudio signature mismatch at {name} ({o:#x}), left alone")
        sys.exit(0)

for name, o, old, new, _ in PATCHES:
    struct.pack_into("<I", d, o, new)
    print(f"patched {name} at {o:#x}: {old:#010x} -> {new:#010x}")

open(path, "wb").write(d)
