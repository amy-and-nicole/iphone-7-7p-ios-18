#!/cores/binpack/bin/sh
# launchreg.sh: put in the 17 system volume's /private/etc/rc.d by run.tool; palera1n's jbinit runs it at every boot.
# Registers the services listed in /usr/share/launchreg/launchreg.cmd (Journal's momentsd + MomentsUIService, from the
# SE 2) by letting launchd respawn fseventsd as /usr/share/launchreg/launchreg for one launch (see launchreg.c): rc.d has
# no launchd bootstrap port, so launchctl can't run here. launchreg restores the real fseventsd itself; the watchdog
# below restores it too if launchreg never ran. Log: /var/root/launchreg.log.
B=/cores/binpack
PATH=$B/usr/bin:$B/bin:$B/usr/sbin:/usr/bin:/bin:/usr/sbin:/sbin
F=/usr/libexec/fseventsd
R=/usr/share/launchreg
L=/var/root/launchreg.log
mount -uw / 2>/dev/null
[ -s $R/launchreg ] && [ -s $R/launchreg.cmd ] || exit 0
if [ -e $F.real ]; then mv -f $F.real $F; echo "$(date) restored $F left over from an earlier boot" >> $L; fi
cp $R/launchreg $F.lr && chmod 755 $F.lr && mv $F $F.real && mv $F.lr $F || { [ -e $F.real ] && mv -f $F.real $F; exit 0; }
echo "$(date) rc.d: fseventsd swapped for launchreg" >> $L
killall -9 fseventsd 2>/dev/null
( sleep 120; if [ -e $F.real ]; then mv -f $F.real $F; killall -9 fseventsd 2>/dev/null; echo "$(date) watchdog: launchreg never ran, fseventsd restored" >> $L; fi ) > /dev/null 2>&1 &
exit 0
