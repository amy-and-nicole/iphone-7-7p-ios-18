#!/usr/bin/env python3
# ice_carrier_files.py <15.8.8 Carrier Bundles/iPhone> <stage root> [<18 Carrier Bundles/iPhone>]
#
# Intel iPhone 7 / 7 Plus (D101/D111) modem files for iOS 18 (PORT_LOG 2026-12-11). The ICE16 modem only does LTE with
# the iPhone 7 carrier PRI and the global GRI that 15.8.8 pushes; 18's carrier bundles (the SE 2's) have no D101
# section, so 18 pushes neither and the phone stays on 3G. bbspoof feeds CommCenter these instead:
#   usr/share/bbspoof/pri/<bundle>/   for every 15.8.8 bundle with an overrides_D101_D111 PRI (Default.bundle too: 15
#                                     uses its PRI for carriers without one): Info.plist, the .der.pri,
#                                     signatures/overrides_D101_D111.plist, and "pri" = "<file>\n<version>\n"
#   usr/share/bbspoof/gri             "<file>\n<version>\n" from 15.8.8 Default.bundle overrides_D101_D111 (GRIFileName)
#   System/Library/Carrier Bundles/iPhone/Default.bundle/<gri file>   copied in, and its <file>1/2/3 signatures merged
#                                     into that bundle's signatures/common.plist (a signature store: the existing
#                                     entries are untouched)
# The stage must already hold the 18 Carrier Bundles/iPhone copy (build_cell_overlay copies it first).
import os, plistlib, shutil, sys

MODEL = 'overrides_D101_D111'


def load(p):
    with open(p, 'rb') as f:
        return plistlib.load(f)


def main():
    src, stage = sys.argv[1], sys.argv[2]
    ref18 = sys.argv[3] if len(sys.argv) > 3 else None
    pri_root = os.path.join(stage, 'usr/share/bbspoof/pri')
    os.makedirs(pri_root, exist_ok=True)

    n_pri, names = 0, []
    for name in sorted(os.listdir(src)):
        b = os.path.join(src, name)
        if not name.endswith('.bundle') or os.path.islink(b) or not os.path.isdir(b):
            continue
        ov = os.path.join(b, MODEL + '.plist')
        if not os.path.isfile(ov):
            continue
        d = load(ov)
        fn, ver = d.get('DerPriFileName'), d.get('DerPriFileVersion')
        sig = os.path.join(b, 'signatures', MODEL + '.plist')
        if not fn or not ver or not os.path.isfile(os.path.join(b, fn)) or not os.path.isfile(sig):
            continue
        out = os.path.join(pri_root, name)
        os.makedirs(os.path.join(out, 'signatures'), exist_ok=True)
        if os.path.isfile(os.path.join(b, 'Info.plist')):
            shutil.copyfile(os.path.join(b, 'Info.plist'), os.path.join(out, 'Info.plist'))
        shutil.copyfile(os.path.join(b, fn), os.path.join(out, fn))
        shutil.copyfile(sig, os.path.join(out, 'signatures', MODEL + '.plist'))
        with open(os.path.join(out, 'pri'), 'w') as f:
            f.write(f'{fn}\n{ver}\n')
        n_pri += 1
        names.append(name)

    # GRI from Default.bundle
    dsrc = os.path.join(src, 'Default.bundle')
    d = load(os.path.join(dsrc, MODEL + '.plist'))
    gri, gver = d.get('GRIFileName'), d.get('GRIVersion')
    if not gri or not gver:
        sys.exit('15.8.8 Default.bundle has no GRIFileName for ' + MODEL)
    dst = os.path.join(stage, 'System/Library/Carrier Bundles/iPhone/Default.bundle')
    if not os.path.isdir(dst):
        sys.exit('stage has no Default.bundle (copy the 18 carrier bundles first)')
    shutil.copyfile(os.path.join(dsrc, gri), os.path.join(dst, gri))
    c15 = load(os.path.join(dsrc, 'signatures/common.plist'))
    sigs = {k: v for k, v in c15.items() if k in (gri + '1', gri + '2', gri + '3')}
    if gri + '2' not in sigs:
        sys.exit(f'15.8.8 Default.bundle has no {gri}2 signature (the ICE16 takes the version 2 / RSA one)')
    cp = os.path.join(dst, 'signatures/common.plist')
    c18 = load(cp)
    c18.update(sigs)
    st = os.stat(cp)
    with open(cp, 'wb') as f:
        plistlib.dump(c18, f, fmt=plistlib.FMT_BINARY)
    os.chmod(cp, st.st_mode & 0o7777)
    with open(os.path.join(stage, 'usr/share/bbspoof/gri'), 'w') as f:
        f.write(f'{gri}\n{gver}\n')

    msg = f'{n_pri} PRI bundles, GRI {gri} {gver}'
    if ref18:   # how many 18 bundles (by folder name, which is what bbspoof matches) got one
        have = set(names)
        b18 = [n for n in os.listdir(ref18) if n.endswith('.bundle') and not os.path.islink(os.path.join(ref18, n))]
        msg += f', {sum(n in have for n in b18)} of {len(b18)} 18 bundles matched'
    print(msg)


if __name__ == '__main__':
    main()
