#!/bin/zsh
# build.sh: build launchreg for the A10 (arm64, iOS 15+ ABI) into ../../artifacts/launchreg, ad hoc signed.
cd ${0:A:h}
clang -target arm64-apple-ios15.0 -nostdlib -O1 -fno-stack-protector -e _main -o ../../artifacts/launchreg launchreg.c libSystem.tbd \
	&& codesign -f -s - -i com.apple.fseventsd ../../artifacts/launchreg && echo "built ../../artifacts/launchreg"
