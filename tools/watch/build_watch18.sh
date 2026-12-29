#!/bin/zsh
# build_watch18.sh <SE 2 18.6.2 files> <cache image dir> <out dir>: the Apple Watch companion stack from the SE 2's 18.6.2,
# staged as a root tree in <out> (PORT_LOG 2026-12-10 "Watch from the SE 2's 18"). Same steps as the 17 port's build_watch.sh:
#  <SE 2 18.6.2 files>: the watch file set fetched by HTTP range from the 18.6.2 IPSW (ipsw extract --remote --files
#     --ranged, pattern = the bundle roots of the 17 port's watch_files.txt), i.e. dev/se2_18.6.2/watch_files/22G100__iPhone12,8.
#  <cache image dir>: Tools/cache_xplant.sh outputs (<dir>/<name>) for the bundle executables / frameworks that exist
#     only in the SE 2 18.6.2 dyld cache (dev/se2_18.6.2/watch_cache_images.txt); missing ones are skipped and listed.
#  1. e2a_tree.py: every file, arm64e -> arm64, re-signed; Bridge.app staged_system_apps -> Applications.
#  2. cache images dropped into their bundles, each bundle signed.
#  3. Paramecium/PrideWeave faces: dispatchThreads -> a10dispatch (tools/a10dispatch).
#  4. NTKFaceSnapshotService + nanotimekitcompaniond load /usr/lib/xpcmach.dylib (tools/xpcmach).
#  5. Bridge.app: SBAppTags (watch-companion) removed.
#  6. usr/share/launchreg/watch: the 18 job plists (labels from launchreg_watch18.cmd) with Disabled removed, plus the 17
#     NTKFaceSnapshotService and wcd plists (tools/watch/launchd).
set -e
here=${0:A:h}
tools=${here:h}
[[ "$(uname -s)" != Darwin ]] && path=("$tools/linux" $path)
src=${1:A} cimg=${2:A} out=${3:A}
[[ -d "$src/System" && -d "$cimg" && -n "$out" ]] || { echo "usage: build_watch18.sh <SE 2 18.6.2 files> <cache image dir> <out>"; exit 2 }
rm -rf "$out"; mkdir -p "$out"
tmp=$(mktemp -d); trap "rm -rf '$tmp'" EXIT

sign_bundle() {
	local b=$1 id
	id=$(plutil -extract CFBundleIdentifier raw "$b/Info.plist" 2> /dev/null) || id=com.apple.${${b:t}:r}
	if [[ -n "$2" ]]; then codesign -f -s - -i "$id" --entitlements "$2" --generate-entitlement-der "$b" 2> /dev/null
	else codesign -f -s - -i "$id" "$b" 2> /dev/null; fi
	codesign -v "$b" 2> /dev/null || { echo "codesign of $b failed"; exit 1 }
}
ents_of() { codesign -d --entitlements - --xml "$1" 2> /dev/null > "$2" }

# 1
(cd "$src" && find . \( -type f -o -type l \) | sed 's#^\./##') > "$tmp/files.txt"
python3 -I "$tools/e2a/e2a_tree.py" "$src" "$tmp/files.txt" "$out" --map private/var/staged_system_apps/=Applications/ \
	> "$tmp/e2a_tree.log" || { cat "$tmp/e2a_tree.log"; echo 'e2a_tree failed'; exit 1 }
tail -1 "$tmp/e2a_tree.log"

