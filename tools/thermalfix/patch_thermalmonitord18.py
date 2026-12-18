#!/usr/bin/env python3
# Patch iPadOS 18.7.12 (22H390) thermalmonitord so the iPhone 7 / 7 Plus boards get a product object.
# Same fix as the 17 port's patch_thermalmonitord.py (17.7), re-derived for 18 (PORT_LOG 2026-12-09 "thermalfix for 18"):
# -[ThermalManager createNewProduct:] switches on a hash of hw.model (h=c0; h*=c1; h+=c2; h*=c3; ... over "D101AP",
# int32) to pick a "tm<md5(board minus AP)>" class. D101AP/D111AP (0xca4090/0xca4fe0) end at the leaf that compares
# 0xd0aa61, D10AP/D11AP (0x35a84/0x35ac5) at the leaf that compares 0x36d8f; both leaves fall to the no-product default.
# They now branch to the J120 (iPad Pro 2 12.9) case block, whose adrp/add is retargeted at the superclass slot of
# tm1999e1... (J171) = CommonProduct (the generic product: everything comes from the plist). 18 builds the class
# address with adrp+add (17: one adr), so the case block changes two instructions.
# Checked by simulating both switch trees: in 17 these hashes reach exactly the two leaves the 17 patch changes.
# usage: patch_thermalmonitord18.py <in> <out>
import struct, sys
b = bytearray(open(sys.argv[1], 'rb').read())
BASE = 0x100000000
def get(va): return struct.unpack_from('<I', b, va - BASE)[0]
def put(va, old, new):
    assert get(va) == old, f'{va:#x}: {get(va):#010x} != {old:#010x} (not stock 22H390 thermalmonitord?)'
    struct.pack_into('<I', b, va - BASE, new)
def adrp(pc, rd, tgt):
    off = ((tgt & ~0xfff) - (pc & ~0xfff)) >> 12
    return 0x90000000 | ((off & 3) << 29) | (((off >> 2) & 0x7ffff) << 5) | rd
def add_imm(rd, rn, imm): return 0x91000000 | (imm << 10) | (rn << 5) | rd
def bcond(pc, cond, tgt):
    off = (tgt - pc) >> 2; return 0x54000000 | ((off & 0x7ffff) << 5) | cond
CASE = 0x1000127e4          # J120 case: adrp x8, classref@page; add x8, x8, #0x90; b 0x1000127f8 (ldr x0,[x8]; alloc + initProduct:)
SUPER = 0x10009d0c8         # tm1999e121298b648399d013196e64b976 (J171) class 0x10009d0c0 +8 = superclass = CommonProduct
DEFAULT = 0x10001280c
assert b[0x636d2:0x636f4] == b'tm1999e121298b648399d013196e64b976'
put(CASE, adrp(CASE, 8, 0x100080090), adrp(CASE, 8, SUPER))
put(CASE + 4, add_imm(8, 8, 0x090), add_imm(8, 8, SUPER & 0xfff))
put(0x100012108, bcond(0x100012108, 1, DEFAULT), bcond(0x100012108, 1, CASE))   # leaf of D101AP/D111AP
put(0x10001205c, bcond(0x10001205c, 1, DEFAULT), bcond(0x10001205c, 1, CASE))   # leaf of D10AP/D11AP
open(sys.argv[2], 'wb').write(b)
print('patched', sys.argv[2])
