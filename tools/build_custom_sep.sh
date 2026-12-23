#!/bin/zsh
# Builds run/deps/custom_sep.im4p (run.tool runs it at install, copy_sep): the iPad Pro 2 (T8011) sepOS patched to run on the iPhone 7 (T8010),
# re-encrypted with the iPad 7 sepOS key and put into the iPad 7 sepOS im4p. The recipe is the 16 port's
# ("iPhone 7:7P iOS 16.6.1/SEP code.txt"). Every value defaults to the verified 17.7 (21H16) one below, and each
# can be overridden by an env var of the same name.
#
#   SRC_IM4P   iPad Pro 2 sep-firmware.j121 im4p                 SRC_IVKEY  its decrypted KBAG (iv+key, 96 hex)
#   DST_IM4P   iPad 7 sep-firmware.j171 im4p (same version)      DST_IV / DST_KEY  its DECRYPTED KBAG (32 / 64 hex)
#   CHIPID_OFF offset (in the LZVN-decompressed sepOS) of the chip-id byte 0x11 -> 0x10
#   CRC_OFF    offset (decompressed) of the CRC32-check branch, replaced by Thumb NOP NOP
#   STUB_OFF   offset (decrypted image, boot stub) of the post-decompression checksum check, replaced by an ARM NOP
#   OUT        output (default: run/deps/custom_sep.im4p)
#
# The compressed-size field at offset 16 of the decrypted image is computed, not hard-coded. lzvn is the tool
# shipped in artifacts/tools. Tools: img4 (run/deps/SSHRD_Script/Darwin), lzvn, openssl.
#
# DST_IV / DST_KEY default to the iPad 7 j171 21H16 sepOS key (theapplewiki Keys:DawnSecurityCrystal_21H16_(iPad7,11)),
# verified 2026-12-08: it decrypts the stock j171 im4p to a valid sepOS ("Built by legion2"). The image is re-encrypted with
# the key behind the im4p's KBAG, because the SEP ROM decrypts with that key. The key used on 2026-12-05 (80e3e745.../
# b17197db..., from gaster decrypt_kbag) was wrong, so the SEP ROM decrypted noise ("SEP/OS failed to boot at stage 1").
# Check any new key the same way before using it: img4 -i $DST_IM4P -o out -k <iv><key> must give a readable sepOS.
#
# Offsets ported from 16.6.1 (641680 / 2482134 / 5580) to 17.7 and verified 2026-12-05 (PORT_LOG 2026-12-05):
#   CHIPID_OFF 645980  (movw r0,#0x8011 -> #0x8010; the movw is unique in the image)
#   CRC_OFF    2568292 (the b.w after `cmp r2,r0`; NOP NOP)
#   STUB_OFF   5612

set -eo pipefail
here="${0:A:h}"
if [[ "$(uname -s)" == Darwin ]]; then
	sshrd_bin="$here/../deps/SSHRD_Script/Darwin"
	path=("$here/../artifacts/tools/mac" "$sshrd_bin" $path)
	fsize() { stat -f %z "$1"; }
else
	sshrd_bin="$here/../deps/SSHRD_Script/Linux"
	path=("$here/../tools/linux" "$here/../artifacts/tools/linux" "$sshrd_bin" $path)
	fsize() { stat -c %s "$1"; }
fi

: ${SRC_IM4P:="$here/../deps/sep-firmware.j121.im4p"}         # iPad Pro 2 17.7 IPSW (run.tool fetches it)
: ${SRC_IVKEY:=c792fd7b31e778485c0c1f3018e1858c72dec944f478740c6fbb96b292e344b2d391a28d49e42d0d1782858f5daa679b}
: ${DST_IM4P:="$here/../deps/sep-firmware.j171ap.im4p"}       # iPad 7 17.7 IPSW (run.tool fetches it)
: ${CHIPID_OFF:=645980}
: ${CRC_OFF:=2568292}
: ${STUB_OFF:=5612}
: ${DST_IV:=18270b0179e61e4925531cb0c7ca6b1b}
: ${DST_KEY:=072f0aee07c03a5d6f91221895be4050ec584c7d7dc593af90f16d4cfa2d5b32}