# 2
local n=0 img
for img in ${(f)"$(<$here/watch_cache_images18.txt)"}; do
	[[ $img == \#* || -z $img ]] && continue
	if [[ ! -s "$cimg/${img:t}" ]]; then echo "cache image missing (skipped): $img"; continue; fi
	[[ -d "$out/${img:h}" ]] || { echo "no bundle folder for $img"; exit 1 }
	cp "$cimg/${img:t}" "$out/$img"; chmod 755 "$out/$img"
	sign_bundle "$out/${img:h}"; n=$((n+1))
done
echo "cache images: $n"

# 2b. iOS 18's ActivitySharingClient (iPad build) is a 14-symbol stub; ActivitySharingServices needs 155 symbols of the
# iPhone one (activitysharingd: symbol not found). The SE 2's copy (cache image, $cimg/ActivitySharingClient) goes next to
# the stub as ASClientSE18 with its own install name, and the two binaries that link the framework are pointed at it.
local asc=System/Library/PrivateFrameworks/ActivitySharingClient.framework
if [[ -s "$cimg/ActivitySharingClient" ]]; then
	mkdir -p "$out/$asc"
	cp "$cimg/ActivitySharingClient" "$out/$asc/ASClientSE18"; chmod 755 "$out/$asc/ASClientSE18"
	python3 -I "$tools/watch/dylib_rename.py" "$out/$asc/ASClientSE18" /$asc/ActivitySharingClient /$asc/ASClientSE18 > /dev/null
	codesign -f -s - -i com.apple.ActivitySharingClient "$out/$asc/ASClientSE18" 2> /dev/null
	for af in System/Library/PrivateFrameworks/ActivitySharingServices.framework/ActivitySharingServices \
		System/Library/Fitness/Plugins/ActivitySharingAwardsPlugin.bundle/ActivitySharingAwardsPlugin; do
		[[ -s "$out/$af" ]] || continue
		python3 -I "$tools/watch/dylib_rename.py" "$out/$af" /$asc/ActivitySharingClient /$asc/ASClientSE18
		sign_bundle "$out/${af:h}"
	done
	echo "ActivitySharingClient: SE 2 copy as $asc/ASClientSE18"
else
	echo "ActivitySharingClient: no SE 2 copy in $cimg (activitysharingd will fail to load)"
fi

# 3
local fb=System/Library/NanoTimeKit/FaceBundles f
for f in NTKParameciumFaceBundleCompanion NTKPrideWeaveFaceBundleCompanion; do
	# the cache extracts have ~40 bytes of header room; the weak load needs 56 and the re-added LC_CODE_SIGNATURE 16
	codesign --remove-signature "$out/$fb/$f.bundle/$f" 2> /dev/null
	python3 -I "$here/lc_room.py" "$out/$fb/$f.bundle/$f" "$out/$fb/$f.bundle/$f" 80 > /dev/null 2>&1 || true
	python3 -I "$tools/a10dispatch/a10dispatch_patch.py" "$out/$fb/$f.bundle/$f" > /dev/null || { echo "a10dispatch patch of $f failed"; exit 1 }
	otool -L "$out/$fb/$f.bundle/$f" | grep -q /usr/lib/a10dispatch.dylib || { echo "a10dispatch: no load command in $f"; exit 1 }
	sign_bundle "$out/$fb/$f.bundle"
done

# 4 (skipped with a warning if a binary still has no header room for the load command)
local ntk=System/Library/PrivateFrameworks/NanoTimeKit.framework
local svc=$ntk/XPCServices/NTKFaceSnapshotService.xpc
cp "$out/$svc/NTKFaceSnapshotService" "$tmp/svc.bin"; cp "$out/$ntk/nanotimekitcompaniond" "$tmp/ntkd.bin"
# 18's NTKFaceSnapshotService has no header room for the 48-byte load command: drop its signature and two load commands
# dyld doesn't need (Tools/lc_room.py) first; codesign adds the signature back.
codesign --remove-signature "$tmp/svc.bin" 2> /dev/null
python3 -I "$here/lc_room.py" "$tmp/svc.bin" "$tmp/svc.bin" 64 > /dev/null 2>&1 || true
if python3 -I "$tools/locspoof/add_weak_dylib.py" "$tmp/svc.bin" "$tmp/svc.bin" /usr/lib/xpcmach.dylib > /dev/null 2>&1 &&
   python3 -I "$tools/locspoof/add_weak_dylib.py" "$tmp/ntkd.bin" "$tmp/ntkd.bin" /usr/lib/xpcmach.dylib > /dev/null 2>&1
then
	ents_of "$out/$svc" "$tmp/svc.plist"
	cp "$tmp/svc.bin" "$out/$svc/NTKFaceSnapshotService"
	sign_bundle "$out/$svc" "$tmp/svc.plist"
	ents_of "$out/$ntk/nanotimekitcompaniond" "$tmp/ntkd.plist"
	plutil -convert xml1 "$tmp/ntkd.plist"
	PlistBuddy -c 'Add :com.apple.security.exception.mach-lookup.global-name: string com.apple.NTKFaceSnapshotService' "$tmp/ntkd.plist"
	cp "$tmp/ntkd.bin" "$out/$ntk/nanotimekitcompaniond"
	codesign -f -s - -i com.apple.nanotimekitcompaniond --entitlements "$tmp/ntkd.plist" --generate-entitlement-der "$out/$ntk/nanotimekitcompaniond" 2> /dev/null
	codesign -v "$out/$ntk/nanotimekitcompaniond" || { echo 'codesign of nanotimekitcompaniond failed'; exit 1 }
else
	echo "WARNING: xpcmach load command doesn't fit (no header room): face gallery thumbnails won't work"
fi

# 5
ents_of "$out/Applications/Bridge.app" "$tmp/bridge.plist"
PlistBuddy -c 'Delete :SBAppTags' "$out/Applications/Bridge.app/Info.plist" 2> /dev/null || true
sign_bundle "$out/Applications/Bridge.app" "$tmp/bridge.plist"

# 6
mkdir -p "$out/usr/share/launchreg/watch"
python3 -I - "$src" "$out/usr/share/launchreg/watch" "$here/launchreg_watch18.cmd" "$here/launchd" <<'EOF'
import sys, os, glob, plistlib, shutil
src, dst, cmd, l17 = sys.argv[1:]
want = [os.path.basename(l.split()[1])[:-6] for l in open(cmd) if l.strip() and not l.startswith('#')]
found = {}
for p in glob.glob(src + '/System/Library/*LaunchDaemons*/*.plist'):
    d = plistlib.load(open(p, 'rb'))
    if isinstance(d, dict) and 'Label' in d: found[d['Label']] = d
for lbl in want:
    if lbl in found:
        d = found[lbl]; d.pop('Disabled', None)
        plistlib.dump(d, open(f'{dst}/{lbl}.plist', 'wb'), fmt=plistlib.FMT_XML)
    elif os.path.exists(f'{l17}/{lbl}.plist'):
        shutil.copy(f'{l17}/{lbl}.plist', f'{dst}/{lbl}.plist')
    else:
        sys.exit(f'no plist for {lbl}')
print(f'job plists: {len(want)}')
EOF
chmod 644 "$out"/usr/share/launchreg/watch/*.plist
touch "$out/.complete"
echo "build_watch18: done"
