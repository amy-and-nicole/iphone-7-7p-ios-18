#!/usr/bin/env python3
"""a10dispatch_patch.py <macho>: rename the dispatchThreads:threadsPerThreadgroup: selector string in place to
dispatchThreadz:threadsPerThreadgroup: (implemented by /usr/lib/a10dispatch.dylib) and add the weak load of it."""
import sys, subprocess, os
p = sys.argv[1]; b = bytearray(open(p, 'rb').read())
old, new = b'\0dispatchThreads:threadsPerThreadgroup:\0', b'\0dispatchThreadz:threadsPerThreadgroup:\0'
n = b.count(old)
if n == 0 and new in b: print('a10dispatch_patch: selector already renamed')
else:
    i = b.index(old)
    if n > 1:   # cache-extracted images can carry a second copy outside any section (LINKEDIT): use the __objc_methname one
        sec = None
        for l in subprocess.run(['otool', '-l', p], capture_output=True, text=True).stdout.split('sectname ')[1:]:
            f = l.split()
            if f[0] == '__objc_methname':
                kv = dict(zip(f[1::2], f[2::2])); sec = (int(kv['offset']), int(kv['size'], 16)); break
        assert sec, f'{n} copies of the selector string and no __objc_methname'
        hits = [j for j in range(len(b)) if b.startswith(old, j) and sec[0] <= j + 1 < sec[0] + sec[1]]
        assert len(hits) == 1, f'{len(hits)} copies of the selector string in __objc_methname'
        i = hits[0]
    b[i:i + len(old)] = new; open(p, 'wb').write(b); print('a10dispatch_patch: selector renamed')
r = subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../locspoof/add_weak_dylib.py'),
                    p, p, '/usr/lib/a10dispatch.dylib'], capture_output=True, text=True)
print((r.stdout or r.stderr).strip())
if r.returncode != 0: sys.exit('a10dispatch_patch: adding the weak load failed')