for v in SRC_IM4P SRC_IVKEY DST_IM4P DST_IV DST_KEY CHIPID_OFF CRC_OFF STUB_OFF
do
	[[ -n "${(P)v}" ]] || { echo "missing $v (see the header of $0)" >&2; exit 1 }
done
for t in img4 lzvn openssl
do
	command -v $t > /dev/null || { echo "missing tool: $t" >&2; exit 1 }
done
OUT="${OUT:-$here/../deps/custom_sep.im4p}"

w="$(mktemp -d)"
trap 'rm -rf "$w"' EXIT

function hexat   # <file> <offset> <count>
{
	xxd -s "$2" -l "$3" -p "$1"
}

function put     # <file> <offset> <hex>
{
	echo -n "$3" | xxd -r -p | dd conv=notrunc bs=1 seek="$2" of="$1" 2> /dev/null
}

img4 -i "$SRC_IM4P" -o "$w/dec.bin" -k "$SRC_IVKEY" > /dev/null
[[ -s "$w/dec.bin" ]] || { echo 'failed to decrypt SRC_IM4P' >&2; exit 1 }
dd if="$w/dec.bin" bs=65536 skip=1 of="$w/lzvn.bin" 2> /dev/null
lzvn -d "$w/lzvn.bin" "$w/sep.bin"

echo "compressed size field (offset 16): $(hexat "$w/dec.bin" 16 4), LZVN data: $(fsize "$w/lzvn.bin") bytes"
echo "chip id  @ $CHIPID_OFF: $(hexat "$w/sep.bin" $CHIPID_OFF 1) -> 10"
echo "crc32    @ $CRC_OFF: $(hexat "$w/sep.bin" $CRC_OFF 4) -> 00bf00bf"
echo "stub     @ $STUB_OFF: $(hexat "$w/dec.bin" $STUB_OFF 4) -> 00f020e3"
[[ "$(hexat "$w/sep.bin" $CHIPID_OFF 1)" == 11 ]] || { echo 'CHIPID_OFF does not hold 0x11 (T8011): wrong offset' >&2; exit 1 }

# mach-O sepOS patches (inside the LZVN data): T8011 -> T8010, CRC32 check off
put "$w/sep.bin" $CHIPID_OFF 10
put "$w/sep.bin" $CRC_OFF 00bf00bf

lzvn -e "$w/sep.bin" "$w/lzvn2.bin"
dd conv=notrunc bs=65536 seek=1 if="$w/lzvn2.bin" of="$w/dec.bin" 2> /dev/null

# boot stub patches (outside the LZVN data): checksum after decompression off, new compressed size
put "$w/dec.bin" $STUB_OFF 00f020e3
size=$(fsize "$w/lzvn2.bin")
put "$w/dec.bin" 16 "$(printf '%02x%02x%02x%02x' $(( size & 255 )) $(( size >> 8 & 255 )) $(( size >> 16 & 255 )) $(( size >> 24 & 255 )))"
echo "new LZVN data: $size bytes"

# the key must open the stock DST_IM4P, or the SEP ROM will decrypt our image to noise
img4 -i "$DST_IM4P" -o "$w/chk.bin" -k "$DST_IV$DST_KEY" > /dev/null
grep -q 'Built by' "$w/chk.bin" 2> /dev/null || { echo 'DST_IV/DST_KEY do not decrypt DST_IM4P: wrong key' >&2; exit 1 }
openssl enc -aes-256-cbc -iv "$DST_IV" -K "$DST_KEY" -in "$w/dec.bin" -out "$w/enc.bin"
img4 -i "$DST_IM4P" -R "$w/enc.bin" -o "$OUT" > /dev/null
echo "wrote $OUT"
