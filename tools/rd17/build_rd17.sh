#!/bin/zsh
# build_rd17.sh: builds deps/rd17.dmg (run.tool get_rd17) from the iPad 7 17.7 Customer Upgrade Install ramdisk (044-17392-018.dmg,
# Apple's, fetched by run.tool to deps/ramdisk17_update.im4p), launchd runs rd17payload ~30 s after load (gigalocker-init, Data, apfs_migrator
# DRY RUN, logs to the fakefs /portdiag/rd17-NN; see rd17payload.c). Booted by run.tool RD17=1 through pongo
# (KPF + sep_racer, like the normal 17 boot), with this image as the ramdisk.
#
# Format: case-sensitive HFS+ (HFSX), like palera1n's own ramdisk. palera1n's KPF writes the ramdisk size into its
# first 4 bytes. That's harmless in HFS's unused boot blocks, but on APFS it hits the superblock checksum (first
# try: "md0 superblock failed sanity checks", cksum low half 0x06100000 = the image size).
# Contents copied with tar (keeps Apple's root:wheel owners) and written with hfsplus (no sudo needed). Dropped: the
# updater firmware/libs (usr/standalone/firmware, usr/lib/updaters), never used by the payload. Added: the payload
# (root:wheel 755) and /cores/ploosh -> /sbin/launchd, /cores/usr/lib/dyld -> /usr/lib/dyld for palera1n's KPF.
set -e
here=${0:A:h}
run=${here:h:h}
OS_NAME="$(uname -s)"
if [[ "$OS_NAME" == Darwin ]]; then
	IS_DARWIN=1
	img4="$run/deps/SSHRD_Script/Darwin/img4"
	fsize() { stat -f %z "$1"; }
	sha256f() { shasum -a 256 "$1" | cut -c1-16; }
	tar_clean() { tar --no-mac-metadata --no-xattrs --no-acls "$@"; }
else
	IS_DARWIN=
	path=("$run/tools/linux" $path)
	if [[ -x "$run/deps/SSHRD_Script/Linux/img4" ]]; then img4="$run/deps/SSHRD_Script/Linux/img4"; else img4="$(command -v img4)"; fi
	fsize() { stat -c %s "$1"; }
	sha256f() { sha256sum "$1" | cut -c1-16; }
	tar_clean() { tar "$@"; }
fi
src="${SRC:-$run/deps/ramdisk17_update.im4p}"
hfs="$run/deps/bin/hfsplus"
[[ ! -x "$hfs" ]] && command -v hfsplus > /dev/null 2>&1 && hfs="$(command -v hfsplus)"
out="${OUT:-$run/deps/rd17.dmg}"
work=$(mktemp -d)
img=
mnt_active=
cleanup() {
	if [[ -n "$IS_DARWIN" ]]; then
		[[ -n "$img" ]] && hdiutil detach "$img" -force > /dev/null 2>&1 || true
	elif [[ -n "$mnt_active" ]]; then
		fusermount3 -u "$mnt_active" 2> /dev/null || fusermount -u "$mnt_active" 2> /dev/null || umount "$mnt_active" 2> /dev/null || true
	fi
	rm -rf "$work"
}
trap cleanup EXIT

[[ -s "$src" ]] || { echo "missing $src"; exit 1 }
[[ -x "$hfs" ]] || { echo "missing $hfs"; exit 1 }
# The shipped tools/rd17/rd17payload is the REAL SPLIT v21 build. COMPILE=1 rebuilds it from rd17payload.c (needs clang):
# with REAL_SPLIT=1 the payload backs up the activation files, runs apfs_migrator WITHOUT -n and commits the temporary
# checkpoint on success; without it, a dry run (the screen banner says DRY RUN or REAL SPLIT)
if [[ -n "$COMPILE" ]]; then
[[ -n "$REAL_SPLIT" ]] && echo '*** building the REAL SPLIT payload ***' || echo 'building the dry-run payload'
SDK=/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk
clang -target arm64-apple-ios17.0 -isysroot $SDK -O1 -nostdlib -Wno-everything -fno-stack-protector -fno-stack-check \
	${REAL_SPLIT:+-DREAL_SPLIT} -o "$here/rd17payload" "$here/rd17payload.c" "$here/libSystem.tbd" "$here/APFS.tbd" -Wl,-e,_main
codesign -f -s - -i com.apple.restored_update --entitlements "$here/rd17ents.plist" "$here/rd17payload" 2> /dev/null
fi
[[ -s "$here/rd17payload" ]] || { echo "missing $here/rd17payload (COMPILE=1 REAL_SPLIT=1 to build it)"; exit 1 }

