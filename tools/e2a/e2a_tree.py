#!/usr/bin/env python3
"""e2a_tree.py <src root> <list> <out root> [--map SRC_PREFIX=DST_PREFIX ...]

Copy the files named in <list> (one root-relative path per line, '/'-prefixed or not) from <src root> (the mounted SE 2
17.7 root) to <out root>, translate every arm64e Mach-O with e2a.py (beside this script), then re-sign ad hoc, innermost
first: a bundle's main executable signs the bundle (.app/.appex/.bundle/.framework/.xpc whose Info.plist names it), any
other Mach-O is signed alone. Each keeps the identifier and entitlements of its original Apple signature.
--map rewrites destination prefixes, e.g. private/var/staged_system_apps/=Applications/ (system apps that iOS stages).
Symlinks are copied as links. Prints one line per failure and a summary; exits 1 if any Mach-O failed to translate.
"""
import os, plistlib, shutil, subprocess, sys, tempfile

here = os.path.dirname(os.path.abspath(__file__))
args = sys.argv[1:]
maps = []
while '--map' in args:
    i = args.index('--map'); a, b = args[i + 1].split('=', 1); maps.append((a, b)); del args[i:i + 2]
src, lst, out = args
BUNDLE_EXT = ('.app', '.appex', '.bundle', '.framework', '.xpc')


def dst_of(rel):
    for a, b in maps:
        if rel.startswith(a): return b + rel[len(a):]
    return rel


def is_arm64e(p):
    with open(p, 'rb') as f: h = f.read(12)
    return len(h) == 12 and h[:4] == b'\xcf\xfa\xed\xfe' and h[4:8] == b'\x0c\x00\x00\x01' and h[8] & 0xff == 2


rels = [l.strip().lstrip('/') for l in open(lst) if l.strip()]
machos = []                                   # (src path, dst path)
for rel in rels:
    s, d = os.path.join(src, rel), os.path.join(out, dst_of(rel))
    if os.path.islink(s):
        os.makedirs(os.path.dirname(d), exist_ok=True)
        if os.path.lexists(d): os.remove(d)
        os.symlink(os.readlink(s), d)
    elif os.path.isdir(s):
        os.makedirs(d, exist_ok=True)
    elif os.path.isfile(s):
        os.makedirs(os.path.dirname(d), exist_ok=True)
        shutil.copy2(s, d)
        if is_arm64e(s): machos.append((s, d))

bad = 0
for s, d in machos:
    r = subprocess.run([sys.executable, '-I', os.path.join(here, 'e2a.py'), s, d], capture_output=True, text=True)
    if r.returncode:
        bad += 1; print('e2a FAILED %s: %s' % (s[len(src):], (r.stderr or r.stdout).strip()))


def sign_target(d):
    # the bundle d is the main executable of, else d itself
    p = os.path.dirname(d)
    while p.startswith(out) and p != out:
        if p.endswith(BUNDLE_EXT):
            for ip in (os.path.join(p, 'Info.plist'), os.path.join(p, 'Contents', 'Info.plist')):
                if os.path.exists(ip):
                    try: exe = plistlib.load(open(ip, 'rb')).get('CFBundleExecutable')
                    except Exception: exe = None
                    if exe and os.path.join(os.path.dirname(ip) if ip.endswith('Contents/Info.plist') else p, exe) in (d, os.path.join(p, 'Contents', 'MacOS', exe)):
                        return p
            return d
        p = os.path.dirname(p)
    return d


tmp = tempfile.mkdtemp()
jobs = sorted(((sign_target(d), s) for s, d in machos), key=lambda j: -j[0].count('/'))
signed = 0
for i, (t, s) in enumerate(jobs):
    ident = subprocess.run(['codesign', '-dv', s], capture_output=True, text=True).stderr
    ident = next((l.split('=', 1)[1] for l in ident.splitlines() if l.startswith('Identifier=')), None)
    ents = os.path.join(tmp, '%d.plist' % i)
    with open(ents, 'wb') as f:
        subprocess.run(['codesign', '-d', '--entitlements', '-', '--xml', s], stdout=f, stderr=subprocess.DEVNULL)
    cmd = ['codesign', '-f', '-s', '-', '--generate-entitlement-der']
    if ident: cmd += ['-i', ident]
    if os.path.getsize(ents) > 0: cmd += ['--entitlements', ents]
    r = subprocess.run(cmd + [t], capture_output=True, text=True)
    if r.returncode: print('codesign FAILED %s: %s' % (t[len(out):], r.stderr.strip()))
    else: signed += 1
shutil.rmtree(tmp)
print('e2a_tree: %d paths, %d Mach-O translated (%d failed), %d signed' % (len(rels), len(machos) - bad, bad, signed))
sys.exit(1 if bad else 0)
