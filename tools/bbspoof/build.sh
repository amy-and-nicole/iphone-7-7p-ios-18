#!/bin/zsh
# build.sh: build bbspoof.dylib (arm64) into ../../artifacts/bbspoof.dylib (and a copy here), ad hoc signed.
cd ${0:A:h}
out=${OUT:-../../artifacts/bbspoof.dylib}
clang -target arm64-apple-ios15.0 -isysroot $(xcrun --sdk macosx --show-sdk-path) -Wno-incompatible-sysroot -nostdlib \
	-dynamiclib -O1 -fno-stack-protector -Wl,-no_warn_inits -compatibility_version 1.0 -current_version 26.0 \
	-install_name /usr/lib/bbspoof.dylib -o $out bbspoof.c libSystem.tbd \
	&& codesign -f -s - $out && cp $out bbspoof.dylib && echo "built $out"
