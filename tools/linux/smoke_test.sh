#!/usr/bin/env zsh
# Smoke tests for the Linux port of ios18iphone7.
# Non-destructive: needs no connected device and downloads nothing.
set -uo pipefail

here="${0:A:h}"
root="${here:h:h}"
cd "$root" || exit 1

PASS=0
FAIL=0

ok()   { printf '  [PASS] %s\n' "$1"; PASS=$((PASS + 1)); }
fail() { printf '  [FAIL] %s\n' "$1"; FAIL=$((FAIL + 1)); }
check() {
	local desc="$1"
	shift
	if "$@" > /dev/null 2>&1; then ok "$desc"; else fail "$desc"; fi
}

echo "=== 1. Zsh syntax checks ==="
for s in run.tool tools/build_lzvn.sh tools/build_custom_sep.sh tools/rd17/build_rd17.sh tools/e2a/e2a_app.sh tools/watch/build_watch18.sh tools/linux/smoke_test.sh; do
	check "zsh -n $s" zsh -n "$s"
done

echo "=== 2. Python shim compile checks ==="
for p in tools/linux/plutil tools/linux/lsbom tools/linux/codesign tools/linux/devicetree-parse tools/linux/devicetree-repack; do
	check "py_compile $p" python3 -m py_compile "$p"
done

echo "=== 3. Native Linux binaries in artifacts/tools/linux ==="
for b in apfs-fuse apfsutil iBootpatch2 ldid lzvn openra1n pongoterm; do
	if [[ -x "artifacts/tools/linux/$b" ]] && file -b "artifacts/tools/linux/$b" | grep -q 'ELF.*x86-64'; then
		ok "artifacts/tools/linux/$b (ELF x86-64)"
	else
		fail "artifacts/tools/linux/$b (missing or not ELF x86-64)"
	fi
done

echo "=== 3b. Original macOS binaries preserved in artifacts/tools/mac ==="
for b in devicetree-parse devicetree-repack iBootpatch2 lzvn openra1n pongoterm; do
	if [[ -x "artifacts/tools/mac/$b" ]] && file -b "artifacts/tools/mac/$b" | grep -q 'Mach-O'; then
		ok "artifacts/tools/mac/$b (Mach-O)"
	else
		fail "artifacts/tools/mac/$b (missing or not Mach-O)"
	fi
done

echo "=== 4. Required host CLI tools ==="
for t in zsh python3 curl unzip tar ssh scp sshpass irecovery iproxy gaster img4 pzb PlistBuddy dmg2img hfsplus mkfs.hfsplus fusermount3 xxd sha256sum openssl df; do
	check "command -v $t" command -v "$t"
done

echo "=== 5. lzvn encode/decode round-trip ==="
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
if ./artifacts/tools/linux/lzvn -e run.tool "$work/t.lzvn" > /dev/null 2>&1 \
	&& ./artifacts/tools/linux/lzvn -d "$work/t.lzvn" "$work/t.out" > /dev/null 2>&1 \
	&& cmp -s run.tool "$work/t.out"; then
	ok "lzvn round-trip on run.tool"
else
	fail "lzvn round-trip on run.tool"
fi

echo "=== 6. devicetree-parse / devicetree-repack round-trip ==="
if python3 - "$work" <<'PY'
import os, struct, subprocess, sys
td = sys.argv[1]
def make_prop(name, val):
    nb = name.encode('ascii').ljust(32, b'\x00')
    pad = (4 - (len(val) & 3)) & 3
    return nb + struct.pack('<I', len(val)) + val + b'\x00' * pad
child = struct.pack('<II', 2, 0) + make_prop('name', b'uart0\x00') + make_prop('AAPL,phandle', struct.pack('<I', 0x3d))
root = struct.pack('<II', 3, 1) + make_prop('name', b'device-tree\x00') + make_prop('AAPL,phandle', struct.pack('<I', 1)) + make_prop('raw-data', b'\xde\xad\xbe\xef\x01\x02') + child
dt_in, dt_json, dt_out = os.path.join(td, 'dt.bin'), os.path.join(td, 'dt.json'), os.path.join(td, 'dt2.bin')
open(dt_in, 'wb').write(root)
r = subprocess.run(['./tools/linux/devicetree-parse', dt_in], capture_output=True, text=True, check=True)
open(dt_json, 'w').write(r.stdout)
subprocess.run(['./tools/linux/devicetree-repack', dt_json, dt_out], check=True)
assert open(dt_in, 'rb').read() == open(dt_out, 'rb').read()
PY
then
	ok "devicetree round-trip (byte-identical)"
else
	fail "devicetree round-trip"
fi

