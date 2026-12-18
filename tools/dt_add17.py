#!/usr/bin/env python3 -I
# dt_add17.py <iphone.json> <ipad17.json> <out.json>
# Copies the iOS 17 device-tree additions that are not device identity (iPad 7 16.6.1 -> 17.7 diff) from the iPad 7
# 17.7 tree into the iPhone 7 15.8.8 tree, by node path. chrome-identifier / framebuffer-identifier are left out on
# purpose: they would make userspace treat the phone as an iPad. New nodes get fresh AAPL,phandle values.
# /filesystems e-apfs is left out too unless --eapfs: it turns on "Enhanced APFS" (the iPadOS 17 split User-volume
# layout) in apfs, AppleSEPKeyStore and usermanagerd ("Found EAPFS property in IODT" -> splitUserVolumeEnabled), which an
# iPhone data volume doesn't have. The iPad 7 16.6.1 DT (the 16 port's) has no e-apfs either.
import json, re, sys

PROPS = [
    ('/device-tree', 'device-tree-tag'),
    ('/device-tree/filesystems', 'e-apfs'),
    ('/device-tree/product', 'app-macho-architecture'),
    ('/device-tree/product', 'partition-style'),
    ('/device-tree/defaults', 'trm-enabled'),
    ('/device-tree/defaults', 'trm-profile'),
    ('/device-tree/chosen', 'cl4-entropy'),
    ('/device-tree/chosen', 'host-os-information'),
    # 17's AppleAVE2 maps one block per reg range; the iPad 7 17.7 tree (same T8010) has a 5th range 0x07c00000/0xc000 that
    # the 15.8.8 tree lacks -> panic "m_pcaHwC[pMap->saCHM[i].iID] != NULL" @AVE_Drv.cpp:1039 from mediaserverd (2026-12-07)
    ('/device-tree/arm-io/ave', 'reg'),
]
NODES = ['/device-tree/chosen/dynamic-object-map', '/device-tree/machine-timeouts']


def load(p):
    return json.loads(re.sub(r',(\s*[}\]])', r'\1', open(p).read()))


def name_of(node):
    return next((e['value'] for e in node if isinstance(e, dict) and e.get('name') == 'name'), None)


def index(node, path, out):
    p = path + '/' + str(name_of(node))
    out[p] = node
    for e in node:
        if isinstance(e, list):
            index(e, p, out)
    return out


def phandles(node, acc):
    for e in node:
        if isinstance(e, dict) and e.get('name') == 'AAPL,phandle':
            acc.append(e['value'])
        elif isinstance(e, list):
            phandles(e, acc)
    return acc


def set_prop(node, prop):
    for i, e in enumerate(node):
        if isinstance(e, dict) and e.get('name') == prop['name']:
            node[i] = prop
            return 'replaced'
    pos = next((i for i, e in enumerate(node) if isinstance(e, list)), len(node))
    node.insert(pos, prop)
    return 'added'


if '--eapfs' not in sys.argv[4:]:
    PROPS.remove(('/device-tree/filesystems', 'e-apfs'))
    print('dt_add17: skipping /filesystems:e-apfs (no Enhanced APFS / split user volume)')

base, donor = load(sys.argv[1]), load(sys.argv[2])
B = index(base['device-tree'], '', {})
D = index(donor['device-tree'], '', {})
next_ph = max(phandles(base['device-tree'], [])) + 1

for path, prop in PROPS:
    src = next((e for e in D[path] if isinstance(e, dict) and e.get('name') == prop), None)
    if src is None or path not in B:
        sys.exit(f'dt_add17: missing {path}:{prop} in donor or base')
    print(f'dt_add17: {set_prop(B[path], dict(src))} {path}:{prop}')

# /product watch-companion = 1 (iPhone only): on 17 it is kept because run.tool ships the SE 2 Watch stack
# (nanoregistryd included). The 18 port ships no nanoregistryd unless WATCH=1, and with watch-companion = 1 timed and
# locationd deadlock inside 18's NanoRegistry client (main thread in +[NRPairedDeviceRegistry sharedInstance] ->
# syncGrabRegistryWithReadBlock:, a worker spinning in _finishQueryWithStaringToken:), which hangs the locationd
# migrator (PORT_LOG 2026-12-09 "first boot"). --watch-off renames it, as the 17 port did on 2026-12-07.
RENAME = []
if '--watch-off' in sys.argv[4:]:
    RENAME.append(('/device-tree/product', 'watch-companion', 'watch-companion-off'))
RENAME += [# iPhone 7 GPS (BCM4773 on uart2): the iPad 7 Wi-Fi 17 userland has no GNSS stack, so locationd
          # asserts in -[CLGnssProviderAdapter beginService] (nil notifier) and crash-loops; passd and Setup hang on it.
          ('/device-tree/product', 'gps-capable', 'gps-capable-off'),
          ('/device-tree/arm-io/uart2/gps', 'compatible', 'compatible-off'),
          ('/device-tree/arm-io/uart2/gps', 'device_type', 'device_type-off')]
for path, old_name, new_name in RENAME:
    e = next((e for e in B.get(path, []) if isinstance(e, dict) and e.get('name') == old_name), None)
    if e is None:
        print(f'dt_add17: {path}:{old_name} not present, nothing to rename')
        continue
    e['name'] = new_name
    print(f'dt_add17: renamed {path}:{old_name} -> {new_name}')

for path in NODES:
    parent, leaf = path.rsplit('/', 1)
    if path in B:
        print(f'dt_add17: {path} already present, kept')
        continue
    node = json.loads(json.dumps(D[path]))
    for e in node:
        if isinstance(e, dict) and e.get('name') == 'AAPL,phandle':
            e['value'] = next_ph
            next_ph += 1
    if any(isinstance(e, list) for e in node):
        sys.exit(f'dt_add17: {path} has child nodes, not handled')
    B[parent].append(node)
    print(f'dt_add17: added node {path}')

json.dump(base, open(sys.argv[3], 'w'))
