#!/bin/zsh
# build.sh: build xpcmach.dylib (arm64, iOS 15+ ABI) into ../../artifacts/xpcmach.dylib, ad hoc signed.
cd ${0:A:h}
clang -target arm64-apple-ios15.0 -dynamiclib -nostdlib -O1 -fno-stack-protector -install_name /usr/lib/xpcmach.dylib \
	-o ../../artifacts/xpcmach.dylib xpcmach.c libobjc.tbd CoreFoundation.tbd libSystem.tbd \
	&& codesign -f -s - ../../artifacts/xpcmach.dylib && echo "built ../../artifacts/xpcmach.dylib"
