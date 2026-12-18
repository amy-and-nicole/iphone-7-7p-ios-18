#!/bin/zsh
# build.sh: build ccfix.dylib (arm64) into ../../artifacts/ccfix.dylib, ad hoc signed. CC_WIDTH=<pt> to try another width.
cd ${0:A:h}
clang -target arm64-apple-ios15.0 -dynamiclib -nostdlib -O1 -fno-stack-protector -install_name /usr/lib/ccfix.dylib \
	${CC_WIDTH:+-DCC_WIDTH=$CC_WIDTH} -o ${OUT:-../../artifacts/ccfix.dylib} ccfix.c libSystem.tbd \
	&& codesign -f -s - ${OUT:-../../artifacts/ccfix.dylib} && echo "built ${OUT:-../../artifacts/ccfix.dylib}"
