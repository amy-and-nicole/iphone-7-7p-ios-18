#!/usr/bin/env python3
"""make_patches.py <iPad 18.7.13 root> <out dir of build_texts18.py> <artifacts/texts18> <bsdiff>
One bsdiff patch per changed table, on the iPad's own file, plus files.tsv: sha256 of the iPad's file, sha256 of the
finished one, patch name, path. Every patch is applied again with the Mac's bspatch and compared."""
import hashlib, os, subprocess, sys, tempfile
R, O, A, B = sys.argv[1:5]
sha = lambda p: hashlib.sha256(open(p, 'rb').read()).hexdigest()
assert not os.path.exists(A), f'{A} exists'
os.makedirs(A); rows = []
with tempfile.TemporaryDirectory() as t:
    for q in sorted(os.path.relpath(os.path.join(d, f), O) for d, _, fs in os.walk(O) for f in fs if f.endswith('.loctable')):
        assert ' ' not in q and '\t' not in q, q
        n = hashlib.sha1(q.encode()).hexdigest()[:10] + '.bsd'
        subprocess.run([B, f'{R}/{q}', f'{O}/{q}', f'{A}/{n}'], check=True)
        subprocess.run(['/usr/bin/bspatch', f'{R}/{q}', t + '/x', f'{A}/{n}'], check=True)
        assert sha(t + '/x') == sha(f'{O}/{q}'), q
        rows.append((sha(f'{R}/{q}'), sha(f'{O}/{q}'), n, q)); print(f'{os.path.getsize(f"{A}/{n}"):8} {q}')
with open(A + '/files.tsv', 'w') as f: f.writelines('\t'.join(r) + '\n' for r in rows)
print(len(rows), 'patches')
