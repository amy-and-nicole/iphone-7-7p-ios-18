#!/usr/bin/env python3 -I
# dt_add18.py <iphone.json> <ipad18.json> <out.json>
# Second device-tree step, run after dt_add17.py: copies the iOS 18 additions from the iPad 7 18.7.12 (J171, 22H390)
# tree into the iPhone 7 tree (iPhone 15.8.8 tree + the 17 additions), by node path. The list is exactly the iPad 7
# 17.7 -> 18.7.12 diff (dev/dt/diff_j171_17.7_to_18.7.12.txt), minus identity and build-stamp values:
#   /chosen    darwinos-security-environment, repair-environment, repair-history, sidp-rom-manifest-hash,
#              unrestricted-subsystem-root (read by the 18 kernel; iBoot leaves them as the tree has them)
#   /defaults  serial-device: a PHANDLE (u32). XNU 18 reads it at early boot and stalls before its console when it
#              names the wrong node (iPad Pro 2 port, PORT_LOG 2026-12-03 "serial-device is a phandle"). The iPad's 60 is
#              its /arm-io/uart0; the value written here is the iPhone tree's own /arm-io/uart0 phandle (0x3d on D101).
#   /product   has-virtualization, exclaves-enabled, has-exclaves; /product/audio supports-auto-mic-mode
#   /          device-tree-tag (18's EmbeddedDeviceTrees tag, as dt_add17 does for 17)
#   nodes      /osenvironments: embedded-, macos-, trusted-darwinos-environment, repair-environment (with their set-*
#              children) and recovery-environment/image4-allow-magazine-updates. New nodes get fresh AAPL,phandle values.
# Left out on purpose: mobiledevice-min-ver (the iPad Pro 2 port keeps 17's), the time-stamp, the ephemeral recovery
# volume size, and every phandle renumbering (only a side effect of the new nodes in the iPad tree).
import json, re, sys

PROPS = [
    ('/device-tree', 'device-tree-tag'),
    ('/device-tree/chosen', 'darwinos-security-environment'),
    ('/device-tree/chosen', 'repair-environment'),
    ('/device-tree/chosen', 'repair-history'),
    ('/device-tree/chosen', 'sidp-rom-manifest-hash'),
    ('/device-tree/chosen', 'unrestricted-subsystem-root'),
    ('/device-tree/product', 'has-virtualization'),
    ('/device-tree/product', 'exclaves-enabled'),
    ('/device-tree/product', 'has-exclaves'),
    ('/device-tree/product/audio', 'supports-auto-mic-mode'),
]
# property -> it holds a phandle: the target node is looked up by path in the donor, and the base's node at the same
# path gives the value
PHANDLE_PROPS = [('/device-tree/defaults', 'serial-device')]
NODES = [
    '/device-tree/osenvironments/embedded-darwinos-environment',
    '/device-tree/osenvironments/macos-darwinos-environment',
    '/device-tree/osenvironments/trusted-darwinos-environment',
    '/device-tree/osenvironments/repair-environment',
    '/device-tree/osenvironments/recovery-environment/image4-allow-magazine-updates',
]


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


def prop(node, name):
    return next((e for e in node if isinstance(e, dict) and e.get('name') == name), None)


def phandles(node, acc):
    for e in node:
        if isinstance(e, dict) and e.get('name') == 'AAPL,phandle':
            acc.append(e['value'])
        elif isinstance(e, list):
            phandles(e, acc)
    return acc


def set_prop(node, p):
    for i, e in enumerate(node):
        if isinstance(e, dict) and e.get('name') == p['name']:
            node[i] = p
            return 'replaced'
    pos = next((i for i, e in enumerate(node) if isinstance(e, list)), len(node))
    node.insert(pos, p)
    return 'added'


def renumber(node, counter):
    for e in node:
        if isinstance(e, dict) and e.get('name') == 'AAPL,phandle':
            e['value'] = counter[0]
            counter[0] += 1
        elif isinstance(e, list):
            renumber(e, counter)


base, donor = load(sys.argv[1]), load(sys.argv[2])
B = index(base['device-tree'], '', {})
D = index(donor['device-tree'], '', {})
counter = [max(phandles(base['device-tree'], [])) + 1]

for path, name in PROPS:
    src = prop(D.get(path, []), name)
    if src is None or path not in B:
        sys.exit(f'dt_add18: missing {path}:{name} in donor or base')
    print(f'dt_add18: {set_prop(B[path], dict(src))} {path}:{name}')

for path, name in PHANDLE_PROPS:
    src = prop(D.get(path, []), name)
    if src is None or path not in B:
        sys.exit(f'dt_add18: missing {path}:{name} in donor or base')
    target = next((p for p, n in D.items() if (prop(n, 'AAPL,phandle') or {}).get('value') == src['value']), None)
    if target is None or target not in B or prop(B[target], 'AAPL,phandle') is None:
        sys.exit(f'dt_add18: {path}:{name} = {src["value"]} -> {target}: no such node in the base tree')
    new = dict(src)
    new['value'] = prop(B[target], 'AAPL,phandle')['value']
    print(f'dt_add18: {set_prop(B[path], new)} {path}:{name} = {new["value"]:#x} ({target}; donor {src["value"]:#x})')

for path in NODES:
    parent = path.rsplit('/', 1)[0]
    if path in B:
        print(f'dt_add18: {path} already present, kept')
        continue
    if parent not in B:
        sys.exit(f'dt_add18: no parent {parent} in the base tree')
    node = json.loads(json.dumps(D[path]))
    renumber(node, counter)
    B[parent].append(node)
    index(node, parent, B)
    print(f'dt_add18: added node {path}')

json.dump(base, open(sys.argv[3], 'w'))
