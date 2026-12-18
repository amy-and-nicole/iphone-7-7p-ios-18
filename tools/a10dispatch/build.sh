#!/bin/zsh
# build.sh: build a10dispatch.dylib (arm64) into ../../artifacts/a10dispatch.dylib, ad hoc signed.
cd ${0:A:h}
clang -target arm64-apple-ios15.0 -dynamiclib -nostdlib -O1 -fno-stack-protector -install_name /usr/lib/a10dispatch.dylib \
	-o ../../artifacts/a10dispatch.dylib a10dispatch.c libobjc.tbd libSystem.tbd \
	&& codesign -f -s - ../../artifacts/a10dispatch.dylib && echo "built ../../artifacts/a10dispatch.dylib"
