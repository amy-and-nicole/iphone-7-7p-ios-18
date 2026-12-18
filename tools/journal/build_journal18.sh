#!/bin/zsh
# build_journal18.sh <work dir> <out tar.gz>: rebuilds artifacts/journal_se2_18.6.2_a10.tar.gz (PORT_LOG 2026-12-10
# "Journal from the SE 2's 18"). Not run by run.tool (it ships the result). Needs ipsw, network, ~6 GB in <work>.
# Run from the project root (uses Tools/ and run/tools/e2a).
#  1. SE 2 18.6.2 arm64e dyld cache (4.8 GB, remote extract) and the Journal files by HTTP range from the IPSW.
#  2. JournalShared (only image the iPad 18.7.12 userland lacks; the Moments frameworks/daemons are already there):
#     Tools/cache_xplant.sh (18 caches use slide info v5: Tools/slide_v5.py, loaded by dyldex_fb.py and uncache.py).
#  3. e2a_tree.py: translate + re-sign everything, Journal.app staged_system_apps -> Applications.
set -e
w=${1:A} out=${2:A}
ipsw_url='https://updates.cdn-apple.com/2025SummerFCS/fullrestores/093-20963/EDF13BCF-24B0-4CEB-BA23-AF2161A48562/iPhone12,8_18.6.2_22G100_Restore.ipsw'
mkdir -p $w/dyld $w/files
[[ -s $w/dyld/22G100__iPhone12,8/dyld_shared_cache_arm64e ]] || ipsw extract --remote --dyld --dyld-arch arm64e -o $w/dyld "$ipsw_url"
ipsw extract --remote --files --ranged -o $w/files "$ipsw_url" --pattern \
	'^/?(private/var/staged_system_apps/Journal\.app/|System/Library/(PrivateFrameworks/JournalShared\.framework/|Accounts/DataclassOwners/JournalDataclassOwner\.bundle/|AppSignatures/com\.apple\.journal|FeatureFlags/Domain/Journal\.plist|PreferenceBundles/JournalSettings\.bundle/|PreferenceManifests/JournalSettingsSearch\.bundle/))'
src=$w/files/22G100__iPhone12,8
zsh Tools/cache_xplant.sh $w/dyld/22G100__iPhone12,8/dyld_shared_cache_arm64e \
	/System/Library/PrivateFrameworks/JournalShared.framework/JournalShared $w/xplant
rm -rf $w/stage
(cd $src && find . \( -type f -o -type l \) | sed 's#^\./##') > $w/files.txt
python3 -I run/tools/e2a/e2a_tree.py $src $w/files.txt $w/stage --map private/var/staged_system_apps/=Applications/
f=$w/stage/System/Library/PrivateFrameworks/JournalShared.framework
cp $w/xplant/arm64/JournalShared $f/JournalShared && chmod 755 $f/JournalShared
codesign -f -s - -i "$(plutil -extract CFBundleIdentifier raw $f/Info.plist)" $f
tar --no-mac-metadata --uid 0 --gid 0 --uname root --gname wheel -czf $out -C $w/stage .
echo "wrote $out"