# 1. Apple's ramdisk -> tar
"$img4" -i "$src" -o "$work/apple.dmg" > /dev/null
file "$work/apple.dmg" | grep -q 'Apple File System' || { echo 'unexpected ramdisk format'; exit 1 }
mkdir "$work/mnt"
if [[ -n "$IS_DARWIN" ]]; then
	img=$(hdiutil attach -readonly -nobrowse -owners on -imagekey diskimage-class=CRawDiskImage -mountpoint "$work/mnt" "$work/apple.dmg" 2> /dev/null | awk 'NR==1{print $1}')
	tar_clean -cf "$work/rd.tar" -C "$work/mnt" \
		--exclude ./usr/standalone/firmware --exclude ./usr/lib/updaters --exclude ./usr/local/bin/restored_update \
		--exclude ./private/etc/master.passwd --exclude ./.fseventsd .
	hdiutil detach "$img" > /dev/null; img=
	# master.passwd is root-only (600): read it through an owners-off mount, re-added below as root 600
	img=$(hdiutil attach -readonly -nobrowse -imagekey diskimage-class=CRawDiskImage -mountpoint "$work/mnt" "$work/apple.dmg" 2> /dev/null | awk 'NR==1{print $1}')
	cp "$work/mnt/private/etc/master.passwd" "$work/master.passwd"
	hdiutil detach "$img" > /dev/null; img=
else
	path=("$run/tools/linux" "$run/artifacts/tools/linux" $path)
	command -v apfs-fuse > /dev/null 2>&1 || { echo 'missing apfs-fuse (needed to read the APFS ramdisk on Linux)'; exit 1 }
	apfs-fuse "$work/apple.dmg" "$work/mnt" > /dev/null
	mnt_active="$work/mnt"
	tar_clean -cf "$work/rd.tar" -C "$work/mnt/root" \
		--exclude ./usr/standalone/firmware --exclude ./usr/lib/updaters --exclude ./usr/local/bin/restored_update \
		--exclude ./private/etc/master.passwd --exclude ./.fseventsd .
	cp "$work/mnt/root/private/etc/master.passwd" "$work/master.passwd"
	fusermount3 -u "$work/mnt" 2> /dev/null || fusermount -u "$work/mnt" 2> /dev/null || umount "$work/mnt" 2> /dev/null
	mnt_active=
fi

# 2. staging tree on the Mac (owned by me; owners fixed in step 4): Apple's files + payload + extras
mkdir "$work/stage"
tar -xf "$work/rd.tar" -C "$work/stage"
# order matters (RD17 run 7 stackshot): an ad-hoc binary's exec makes AMFI's local-signing init ask AKS (op 7); if the SEP
# firmware isn't started yet ("SEP firmware preloaded in memory", started by init_data_protection) that request is never
# answered and keeps AppleSEPKeyStore's gate, so apfs can't get the Data keys. So: launchd's restored_update job runs Apple's
# init_data_protection at load, and the payload (com.apple.rd17) only starts 30 s later.
cp "$here/rd17payload" "$work/stage/usr/local/bin/rd17payload"; chmod 755 "$work/stage/usr/local/bin/rd17payload"
ld="$work/stage/System/Library/LaunchDaemons"
# v16: no init_data_protection at load any more (its normal-boot xART setup kept xART busy, so apfs_migrator couldn't load the
# container with a temp checkpoint). The restored_update job just runs the payload's no-op.
plutil -replace ProgramArguments -json '["/usr/local/bin/rd17payload", "noop"]' "$ld/com.apple.restored_update.plist"
cat > "$ld/com.apple.rd17.plist" <<'PL'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key><string>com.apple.rd17</string>
	<key>ProgramArguments</key><array><string>/usr/local/bin/rd17payload</string></array>
	<key>RunAtLoad</key><false/>
	<key>StartInterval</key><integer>30</integer>
	<key>POSIXSpawnType</key><string>Interactive</string>
	<key>EnablePressuredExit</key><false/>
	<key>StandardOutPath</key><string>/dev/console</string>
	<key>StandardErrorPath</key><string>/dev/console</string>
	<key>Umask</key><integer>0</integer>
</dict>
</plist>
PL
chmod 644 "$ld/com.apple.rd17.plist"
cp "$work/master.passwd" "$work/stage/private/etc/master.passwd"; chmod 600 "$work/stage/private/etc/master.passwd"
mkdir -p "$work/stage/cores/usr/lib"
ln -s /sbin/launchd "$work/stage/cores/ploosh"
ln -s /usr/lib/dyld "$work/stage/cores/usr/lib/dyld"
# the OS's init_data_protection is seputil by another name (argv[0]); its xART path in the OS is /private/xarts.
# The payload mounts xART at /mnt7 (seputil's ramdisk path), so /private/xarts points there.
ln -s seputil "$work/stage/usr/libexec/init_data_protection"
ln -s /mnt7 "$work/stage/private/xarts"

