#!/bin/zsh
# Builds camfix.dylib for iOS with the macOS toolchain (no iOS SDK needed): build for macOS 12 (chained
# fixups, so a missing import fails at load), retag LC_BUILD_VERSION as iOS 15.0 / sdk 17.0, ad-hoc sign.
set -e
cd "${0:A:h}"
out=${1:-../../artifacts/camfix.dylib}
xcrun -sdk macosx clang -dynamiclib -arch arm64 -mmacosx-version-min=12.0 -O2 -Wall -Wl,-no_warn_inits \
	-install_name /usr/lib/camfix.dylib -o camfix.tmp.dylib camfix.c
xcrun vtool -set-build-version 2 15.0 17.0 -replace -output "$out" camfix.tmp.dylib
rm -f camfix.tmp.dylib
codesign -f -s - -i com.apple.camfix "$out"
echo "built $out"
