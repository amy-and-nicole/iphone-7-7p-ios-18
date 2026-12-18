#!/usr/bin/env python3
"""loctable_iphone.py <in.loctable> [out.loctable]: give an iPad-only .loctable plain locale tables, in place by default.

Some iPadOS .loctable files hold only device-suffixed locales ("en~ipad", "pt_BR~ipad", ...). The iPad picks those, but
the iPhone running this userland looks up "en~iphone" and then "en", finds neither, and shows the raw keys (e.g. the
Settings cellular pane: SettingsCellularUI.framework/Cellular.loctable -> "MOBILE_DATA_SETTINGS").

For every "<loc>~ipad" table without a plain "<loc>" table, this adds "<loc>" = a copy with "iPad" -> "iPhone" in the
values. Existing plain or "~iphone" tables are left alone. Idempotent; prints how many locales it added.

Keys only the iPhone uses are missing from the iPad tables altogether; ALIASES fills those from a key with the same
text (Cellular.loctable: CURRENT_CALL_PERIOD, "Current Period" under Call Time, = CURRENT_DATA_PERIOD).
"""
import plistlib, sys

src = sys.argv[1]; dst = sys.argv[2] if len(sys.argv) > 2 else src
with open(src, 'rb') as f:
    d = plistlib.load(f)

def iphone(v):
    if isinstance(v, str): return v.replace('iPad', 'iPhone')
    if isinstance(v, dict): return {k: iphone(x) for k, x in v.items()}
    if isinstance(v, list): return [iphone(x) for x in v]
    return v

ALIASES = {'CURRENT_CALL_PERIOD': 'CURRENT_DATA_PERIOD'}   # missing key -> key with the same text

added = 0
for k in [k for k in d if k.endswith('~ipad')]:
    base = k[:-len('~ipad')]
    if base not in d and isinstance(d[k], dict):
        d[base] = iphone(d[k]); added += 1
aliased = 0
for loc, t in d.items():
    if not isinstance(t, dict): continue
    for k, src_k in ALIASES.items():
        if k not in t and src_k in t: t[k] = t[src_k]; aliased += 1
if added or aliased:
    with open(dst, 'wb') as f:
        plistlib.dump(d, f, fmt=plistlib.FMT_BINARY)
print(f'{src}: added {added} plain locale tables, {aliased} aliased keys')
