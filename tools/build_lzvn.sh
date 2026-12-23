#!/bin/zsh
# Build artifacts/tools/{mac,linux}/lzvn (native on Linux; universal arm64 + x86_64 on macOS):
# a `lzvn -d|-e <in> <out>` tool on a RAW LZVN stream, as the SEP recipe uses.
# Wraps Apple's open-source lzfse (lzvn codec). Needs clang or gcc; fetches lzfse 1.0.
set -eo pipefail
here="${0:A:h}"
if [[ "$(uname -s)" == Darwin ]]; then
	out="$here/../artifacts/tools/mac/lzvn"
else
	out="$here/../artifacts/tools/linux/lzvn"
fi
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

curl -Lfs 'https://github.com/lzfse/lzfse/archive/refs/tags/lzfse-1.0.tar.gz' -o "$work/lzfse.tgz"
tar xf "$work/lzfse.tgz" -C "$work"
src="$work/lzfse-lzfse-1.0/src"
[[ -f "$src/lzvn_decode_base.c" ]] || { echo "lzfse source layout unexpected" >&2; exit 1 }

if [[ "$(uname -s)" == Darwin ]]
then
	for arch in arm64 x86_64
	do
		clang -O2 -arch $arch -I "$src" -o "$work/lzvn.$arch" "$here/lzvn.c" "$src/lzvn_decode_base.c" "$src/lzvn_encode_base.c"
	done
	lipo -create -output "$out" "$work/lzvn.arm64" "$work/lzvn.x86_64"
	chmod +x "$out"
	lipo -info "$out"
else
	cc="$(command -v clang || command -v gcc)"
	[[ -n "$cc" ]] || { echo "missing clang or gcc" >&2; exit 1 }
	"$cc" -O2 -I "$src" -o "$out" "$here/lzvn.c" "$src/lzvn_decode_base.c" "$src/lzvn_encode_base.c"
	chmod +x "$out"
	file "$out"
fi

# self-test: round-trip this script through the tool
"$out" -e "$0" "$work/t.z" && "$out" -d "$work/t.z" "$work/t.o" && cmp "$0" "$work/t.o" && echo "lzvn OK -> $out"
