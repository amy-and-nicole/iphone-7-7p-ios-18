#!/bin/zsh
# build_fairplayd18.sh <SE 2 18.7.8 OTA zip> [out]: rebuild artifacts/fairplayd.H2.se2_18.7.8_a10, the iPhone SE 2's iOS 18.7.8
# (22H352) /usr/sbin/fairplayd.H2 translated arm64e -> arm64 by tools/e2a/e2a.py (PAC ops, 6 SWPAL, 54 CASAL), ad hoc
# signed as com.apple.fairplayd.H2 with its own entitlements. run.tool installs it as /usr/sbin/fairplayd.A2.
# Why (PORT_LOG 2026-12-11 "App Store apps crash"): App Store apps are FairPlay-encrypted; on 18 the iOS 16 H2 that ran
# before couldn't decrypt them (they closed at launch), and the iPad's own A2 doesn't work on iPhone hardware (SAP).
set -e
here=${0:A:h}
ota=${1:?usage: build_fairplayd18.sh <SE 2 18.7.8 OTA zip> [out]}
out=${2:-$here/../../artifacts/fairplayd.H2.se2_18.7.8_a10}
t=$(mktemp -d)
ipsw ota extract --confirm --pattern '^usr/sbin/fairplayd\.H2$' -o $t/x "$ota" > $t/x.log 2>&1
src=($t/x/*/usr/sbin/fairplayd.H2)
codesign -d --entitlements - --xml $src[1] > $t/ents.plist 2> /dev/null
python3 -I "$here/../e2a/e2a.py" $src[1] $t/fairplayd
chmod 755 $t/fairplayd
codesign -f -s - -i com.apple.fairplayd.H2 --entitlements $t/ents.plist --generate-entitlement-der $t/fairplayd
mv $t/fairplayd "$out"
rm -rf $t
echo "built $out"
