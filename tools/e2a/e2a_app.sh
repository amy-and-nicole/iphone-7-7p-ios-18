#!/bin/zsh
# e2a_app.sh <SE 2 .app> <out dir>: copy an arm64e app bundle and make it run on the A10 userland. Every arm64e Mach-O in it
# (main binary, appex, frameworks) goes through e2a.py, then each code bundle is re-signed ad hoc, innermost first, with the
# entitlements and identifier of the original Apple signature.
set -e
src=${1%/}; out=${2%/}
here=${0:A:h}
[[ "$(uname -s)" != Darwin ]] && path=("${here:h}/linux" $path)
app="$out/${src:t}"
rm -rf "$app"; mkdir -p "$out"; cp -R "$src" "$app"
ents_dir=$(mktemp -d)
# Mach-Os, deepest first so nested bundles are sealed before their parents
typeset -a bins
for f in ${(f)"$(find "$app" -type f | awk '{print length, $0}' | sort -rn | cut -d' ' -f2-)"}; do
	file -b "$f" | grep -q 'Mach-O.*arm64e' && bins+=("$f")
done
for f in $bins; do
	o="$src${f#$app}"
	id=$(codesign -dv "$o" 2>&1 | sed -n 's/^Identifier=//p')
	ents="$ents_dir/${id:-x}.plist"
	codesign -d --entitlements - --xml "$o" > "$ents" 2>/dev/null || true
	(cd /; python3 -I "$here/e2a.py" "$f" "$f.e2a")
	mv -f "$f.e2a" "$f"; chmod 755 "$f"
	# a bundle's main executable is signed through its bundle (seals Info.plist + resources)
	b=${f:h}
	if [[ -f "$b/Info.plist" && "$(PlistBuddy -c 'print CFBundleExecutable' "$b/Info.plist" 2>/dev/null | sed -e 's/^"//' -e 's/"$//')" == "${f:t}" ]]; then
		tgt=$b
	else
		tgt=$f
	fi
	if [[ -s "$ents" ]]; then
		codesign -f -s - -i "$id" --entitlements "$ents" --generate-entitlement-der "$tgt"
	else
		codesign -f -s - -i "$id" "$tgt"
	fi
done
rm -rf "$ents_dir"
echo "e2a_app: ${#bins} Mach-O(s) translated in $app"