echo "=== 7. plutil shim ==="
plist_src="tools/watch/launchd/com.apple.wcd.plist"
plist_bin="$work/wcd.bin.plist"
if ./tools/linux/plutil -convert binary1 -o "$plist_bin" "$plist_src" \
	&& [[ "$(./tools/linux/plutil -extract Label raw "$plist_bin")" == "com.apple.wcd" ]] \
	&& ./tools/linux/plutil -replace Label -json '"com.apple.smoke"' "$plist_bin" \
	&& [[ "$(./tools/linux/plutil -extract Label raw "$plist_bin")" == "com.apple.smoke" ]] \
	&& ./tools/linux/plutil -p "$plist_bin" > /dev/null; then
	ok "plutil (-convert, -extract, -replace, -p)"
else
	fail "plutil (-convert, -extract, -replace, -p)"
fi

echo "=== 8. codesign shim (read-only checks on fairplayd.H2) ==="
fp="artifacts/fairplayd.H2.se2_18.7.8_a10"
if [[ -f "$fp" ]]; then
	out_dv="$(./tools/linux/codesign -dvvv "$fp" 2>&1)"
	if [[ "$out_dv" == *"Identifier=com.apple.fairplayd.H2"* && "$out_dv" == *"CDHash="* ]] \
		&& ./tools/linux/codesign -d --entitlements :- "$fp" | grep -q 'application-identifier' \
		&& ./tools/linux/codesign -v "$fp"; then
		ok "codesign (-dvvv, -d --entitlements :-, -v)"
	else
		fail "codesign (-dvvv, -d --entitlements :-, -v)"
	fi
else
	fail "codesign test binary missing: $fp"
fi

echo "=== 9. lsbom shim import & usage check ==="
if python3 -c "import importlib.util, importlib.machinery; l=importlib.machinery.SourceFileLoader('lsbom','tools/linux/lsbom'); s=importlib.util.spec_from_loader('lsbom', l); m=importlib.util.module_from_spec(s); l.exec_module(m); assert hasattr(m, 'BomReader')" 2> /dev/null; then
	ok "lsbom BomReader module load"
else
	fail "lsbom BomReader module load"
fi

echo "=== 10. Symlink mountpoint behavior (apfs-fuse layout) ==="
if zsh -ec '
w="'"$work"'/sm"
mkdir -p "$w/sub/mnt.fuse/root/dir"
echo smoke > "$w/sub/mnt.fuse/root/dir/file.txt"
mnt="$w/sub/mnt"
fuse_dir="${mnt:A}.fuse"
ln -s "$fuse_dir/root" "$mnt"
[[ "$(cat "$mnt/dir/file.txt")" == smoke ]]
tar -cf - -C "$mnt" dir | tar -xf - -C "$w"
[[ "$(cat "$w/dir/file.txt")" == smoke ]]
(cd "$mnt" && find . -type f) | grep -q "./dir/file.txt"
rm -f "$mnt"
rmdir "$mnt" 2> /dev/null || true
' 2> /dev/null; then
	ok "apfs-fuse symlink mountpoint traversal & cleanup"
else
	fail "apfs-fuse symlink mountpoint traversal & cleanup"
fi

echo "=== 11. IPSW cache (local zip + member cache) ==="
if zsh -ec '
w="'"$work"'/ipsw_c"
mkdir -p "$w/cache/test.ipsw_dir" "$w/src/Firmware" "$w/out"
echo dummy > "$w/src/Firmware/test.bin"
(cd "$w/src" && zip -q "$w/cache/fake.ipsw" Firmware/test.bin)
# Extract member from local fake.ipsw
mkdir -p "$w/tmp"
unzip -q -o "$w/cache/fake.ipsw" Firmware/test.bin -d "$w/tmp"
[[ "$(cat "$w/tmp/Firmware/test.bin")" == dummy ]]
# Member cache hit via hardlink/copy
mkdir -p "$w/cache/fake.ipsw_members/Firmware"
ln -f "$w/tmp/Firmware/test.bin" "$w/cache/fake.ipsw_members/Firmware/test.bin" 2>/dev/null || cp "$w/tmp/Firmware/test.bin" "$w/cache/fake.ipsw_members/Firmware/test.bin"
[[ "$(cat "$w/cache/fake.ipsw_members/Firmware/test.bin")" == dummy ]]
grep -q "IPSW_CACHE" run.tool && grep -q "CACHE_IPSW" run.tool && grep -q "! -name ipsw_cache" run.tool
' 2> /dev/null; then
	ok "ipsw_cache config & local zip extraction"
else
	fail "ipsw_cache config & local zip extraction"
fi

echo "=== Summary: $PASS passed, $FAIL failed ==="
(( FAIL == 0 ))
