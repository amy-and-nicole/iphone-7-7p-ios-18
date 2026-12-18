# patch_powerd.py <stock powerd> <out>: two battery-health fixes for the iPhone 7.
# 1. powerd's battery-health code looks the battery up with IOServiceMatching("AppleSmartBattery"); the iPhone 7's
#    battery is AppleARMPMUCharger (an IOPMPowerSource), so it finds nothing and reads NominalChargeCapacity/
#    DesignCapacity as 0. Rewrites the one "AppleSmartBattery" C string to "IOPMPowerSource" (null padded).
# 2. 18 (22H390) only: sub_10000ea4c returns the battery authentication status (1/2 = authenticated, 0 = failed,
#    -1 = no result). With the iPad userland powerd thinks the device has battery authentication (sub_10000e1e8), but
#    the iPhone 7 battery has no auth chip, so the status stays -1 and sub_10000e270 publishes Battery Service Flags
#    0x800000 / State -1, which Settings' Battery Health shows as an endless spinner. It now returns 1 (mov w0,#1; ret).
#    Not "no battery authentication" (sub_10000e1e8 = 0): on that path powerd skips the thermalmonitord
#    batteryHealth.UPOAware / p0Threshold registrations, sets flag 0x80000 and reports State 5 ("unable to determine").
#    Skipped when the bytes don't match (17.7 powerd).
# Re-sign afterwards with the stock entitlements.
import struct, sys
d = bytearray(open(sys.argv[1], 'rb').read())
old = b'\0AppleSmartBattery\0'
assert d.count(old) == 1, 'expected exactly one AppleSmartBattery C string'
i = d.find(old) + 1
d[i:i+18] = b'IOPMPowerSource'.ljust(18, b'\0')
print('patched match class at file offset 0x%x' % i)
AUTH = 0xea4c   # sub_10000ea4c, TEXT at file offset 0
sig = {0xea4c: 0xd101c3ff, 0xea50: 0xa9054ff4, 0xea54: 0xa9067bfd, 0xea70: 0x12800009, 0xeaf0: 0xd65f03c0}
if all(struct.unpack_from('<I', d, a)[0] == v for a, v in sig.items()):
    struct.pack_into('<II', d, AUTH, 0x52800020, 0xd65f03c0)
    print('patched battery-auth status at file offset 0x%x' % AUTH)
else:
    print('battery-auth status function not found (not the 22H390 powerd), left alone')
open(sys.argv[2], 'wb').write(d)
