#!/cores/binpack/bin/sh
# zz_sshd.sh: put in the 17 system volume's /private/etc/rc.d by run.tool (every install, or SSH_INSTALL=1). Starts the
# binpack's dropbear on port 2222 (Wi-Fi), key auth only (artifacts/portssh_key). Host key generated once into
# /portdiag/ssh on the system volume. root's shell (/bin/sh) is a symlink to the binpack sh that run.tool adds.
B=/cores/binpack
K=/portdiag/ssh
/sbin/mount -uw / 2>/dev/null
$B/bin/mkdir -p $K /var/root/.ssh
$B/bin/cp $K/authorized_keys /var/root/.ssh/authorized_keys
$B/bin/chmod 700 /var/root/.ssh
$B/bin/chmod 600 /var/root/.ssh/authorized_keys
[ -s $K/hostkey ] || $B/usr/bin/dropbearkey -t ed25519 -f $K/hostkey > $K/hostkey.log 2>&1
$B/usr/sbin/dropbear -s -r $K/hostkey -p 2222 -P $K/pid < /dev/null > $K/dropbear.log 2>&1
$B/bin/date > $K/started
$B/bin/sync
exit 0
