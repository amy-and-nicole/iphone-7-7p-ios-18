#!/cores/binpack/bin/sh
# compass_dmfix.sh: put in the 17 system volume's /private/etc/rc.d by run.tool; palera1n's jbinit runs it at every boot.
# The iOS 15 Compass app lives on the Data volume (/var/containers/Bundle/Application/<UUID>/Compass.app), which the
# install can't reach, so its dmfix patch (LC_LOAD_WEAK_DYLIB /usr/lib/dmfix.dylib, ad hoc signature with Apple's
# entitlements; tools/dmfix, PORT_LOG 2026-12-08) is applied here instead.
# Only the exact iOS 15.8.8 Compass binary (CDHash below, read with the binpack's ldid) is replaced by the
# patched one in /usr/share/dmfix/compass; the stock binary and CodeResources are kept in /var/root/compass_orig.
# Already patched or an unknown binary: nothing is changed. Log: /var/root/compass_dmfix.log.
B=/cores/binpack
PATH=$B/usr/bin:$B/bin:$B/usr/sbin:/usr/bin:/bin:/usr/sbin:/sbin
S=/usr/share/dmfix/compass
STOCK=bad1d1c63a24c2b70d5c1bb08dab8cc0adac7e68   # filled in by run.tool from the 15 root Compass
L=/var/root/compass_dmfix.log
for A in /private/var/containers/Bundle/Application/*/Compass.app; do
	[ -f "$A/Compass" ] || continue
	if grep -q /usr/lib/dmfix.dylib "$A/Compass"; then exit 0; fi
	h=$(ldid -h "$A/Compass" 2>/dev/null | grep '^CDHash=' | cut -d= -f2)
	if [ "$h" != "$STOCK" ]; then
		echo "$(date) $A/Compass CDHash ${h:-?} is not the iOS 15.8.8 one: left alone" >> $L
		exit 0
	fi
	mkdir -p /var/root/compass_orig/_CodeSignature
	[ -f /var/root/compass_orig/Compass ] || cp -p "$A/Compass" /var/root/compass_orig/Compass
	[ -f /var/root/compass_orig/_CodeSignature/CodeResources ] || cp -p "$A/_CodeSignature/CodeResources" /var/root/compass_orig/_CodeSignature/CodeResources
	cp "$S/Compass" "$A/Compass.new" && mv -f "$A/Compass.new" "$A/Compass"
	cp "$S/CodeResources" "$A/_CodeSignature/CodeResources"
	chown _installd:_installd "$A/Compass" "$A/_CodeSignature/CodeResources"
	chmod 755 "$A/Compass"
	chmod 644 "$A/_CodeSignature/CodeResources"
	sync
	echo "$(date) patched $A (stock kept in /var/root/compass_orig)" >> $L
	exit 0
done
exit 0
