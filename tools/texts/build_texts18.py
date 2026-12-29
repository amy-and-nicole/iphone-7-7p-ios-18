#!/usr/bin/env python3
"""build_texts18.py <iPad 18.7.13 root> <SE 2 tables root> <iPhone tables already made> <out dir>

Makes the text tables (.loctable) that show raw names ("REACHABLE_KEYBOARD") on the iPhone. PORT_LOG 2026-12-29.
Needed only to rebuild artifacts/texts18; run.tool ships the result as patches (make_patches.py) and never runs this.

An iPhone looks a text up under "<lang>~iphone", then "<lang>". Two causes, fixed in this order:
 1. text only under "<lang>~ipad": copied to "<lang>", iPad -> iPhone.
 2. iPhone-only text the iPad's table lacks: added from the SE 2's table, all its languages.
A plain text that is only its own name ("CELLULAR_TITLE" = "CELLULAR_TITLE", an Apple placeholder) hides the real one. It
is not touched: that language also gets a complete "<lang>~iphone" table, which wins over the plain one.
Nothing that exists is changed or removed. <iPhone tables already made>: tables that replace the iPad's in the install
(Cellular.loctable from tools/loctable_iphone.py); they are the starting point where they exist.
"""
import collections, os, plistlib, re, sys
from concurrent.futures import ProcessPoolExecutor

R, SE, OV, OUT = sys.argv[1:5]
BASES = ('Applications', 'Library', 'System', 'private', 'usr')
RAW = re.compile(r'[A-Z][A-Z0-9]*(_[A-Z0-9%@]+)*')      # TITLE, SOME_TITLE_%@; not real words like "Caps Lock"

def load(p):
    with open(p, 'rb') as f: return plistlib.load(f)

def iphone(v):
    # plain replace, not \biPad\b: Chinese and Japanese put letters right next to the word
    if isinstance(v, str): return v.replace('iPadOS', 'iOS').replace('iPad', 'iPhone')
    if isinstance(v, dict): return {k: iphone(x) for k, x in v.items()}
    if isinstance(v, list): return [iphone(x) for x in v]
    return v

def langs(t): return sorted({k.split('~')[0] for k, v in t.items() if isinstance(v, dict) and k != 'LocProvenance'})
def view(t, l): return {**(t.get(l) or {}), **(t.get(l + '~iphone') or {})}      # what an iPhone finds

def fix(t, s):
    """t: our table (changed in place), s: the SE 2's or None -> (cause 1, cause 2, placeholders) as {lang: names}"""
    c1, c2, ph = collections.defaultdict(list), collections.defaultdict(list), collections.defaultdict(list)
    for l in langs(t):
        pad = t.get(l + '~ipad')
        if not isinstance(pad, dict): continue
        have = view(t, l)
        add = {k: iphone(v) for k, v in pad.items() if k not in have}
        if add: t[l] = {**(t.get(l) or {}), **add}; c1[l] = list(add)
    for l in langs(s) if s else ():
        have = view(t, l)
        add = {k: v for k, v in view(s, l).items() if k not in have}
        if add: t[l] = {**(t.get(l) or {}), **add}; c2[l] = list(add)
    for l in langs(t):
        have, pad, se = view(t, l), t.get(l + '~ipad') or {}, view(s, l) if s else {}
        real = {}
        for k, v in have.items():
            if v != k or not RAW.fullmatch(k): continue
            for w in (iphone(pad.get(k)), se.get(k)):
                if w not in (None, k): real[k] = w; break      # LTE, 4G: the SE 2 has the same, so they stay
        if real: t[l + '~iphone'] = {**have, **real}; ph[l] = list(real)
    return c1, c2, ph

def one(r):
    p = f'{OV}/{r}' if os.path.isfile(f'{OV}/{r}') else f'{R}/{r}'
    t, old = load(p), load(p)
    s = load(f'{SE}/{r}') if os.path.isfile(f'{SE}/{r}') else None
    c1, c2, ph = fix(t, s)
    if c1 or c2 or ph:
        for k, v in old.items():
            assert (all(t[k][x] == y for x, y in v.items()) if isinstance(v, dict) else t[k] == v), (r, k)
        q = f'{OUT}/{r}'; os.makedirs(os.path.dirname(q), exist_ok=True)
        with open(q, 'wb') as f: plistlib.dump(t, f, fmt=plistlib.FMT_BINARY, sort_keys=False)
        os.chmod(q, 0o644)
    n = lambda c: sum(map(len, c.values()))
    return r, n(c1), n(c2), n(ph), sorted(c2.get('en', []))

if __name__ == '__main__':
    assert not os.path.exists(OUT), f'{OUT} exists'
    L = sorted(os.path.relpath(os.path.join(d, f), R) for b in BASES for d, _, fs in os.walk(f'{R}/{b}') for f in fs if f.endswith('.loctable'))
    with ProcessPoolExecutor(6) as e: X = list(e.map(one, L, chunksize=20))
    for r, a, b, c, en in X:
        if a or b or c: print(f'{a:6} iPad-only  {b:5} from the SE 2  {c:4} placeholders  {r}' + (f'\n        English from the SE 2: {" ".join(en)}' if en else ''))
    print(len(L), 'tables scanned,', sum(1 for x in X if x[1] or x[2] or x[3]), 'changed')
