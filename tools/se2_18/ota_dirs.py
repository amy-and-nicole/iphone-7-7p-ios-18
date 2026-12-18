#!/usr/bin/env python3
"""ota_dirs.py <lsbom -p fM listing> <pattern> <extract dir> [<root dir>]: recreate the OTA's empty folders.

`ipsw ota extract` writes files only, so empty folders are lost. Those matter: iOS 18 bundles keep their strings in
.loctable files and mark each language with an empty <lang>.lproj folder; CFBundle takes a bundle's languages from those
folders, so without them the SE 2 Phone app showed raw keys (CONTACTS_TITLE) instead of text.
Creates every folder of the post.bom listing that matches <pattern> under <extract dir>; with <root dir>, also creates
there each such folder whose parent folder already exists in <root dir> (the folders of the files copied from the list).
"""
import os, re, sys
bom, pat, xdir = sys.argv[1], re.compile(sys.argv[2]), sys.argv[3]
root = sys.argv[4] if len(sys.argv) > 4 else None
dirs = []
for line in open(bom, encoding='utf-8', errors='surrogateescape'):
    p, _, mode = line.rstrip('\n').partition('\t')
    if not mode.startswith('d'):
        continue
    p = p[2:] if p.startswith('./') else p
    if p and pat.search(p):
        dirs.append(p)
dirs.sort()
nx = nr = 0
for p in dirs:
    t = os.path.join(xdir, p)
    if not os.path.isdir(t):
        os.makedirs(t, exist_ok=True); nx += 1
    if root and os.path.isdir(os.path.join(root, os.path.dirname(p))) and not os.path.isdir(os.path.join(root, p)):
        os.makedirs(os.path.join(root, p), exist_ok=True); nr += 1
print(f'{len(dirs)} folders in the pattern; created {nx} in the extract' + (f', {nr} in the root copy' if root else ''))