# 3. HFSX image (this macOS's hdiutil/diskutil can't create HFS images any more: zero file + newfs_hfs -s on the attached
# raw device), filled with ditto --hfsCompression: Apple's files are APFS-compressed (213 MB plain vs ~70 MB), and
# HFS+ decmpfs keeps them small enough for pongo's ramdisk heap. Two passes: a roomy one to measure, then the real one.
make_hfs()   # <size MB> -> $work/rd.dmg filled, unmounted
{
	rm -f "$work/rd.dmg"
	if [[ -n "$IS_DARWIN" ]]; then
		dd if=/dev/zero of="$work/rd.dmg" bs=1m count=$1 2> /dev/null
		img=$(hdiutil attach -nomount -imagekey diskimage-class=CRawDiskImage "$work/rd.dmg" 2> /dev/null | awk 'NR==1{print $1}')
		newfs_hfs -s -v rd17 "${img/disk/rdisk}" > /dev/null
		hdiutil detach "$img" > /dev/null
		img=$(hdiutil attach -nobrowse -imagekey diskimage-class=CRawDiskImage -mountpoint "$work/mnt" "$work/rd.dmg" 2> /dev/null | awk 'NR==1{print $1}')
		ditto --hfsCompression --noextattr --noqtn --noacl "$work/stage" "$work/mnt"
		used_kb=$(df -k "$work/mnt" | awk 'NR==2{print $3}')
		sync
		hdiutil detach "$img" > /dev/null; img=
	else
		command -v mkfs.hfsplus > /dev/null 2>&1 || { echo 'missing mkfs.hfsplus (install hfsprogs)'; exit 1 }
		dd if=/dev/zero of="$work/rd.dmg" bs=1M count=$1 2> /dev/null
		mkfs.hfsplus -s -v rd17 "$work/rd.dmg" > /dev/null
		# Add files using hfsplus (no root/sudo needed!)
		"$hfs" "$work/rd.dmg" addall "$work/stage" / > /dev/null
		used_kb=$(du -sk "$work/stage" | awk '{print $1}')
	fi
}
if [[ -n "$IS_DARWIN" ]]; then
	make_hfs 260
	size_mb=$(( used_kb / 1024 * 110 / 100 + 12 ))
	make_hfs $size_mb
else
	used_kb=$(du -sk "$work/stage" | awk '{print $1}')
	size_mb=$(( used_kb / 1024 * 115 / 100 + 20 ))
	make_hfs $size_mb
fi
echo "HFSX image: $size_mb MB, $(( used_kb / 1024 )) MB used"
[[ "$(xxd -l 4 -p "$work/rd.dmg")" == 00000000 ]] || { echo 'boot block not zero'; exit 1 }

# 4a. owners: everything root:wheel like Apple's image (/var symlink root:admin), via hfsplus on the unmounted image
( cd "$work/stage" && find . -mindepth 1 | sed 's|^\./||' ) > "$work/paths.txt"
n=0
while IFS= read -r f
do
	"$hfs" "$work/rd.dmg" chown 0:0 "$f" > /dev/null 2>&1 || { echo "chown failed: $f"; exit 1 }
	n=$(( n + 1 ))
done < "$work/paths.txt"
"$hfs" "$work/rd.dmg" chown 0:80 var > /dev/null 2>&1 || true
echo "chowned $n entries to root"

# 4b. check with the macOS HFS driver, owners on (skipped on Linux)
if [[ -n "$IS_DARWIN" ]]; then
	img=$(hdiutil attach -readonly -nobrowse -owners on -imagekey diskimage-class=CRawDiskImage -mountpoint "$work/mnt" "$work/rd.dmg" 2> /dev/null | awk 'NR==1{print $1}')
	[[ -n "$img" ]] || { echo 'built image does not mount'; exit 1 }
	for f in sbin/launchd usr/lib/dyld usr/local/bin/rd17payload System/Library/LaunchDaemons/com.apple.rd17.plist System/Library/Filesystems/apfs.fs/apfs_migrator \
		System/Library/LaunchDaemons/com.apple.restored_update.plist sbin/mount_apfs sbin/mount_tmpfs sbin/umount
	do
		ls -lnL "$work/mnt/$f" | awk -v f="$f" '{ if ($3 != 0) { print "NOT ROOT-OWNED: " f; exit 1 } }'
	done
	nonroot=$(find "$work/mnt" -mindepth 1 ! -type l ! -user 0 2> /dev/null | grep -v -E '/\.(fseventsd|Trashes|HFS\+ Private|journal)' | head -5)
	[[ -z "$nonroot" ]] || { echo "not root-owned: $nonroot"; exit 1 }
	ls -lnO "$work/mnt/System/Library/Frameworks/Foundation.framework/Foundation"
	plutil -p "$work/mnt/System/Library/LaunchDaemons/com.apple.restored_update.plist" | grep -A2 ProgramArguments
	cmp -s "$here/rd17payload" "$work/mnt/usr/local/bin/rd17payload" || { echo 'payload mismatch in image'; exit 1 }
	ls -l "$work/mnt/cores/ploosh" "$work/mnt/cores/usr/lib/dyld"
	echo "files: $(find "$work/mnt" | wc -l | tr -d ' ') (apple: $(tar -tf "$work/rd.tar" | wc -l | tr -d ' ') in tar)"
	hdiutil detach "$img" > /dev/null; img=
fi

mkdir -p "${out:h}"
mv "$work/rd.dmg" "$out"
echo "built $out ($(fsize "$out") bytes, sha256 $(sha256f "$out"))"
