// rd17payload: runs as /usr/local/bin/restored_update inside the iPad 7 17.7 Upgrade Install ramdisk (launchd starts
// it at boot, stdout/stderr = /dev/console). USB doesn't work under our 17 kernel, so this is autonomous:
//   1. list the APFS devices and find Data / fakefs by content (names shift with the ramdisk attached: the first run
//      hard-coded disk1s2/disk1s8 from the normal 17 boot and saved nothing). Data = has mobile/ + keybags/,
//      fakefs = has portdiag/. Progress goes to NVRAM rd17=... at every step (survives a crash; read it from the 17 boot)
//   2. mount the Data volume read-only for a moment (like restored's "preload apfs keys"), log its top level, unmount
//   3. run Apple's splitter as a DRY RUN only:
//        apfs_migrator -n -o createtmpcp -v -l <log> -p <verify log> -m <metrics> -t 3600 /dev/rdisk<data>
//      (-n: "do not finalize migration. Volume is not decoupled". The temporary checkpoint is never committed.)
//   4. mount the fakefs read-write, copy all logs to /portdiag/rd17-<n>/, unmount, sync
//   5. leave the result on screen for 30 s, then reboot (a hung Data mount: 5 min, for a photo)
// Build: tools/rd17/build_rd17.sh. This build can't do a real split: -n is hard-coded (RD17_REAL is a later, separate build).
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <dirent.h>
#include <sys/wait.h>
#include <sys/stat.h>

#define TMP "/mnt9"
static char data_dev[32], fake_dev[32];   // "diskNsM", found by find_volumes()
static char nvstate[200];

static char *environ[] = { "PATH=/usr/bin:/bin:/usr/sbin:/sbin:/usr/local/bin", 0 };
static int logfd = -1;
static int have_user;          // a volume named "User" already exists: the split was done, never run it again
#ifdef REAL_SPLIT
#define MODE_NAME "REAL SPLIT"
#else
#define MODE_NAME "DRY RUN"
#endif
static char summary[2048];   // short results, printed again at the very end (the screen scrolls too fast to photograph)
static void sum(const char *s)
{
	int l = strlen(summary);
	snprintf(summary + l, sizeof summary - l, "%s\n", s);
}

static void say(const char *s)
{
	write(1, "[rd17] ", 7); write(1, s, strlen(s)); write(1, "\n", 1);
	if (logfd >= 0) { write(logfd, s, strlen(s)); write(logfd, "\n", 1); }
}

static int exists(const char *p) { struct stat st; return stat(p, &st) == 0; }

// spawn argv, wait up to `secs` (0 = forever), kill on timeout. Returns exit status, -1 spawn error, -2 timeout.
static int run(char *const argv[], int secs, const char *out)
{
	char b[512];
	int n = snprintf(b, sizeof b, "$");
	for (int i = 0; argv[i] && n < (int)sizeof b - 2; i++) n += snprintf(b + n, sizeof b - n, " %s", argv[i]);
	say(b);
	posix_spawn_file_actions_t fa;
	posix_spawn_file_actions_init(&fa);
	if (out) {
		posix_spawn_file_actions_addopen(&fa, 1, out, O_WRONLY | O_CREAT | O_APPEND, 0644);
		posix_spawn_file_actions_adddup2(&fa, 1, 2);
	}
	pid_t pid;
	int r = posix_spawn(&pid, argv[0], &fa, 0, argv, environ);
	posix_spawn_file_actions_destroy(&fa);
	if (r) { snprintf(b, sizeof b, "  spawn failed: %d", r); say(b); return -1; }
	int st = 0;
	for (int t = 0;; t++) {
		pid_t w = waitpid(pid, &st, WNOHANG);
		if (w == pid) break;
		if (secs && t >= secs * 4) {
			kill(pid, SIGKILL); waitpid(pid, &st, 0);
			snprintf(b, sizeof b, "  TIMEOUT after %d s, killed", secs); say(b);
			return -2;
		}
		usleep(250000);
	}
	int rc = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
	snprintf(b, sizeof b, "  -> rc %d", rc); say(b);
	return rc;
}

static void copy_file(const char *from, const char *to);
static void ss_show(const unsigned char *buf, int len, int pid);
// spawn without waiting; -1 on error
static pid_t run_bg(char *const argv[], const char *out)
{
	char b[512];
	int n = snprintf(b, sizeof b, "$ (bg)");
	for (int i = 0; argv[i] && n < (int)sizeof b - 2; i++) n += snprintf(b + n, sizeof b - n, " %s", argv[i]);
	say(b);
	posix_spawn_file_actions_t fa;
	posix_spawn_file_actions_init(&fa);
	if (out) {
		posix_spawn_file_actions_addopen(&fa, 1, out, O_WRONLY | O_CREAT | O_APPEND, 0644);
		posix_spawn_file_actions_adddup2(&fa, 1, 2);
	}
	pid_t pid;
	int r = posix_spawn(&pid, argv[0], &fa, 0, argv, environ);
	posix_spawn_file_actions_destroy(&fa);
	return r ? -1 : pid;
}

// wait up to secs; exit code, or -2 if still running (not killed: a process stuck in the kernel can't be)
static int wait_for(pid_t pid, int secs)
{
	int st = 0;
	for (int t = 0; t <= secs * 4; t++) {
		if (waitpid(pid, &st, WNOHANG) == pid) return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
		usleep(250000);
	}
	return -2;
}

// kernel stackshot (kcdata: all tasks, thread wait info, kext + dyld load info) -> file. Returns size or -errno.
extern int fsctl(const char *, unsigned long, void *, unsigned int);
extern int *__error(void);
extern void *stackshot_config_create(void);
extern int stackshot_config_set_pid(void *, int);
extern int stackshot_config_set_flags(void *, unsigned long long);
extern int stackshot_capture_with_config(void *);
extern void *stackshot_config_get_stackshot_buffer(void *);
extern unsigned int stackshot_config_get_stackshot_size(void *);
extern int stackshot_config_dealloc(void *);
static int take_stackshot(const char *path, int pid)
{
	void *c = stackshot_config_create();
	if (!c) return -1;
	stackshot_config_set_pid(c, -1);
	stackshot_config_set_flags(c, 0x10000 | 0x1000000 | 0x8 | 0x2 | 0x4 | 0x800000);
	int r = stackshot_capture_with_config(c);
	int n = r ? -r : (int)stackshot_config_get_stackshot_size(c);
	if (!r) {
		int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (fd >= 0) { write(fd, stackshot_config_get_stackshot_buffer(c), n); close(fd); }
		if (pid >= 0) ss_show(stackshot_config_get_stackshot_buffer(c), n, pid);
	}
	stackshot_config_dealloc(c);
	char b[160];
	snprintf(b, sizeof b, "stackshot -> %s: %d", path, n); say(b);
	return n;
}


// Print, on the console, the threads of process `pid` from a kcdata stackshot: state, wait event, wait records
// (type, context, owner), kernel and user return addresses. Owners' kernel stacks too. Photo -> symbolize on the Mac.
#define MAXT 4096
static unsigned long long th_id[MAXT], th_task[MAXT], th_wev[MAXT];
static unsigned th_state[MAXT];
static int th_klr_off[MAXT], th_klr_n[MAXT], th_ulr_off[MAXT], th_ulr_n[MAXT];
static unsigned long long tk_id[1024]; static int tk_pid[1024]; static char tk_comm[1024][20];
static char sssum[600];   // compact: mount thread's kernel LRs + first wait owner's, low 36 bits, for NVRAM
static void sum_lrs(const unsigned char *buf, int off, int n, int max)
{
	int l = strlen(sssum);
	for (int j = 0; j < n && j < max && l < (int)sizeof sssum - 12; j++)
		l += snprintf(sssum + l, sizeof sssum - l, " %llx", *(unsigned long long *)(buf + off + 8 * j) & 0xfffffffffULL);
}
static void ss_show(const unsigned char *buf, int len, int pid)
{
	sssum[0] = 0;
	char b[300];
	int nt = 0, nk = 0, cur_t = -1, cur_k = -1, wa = 0, wn = 0;
	static int woffs[512], wcnts[512], wszs[512];
	unsigned long long kc_load = 0;
	int off = 0;
	while (off + 16 <= len) {
		unsigned t = *(unsigned *)(buf + off), sz = *(unsigned *)(buf + off + 4);
		unsigned long long fl = *(unsigned long long *)(buf + off + 8);
		const unsigned char *d = buf + off + 16;
		int doff = off + 16;
		off += 16 + sz;
		if (t == 0xF19158ED) break;
		if (t == 0x13) {
			unsigned ct = *(unsigned *)d;
			if (ct == 0x903 && nk < 1024) { cur_k = nk; tk_id[nk] = fl; tk_pid[nk] = -1; tk_comm[nk][0] = 0; nk++; }
			if (ct == 0x904 && nt < MAXT) { cur_t = nt; th_id[nt] = 0; th_task[nt] = cur_k; th_klr_n[nt] = th_ulr_n[nt] = 0; th_wev[nt] = 0; th_state[nt] = 0; nt++; }
			continue;
		}
		if (t == 0x14) { if (cur_t >= 0 && fl == 0) {} continue; }
		unsigned et = t, cnt = 1;
		if (t >= 0x20 && t <= 0x2f) { et = (unsigned)(fl >> 32); cnt = (unsigned)fl; }
		if (et == 0x905 && cur_k >= 0) {
			tk_pid[cur_k] = *(int *)(d + 84);
			snprintf(tk_comm[cur_k], 20, "%.17s", (const char *)(d + 88));
		} else if (et == 0x906 && cur_t >= 0) {
			th_id[cur_t] = *(unsigned long long *)d; th_wev[cur_t] = *(unsigned long long *)(d + 8);
			th_state[cur_t] = *(unsigned *)(d + 88);
		} else if (et == 0x914 && cur_t >= 0) { th_klr_off[cur_t] = doff; th_klr_n[cur_t] = cnt; }
		else if (et == 0x916 && cur_t >= 0) { th_ulr_off[cur_t] = doff; th_ulr_n[cur_t] = cnt; }
		else if (et == 0x91d && wa < 512 && cnt) { woffs[wa] = doff; wcnts[wa] = cnt; wszs[wa] = (sz - (t & 0xf)) / cnt; wn += cnt; wa++; }
		else if (et == 0x91c && sz >= 8) kc_load = *(unsigned long long *)d;
	}
	snprintf(b, sizeof b, "ss: %d tasks %d threads %d waits, kc load %#llx", nk, nt, wn, kc_load); say(b);
	for (int i = 0; i < nt; i++) {
		int k = (int)th_task[i];
		if (k < 0) continue;
		// pid 0: every mount_apfs and rd17payload (the watcher: posix_spawn itself may be what blocks)
		if (pid ? tk_pid[k] != pid : (strncmp(tk_comm[k], "mount_apfs", 10) && strncmp(tk_comm[k], "rd17payload", 11))) continue;
		int ismnt = !strncmp(tk_comm[k], "mount_apfs", 10);
		snprintf(b, sizeof b, "T %s[%d] tid %#llx state %#x wev %#llx", tk_comm[k], tk_pid[k], th_id[i], th_state[i], th_wev[i]); say(b);
		int n = snprintf(b, sizeof b, " K");
		for (int j = 0; j < th_klr_n[i] && j < 16 && n < 280; j++)
			n += snprintf(b + n, sizeof b - n, " %llx", *(unsigned long long *)(buf + th_klr_off[i] + 8 * j) - kc_load);
		say(b);
		if (!sssum[0] && (pid || ismnt)) {
			snprintf(sssum, sizeof sssum, "st%x wev%llx K", th_state[i], th_wev[i] & 0xfffffffffULL);
			sum_lrs(buf, th_klr_off[i], th_klr_n[i], 14);
		}
		n = snprintf(b, sizeof b, " U");
		for (int j = 0; j < th_ulr_n[i] && j < 10 && n < 280; j++)
			n += snprintf(b + n, sizeof b - n, " %llx", *(unsigned long long *)(buf + th_ulr_off[i] + 8 * j));
		say(b);
		for (int a = 0; a < wa; a++) for (int w = 0; w < wcnts[a]; w++) {
			const unsigned char *r = buf + woffs[a] + w * wszs[a];
			unsigned long long owner = *(unsigned long long *)r, waiter = *(unsigned long long *)(r + 8), ctx = *(unsigned long long *)(r + 16);
			if (waiter != th_id[i]) continue;
			int oi = -1;
			for (int q = 0; q < nt; q++) if (th_id[q] == owner) oi = q;
			snprintf(b, sizeof b, " WAIT type %u ctx %#llx owner %#llx %s[%d]", r[24], ctx, owner,
				oi >= 0 ? tk_comm[th_task[oi]] : "?", oi >= 0 ? tk_pid[th_task[oi]] : -1); say(b);
			if (sssum[0] && (pid || ismnt) && !strstr(sssum, " O ")) {
				int l = strlen(sssum);
				snprintf(sssum + l, sizeof sssum - l, " W%u O %s[%d] K", r[24], oi >= 0 ? tk_comm[th_task[oi]] : "?",
					oi >= 0 ? tk_pid[th_task[oi]] : -1);
				if (oi >= 0) sum_lrs(buf, th_klr_off[oi], th_klr_n[oi], 18);
			}
			if (oi >= 0) {
				n = snprintf(b, sizeof b, "  owner K");
				for (int j = 0; j < th_klr_n[oi] && j < 16 && n < 280; j++)
					n += snprintf(b + n, sizeof b - n, " %llx", *(unsigned long long *)(buf + th_klr_off[oi] + 8 * j) - kc_load);
				say(b);
			}
		}
	}
}

static char sdir[128];   // /mnt8/portdiag/rd17-NN, the fakefs stays mounted for the whole run

// last `n` lines of a text file, on screen
static void show_tail(const char *path, int n)
{
	static char buf[65536];
	int fd = open(path, O_RDONLY);
	if (fd < 0) return;
	off_t sz = lseek(fd, 0, SEEK_END);
	off_t from = sz > (off_t)sizeof buf - 1 ? sz - (off_t)sizeof buf + 1 : 0;
	lseek(fd, from, SEEK_SET);
	int len = read(fd, buf, sizeof buf - 1);
	close(fd);
	if (len <= 0) return;
	buf[len] = 0;
	int cnt = 0, i = len;
	while (i > 0 && cnt <= n) { i--; if (buf[i] == '\n') cnt++; }
	char b[200];
	snprintf(b, sizeof b, "--- tail of %s ---", path); say(b);
	char *p = buf + i + (buf[i] == '\n');
	while (*p) {
		char *e = strchr(p, '\n');
		if (e) *e = 0;
		snprintf(b, sizeof b, "| %.180s", p); say(b);
		if (!e) break;
		p = e + 1;
	}
}

static void save_logs(void)
{
	if (!sdir[0]) { say("fakefs not mounted: logs are only on screen"); return; }
	if (logfd >= 0) fsync(logfd);
	const char *files[] = { "rd17.log", "mount_data.txt", "apfs_migrator.log", "apfs_migrator_verification.log",
		"apfs_migrator_metrics.log", "apfs_migrator_stdout.txt", "find_volumes.txt", "gigalocker.txt",
		"ss1.kcdata", "ss2.kcdata", "ss3.kcdata", 0 };
	for (int i = 0; files[i]; i++) {
		char from[128], to[192];
		snprintf(from, sizeof from, TMP "/%s", files[i]);
		snprintf(to, sizeof to, "%s/%s", sdir, files[i]);
		copy_file(from, to);
	}
	sync();
	say("logs copied to the fakefs");
}

static void list_dir(const char *path, const char *prefix, int max)
{
	char b[512];
	DIR *d = opendir(path);
	if (!d) { snprintf(b, sizeof b, "  (cannot open %s)", path); say(b); return; }
	struct dirent *e;
	int n = 0;
	while ((e = readdir(d)) && n < max) {
		if (prefix && strncmp(e->d_name, prefix, strlen(prefix))) continue;
		snprintf(b, sizeof b, "  %s/%s", path, e->d_name); say(b); n++;
	}
	closedir(d);
}

static void copy_file(const char *from, const char *to)
{
	char buf[4096];
	int in = open(from, O_RDONLY);
	if (in < 0) return;
	int out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (out >= 0) {
		ssize_t r;
		while ((r = read(in, buf, sizeof buf)) > 0) write(out, buf, r);
		fsync(out); close(out);
	}
	close(in);
}

// recursive copy (dirs + regular files; links skipped) for the activation backup. Unreadable files (data protection
// class without the passcode) are just counted as failed.
static int bk_files, bk_fail, bk_dirs;
static void copy_tree(const char *src, const char *dst, int depth)
{
	DIR *d = opendir(src);
	if (!d) return;
	mkdir(dst, 0755); bk_dirs++;
	struct dirent *e;
	char a[1024], b[1024];
	while ((e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		snprintf(a, sizeof a, "%s/%s", src, e->d_name);
		snprintf(b, sizeof b, "%s/%s", dst, e->d_name);
		if (e->d_type == DT_DIR) { if (depth < 12) copy_tree(a, b, depth + 1); }
		else if (e->d_type == DT_REG) {
			int fd = open(a, O_RDONLY);
			if (fd < 0) { bk_fail++; continue; }
			close(fd);
			copy_file(a, b); bk_files++;
		}
	}
	closedir(d);
}
static void mkdirs(const char *path)   // mkdir -p
{
	char t[1024];
	snprintf(t, sizeof t, "%s", path);
	for (char *p = t + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(t, 0755); *p = '/'; }
	mkdir(t, 0755);
}
// activation-related state from Data (mounted read-only at /mnt2) -> <sdir>/backup/<same relative path>
static void backup_activation(void)
{
	if (!sdir[0]) { say("backup: fakefs not mounted, NO BACKUP"); sum("backup: NONE (no fakefs)"); return; }
	char base[256], src[1024], dst[1024];
	snprintf(base, sizeof base, "%s/backup", sdir);
	mkdirs(base);
	const char *rel[] = { "root/Library/Lockdown", "wireless/Library/Preferences", "mobile/Library/FairPlay", "keybags",
		"mobile/Library/Preferences", "root/Library/Preferences", 0 };
	for (int i = 0; rel[i]; i++) {
		snprintf(src, sizeof src, "/mnt2/%s", rel[i]);
		snprintf(dst, sizeof dst, "%s/%s", base, rel[i]);
		char par[1024]; snprintf(par, sizeof par, "%s", dst); char *sl = strrchr(par, '/'); if (sl) { *sl = 0; mkdirs(par); }
		copy_tree(src, dst, 0);
	}
	// containers/Data/System/<uuid>/Library/{activation_records,internal}: the activation record and data_ark
	DIR *d = opendir("/mnt2/containers/Data/System");
	struct dirent *e;
	while (d && (e = readdir(d))) {
		if (e->d_name[0] == '.' || e->d_type != DT_DIR) continue;
		const char *sub[] = { "Library/activation_records", "Library/internal", 0 };
		for (int k = 0; sub[k]; k++) {
			snprintf(src, sizeof src, "/mnt2/containers/Data/System/%s/%s", e->d_name, sub[k]);
			DIR *t = opendir(src);
			if (!t) continue;
			closedir(t);
			snprintf(dst, sizeof dst, "%s/containers/Data/System/%s/%s", base, e->d_name, sub[k]);
			char par[1024]; snprintf(par, sizeof par, "%s", dst); char *sl = strrchr(par, '/'); if (sl) { *sl = 0; mkdirs(par); }
			copy_tree(src, dst, 0);
			char m[400]; snprintf(m, sizeof m, "backup: %s", src); say(m);
		}
	}
	if (d) closedir(d);
	sync();
	char m[160];
	snprintf(m, sizeof m, "backup: %d files, %d dirs, %d unreadable -> %s", bk_files, bk_dirs, bk_fail, base);
	say(m); sum(m);
}

extern int APFSContainerCommitTemporaryCheckpoint(const char *);


// NVRAM breadcrumb: rd17=<accumulated state>. Short: NVRAM is small.
// run 6-10: rd17= never reached the next boot (the hang path never reboots cleanly): commit NVRAM now
static void nv_sync(void)
{
	char *a[] = { "/usr/sbin/nvram", "IONVRAM-FORCESYNCNOW-PROPERTY=rd17", 0 };
	run(a, 20, 0);
}
static void nv_set(const char *var, const char *val)
{
	char arg[720];
	snprintf(arg, sizeof arg, "%s=%s", var, val);
	char *a[] = { "/usr/sbin/nvram", arg, 0 };
	run(a, 20, 0);
	nv_sync();
}

static void nv(const char *add)
{
	int n = strlen(nvstate);
	snprintf(nvstate + n, sizeof nvstate - n, "%s%s", n ? " " : "", add);
	char arg[240];
	snprintf(arg, sizeof arg, "rd17=%s", nvstate);
	char *a[] = { "/usr/sbin/nvram", arg, 0 };
	run(a, 20, 0);
	char *b[] = { "/usr/sbin/nvram", "auto-boot=true", 0 };
	run(b, 20, 0);
	nv_sync();
}

static int is_slice(const char *n)   // diskNsM (not rdisk, not diskNsMsK)
{
	if (strncmp(n, "disk", 4)) return 0;
	const char *p = n + 4;
	if (*p < '0' || *p > '9') return 0;
	while (*p >= '0' && *p <= '9') p++;
	if (*p++ != 's') return 0;
	if (*p < '0' || *p > '9') return 0;
	while (*p >= '0' && *p <= '9') p++;
	return *p == 0;
}

static char xart_dev[32];

// volume name from the APFS superblock, without mounting (apfs.util -p). "" if unknown.
static void vol_name(const char *slice, char *name, int max)
{
	// fsutil convention: probe takes the bare device name and exits -1 (255) = FSUR_RECOGNIZED, name on stdout.
	// Read the output whatever the exit code; try "diskNsM" first, then "/dev/diskNsM".
	char dev[48], out[64], b[128];
	name[0] = 0;
	for (int k = 0; k < 2 && !name[0]; k++) {
		snprintf(dev, sizeof dev, k ? "/dev/%s" : "%s", slice);
		snprintf(out, sizeof out, TMP "/name_%s_%d.txt", slice, k);
		char *a[] = { "/System/Library/Filesystems/apfs.fs/apfs.util", "-p", dev, 0 };
		run(a, 30, out);
		int fd = open(out, O_RDONLY);
		if (fd < 0) continue;
		int n = read(fd, name, max - 1);
		close(fd);
		if (n < 0) n = 0;
		name[n] = 0;
		for (int i = 0; i < n; i++) if (name[i] == '\n' || name[i] == '\r') { name[i] = 0; break; }
		// a usage/error message isn't a name
		if (!strncmp(name, "Usage", 5) || !strncmp(name, "apfs.util", 9) || strlen(name) > 40) {
			snprintf(b, sizeof b, "  probe output not a name: %.60s", name); say(b);
			name[0] = 0;
		}
	}
}

static void find_volumes(void)
{
	char b[256], slices[40][32], names[40][64];
	int ns = 0;
	DIR *d = opendir("/dev");
	struct dirent *e;
	while (d && (e = readdir(d)) && ns < 40)
		if (is_slice(e->d_name) && strncmp(e->d_name, "disk0", 5)) snprintf(slices[ns++], 32, "%s", e->d_name);
	if (d) closedir(d);
	snprintf(b, sizeof b, "%d APFS slices", ns); say(b);
	// 1. names, no mounting (mounting Data before the gigalocker is up hangs in the kernel)
	for (int i = 0; i < ns; i++) {
		vol_name(slices[i], names[i], 64);
		snprintf(b, sizeof b, "  %s = \"%s\"", slices[i], names[i]); say(b);
		if (!strncmp(names[i], "Data", 5) && !data_dev[0]) snprintf(data_dev, 32, "%s", slices[i]);
		if (!strncmp(names[i], "xART", 5) && !xart_dev[0]) snprintf(xart_dev, 32, "%s", slices[i]);
		if (!strncmp(names[i], "User", 5)) have_user = 1;
	}
	// 2. fakefs by content: read-only mounts of everything except Data and xART
	for (int i = 0; i < ns && !fake_dev[0]; i++) {
		if (!strcmp(slices[i], data_dev) || !strcmp(slices[i], xart_dev)) continue;
		int l = strlen(slices[i]);
		if (l >= 2 && slices[i][l - 2] == 's' && slices[i][l - 1] == '2') continue;   // never mount Data (s2) here: it hangs
		if (!strncmp(names[i], "Hardware", 9) || !strncmp(names[i], "Preboot", 8) || !strncmp(names[i], "Update", 7)) continue;
		char dev[48];
		snprintf(dev, sizeof dev, "/dev/%s", slices[i]);
		char *m[] = { "/sbin/mount_apfs", "-o", "ro", dev, "/mnt1", 0 };
		if (run(m, 60, TMP "/find_volumes.txt") != 0) continue;
		if (exists("/mnt1/portdiag")) snprintf(fake_dev, 32, "%s", slices[i]);
		char *um[] = { "/sbin/umount", "/mnt1", 0 };
		run(um, 60, TMP "/find_volumes.txt");
	}
	if (!data_dev[0] && fake_dev[0]) {   // fallback: Data is slice 2 of the fakefs container
		int n = 0;
		while (fake_dev[4 + n] && fake_dev[4 + n] != 's') n++;
		snprintf(data_dev, sizeof data_dev, "disk%.*ss2", n, fake_dev + 4);
		say("Data not identified by name: using slice 2 of the fakefs container");
	}
	snprintf(b, sizeof b, "data=%s xart=%s fake=%s", data_dev[0] ? data_dev : "?", xart_dev[0] ? xart_dev : "?",
		fake_dev[0] ? fake_dev : "?");
	say(b); nv(b);
}

// Watcher, started before the Data mount: heartbeat on screen, stackshots of every mount_apfs/rd17payload at 30 and
// 45 s, summary to NVRAM. Run 11: the payload printed nothing after spawning mount_apfs (and apfs logged no Data
// mount), so the 25 s check in the payload itself never ran: is the payload stuck in posix_spawn, or everything frozen?
static int watcher(void)
{
	// run 12: everything stopped printing ~20-25 s after the Data mount started, so the stackshots come early:
	// 3, 8, 13 and 18 s (one line per second in between so the freeze time is visible)
	char b[200];
	int shots = 0;
	for (int t = 1; t <= 600; t++) {
		sleep(1);
		if (t % 2 == 0 || t > 20) { snprintf(b, sizeof b, "watch: %d s", t); say(b); }
		if (t == 3 || t == 8 || t == 13 || t == 18) {
			snprintf(b, sizeof b, "watch: stackshot %d at %d s (PHOTOGRAPH)", ++shots, t); say(b);
			snprintf(b, sizeof b, TMP "/wss%d.kcdata", shots);
			take_stackshot(b, 0);
			char var[16];
			snprintf(var, sizeof var, "rd17ss%d", shots);
			nv_set(var, sssum[0] ? sssum : "nomount");
		}
	}
	return 0;
}

int main(int argc, char **argv)
{
	char b[512];
	if (argc > 1 && !strcmp(argv[1], "watch")) return watcher();
	if (argc > 1 && !strcmp(argv[1], "noop")) return 0;   // the com.apple.restored_update job slot (v16)
	int gl = -9, idp = -9, xr = -9;
	// launchd (com.apple.rd17, StartInterval 30) may fire again: only the first instance runs
	int lk = open("/private/var/rd17.lock", O_WRONLY | O_CREAT | O_EXCL, 0644);
	if (lk < 0 && exists("/private/var/rd17.lock")) return 0;
	say("================ rd17: apfs_migrator " MODE_NAME " ================");

	char *tmpfs[] = { "/sbin/mount_tmpfs", "-s", "67108864", TMP, 0 };
	run(tmpfs, 20, 0);
	logfd = open(TMP "/rd17.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
	say("rd17 log started");

	nv("start");
	// with -restore the storage publishes later (restored: "Waiting for NAND service to publish", AppleNANDStatus
	// "Ready", "NAND initialized. Waiting for devnode."): wait up to 5 min for the APFS container's first volume
	say("--- waiting for storage (/dev/disk1s1) ---");
	for (int t = 0; t < 300 && !exists("/dev/disk1s1"); t++) {
		if (t % 10 == 0) {
			snprintf(b, sizeof b, "  %d s: disk0 %s, disk1 %s, disk1s1 %s", t, exists("/dev/disk0") ? "yes" : "no",
				exists("/dev/disk1") ? "yes" : "no", exists("/dev/disk1s1") ? "yes" : "no");
			say(b);
		}
		sleep(1);
	}
	sleep(2);   // let the other slices publish
	say("--- APFS devices ---");
	list_dir("/dev", "disk", 64);
	find_volumes();
	char ddev[48], rdev[48], fdev[48];
	snprintf(ddev, sizeof ddev, "/dev/%s", data_dev);
	snprintf(rdev, sizeof rdev, "/dev/r%s", data_dev);
	snprintf(fdev, sizeof fdev, "/dev/%s", fake_dev);

	// fakefs first, kept mounted: logs survive even if a later step hangs in the kernel
	char *mnt_fake[] = { "/sbin/mount_apfs", fdev, "/mnt8", 0 };
	if (fake_dev[0] && run(mnt_fake, 60, TMP "/find_volumes.txt") == 0) {
		mkdir("/mnt8/portdiag", 0755);
		for (int i = 0; i < 100; i++) {
			snprintf(sdir, sizeof sdir, "/mnt8/portdiag/rd17-%02d", i);
			if (!exists(sdir)) break;
		}
		mkdir(sdir, 0755);
		say(sdir);
		save_logs();
	} else {
		sdir[0] = 0;
		nv("nofake");
	}

	if (!data_dev[0] || !exists(ddev)) {
		say("Data volume not found: not running apfs_migrator");
		nv("nodata");
		goto out;
	}

	say("--- xART + init_data_protection + gigalocker (the OS: mount-phase-1, data-protection, mount-phase-2) ---");
	if (xart_dev[0]) {
		char xdev[48];
		snprintf(xdev, sizeof xdev, "/dev/%s", xart_dev);
		char *mx[] = { "/sbin/mount_apfs", xdev, "/mnt7", 0 };
		xr = run(mx, 60, TMP "/gigalocker.txt");
		if (xr == 0) {
			list_dir("/mnt7", 0, 20);
			// run 16: xART stayed busy after --gigalocker-shutdown (init_data_protection's normal-boot setup, incl. the
			// xART OS UUID). restored's ramrod_init_gigalocker only runs `seputil --gigalocker-init`; the SEP is already
			// running (preloaded by pongo, "SEP firmware preloaded in memory"). init_data_protection only as a fallback.
			char *gi[] = { "/usr/libexec/seputil", "--gigalocker-init", 0 };
			gl = run(gi, 120, 0);
			{ char t[64]; snprintf(t, sizeof t, "gigalocker-init rc %d", gl); sum(t); }
			if (gl != 0) {
				say("--gigalocker-init failed: falling back to init_data_protection (xART may then stay busy)");
				char *idpa[] = { "/usr/libexec/init_data_protection", 0 };
				idp = run(idpa, 120, 0);
				{ char t[64]; snprintf(t, sizeof t, "init_data_protection (fallback) rc %d", idp); sum(t); }
			} else idp = 0;   // the gate below: gigalocker is up
		}
	} else {
		say("no xART volume found");
	}
	snprintf(b, sizeof b, "xmnt=%d idp=%d gl=%d", xr, idp, gl); nv(b);
	save_logs();
	// run 13 (stock SEP): init_data_protection rc 0 ("Gigalocker initialization completed" itself, also run by launchd at
	// load), then the extra --gigalocker-init asserted (gigalocker.cpp:294, already initialized) -> rc 1. Only idp gates.
	if (idp != 0) {
		say("init_data_protection failed: NOT touching Data");
		goto out;
	}
	if (gl != 0) say("extra --gigalocker-init failed (already initialized by init_data_protection): continuing");

	say("--- mount Data read-only; if it hangs: stackshots, logs, no migrator ---");
	// restored's preload_and_create_media_keys mounts Data with `mount_apfs -R -o rdonly` (0x100040580; -R = apfs mount flag
	// 0x2). Run 18 (plain -o ro): the real split failed at APFS_IOUC_VOLUME_CREATE_KEYBAG_ONLY with ENOENT.
	char *mnt_data[] = { "/sbin/mount_apfs", "-R", "-o", "rdonly", ddev, "/mnt2", 0 };
	char *wa[] = { "/usr/local/bin/rd17payload", "watch", 0 };
	pid_t wp = run_bg(wa, 0);
	pid_t mp = run_bg(mnt_data, TMP "/mount_data.txt");
	say("mount_apfs spawned (posix_spawn returned)");
	int mrc = mp > 0 ? wait_for(mp, 25) : -1;
	if (mrc == -2) {
		// run 6: once this mount hangs, writes to the fakefs (same container) never land and NVRAM doesn't persist,
		// so the result goes to the screen only: the stuck mount_apfs threads, decoded from a stackshot.
		say("Data mount still running after 25 s: stackshot of mount_apfs (PHOTOGRAPH the lines below)");
		nv("mnt=hung");
		take_stackshot(TMP "/ss1.kcdata", mp);
		nv_set("rd17ss", sssum[0] ? sssum : "empty");
		sleep(15);
		say("---- second stackshot, 15 s later ----");
		take_stackshot(TMP "/ss2.kcdata", mp);
		say("Data mount hung: not running apfs_migrator. Rebooting in 5 min (force-reboot after the photo is fine)");
		sleep(300);
		reboot(4);   // RB_NOSYNC: a sync could block behind the stuck mount
		return 0;
	}
	if (wp > 0) { kill(wp, 9); waitpid(wp, 0, 0); }
	snprintf(b, sizeof b, "mnt=%d", mrc); nv(b);
	{ char t[64]; snprintf(t, sizeof t, "Data mount rc %d", mrc); sum(t); }
	if (mrc == 0) {
		list_dir("/mnt2", 0, 40);
#ifdef REAL_SPLIT
		backup_activation();
#endif
		// restored_update (sub_100041bb4): fsctl(<Data mount>, APFS_FSCTL_UNMOUNT_CRYPTO_HINT 0x80014a22, &(u8)1, 0) before the
		// unmount keeps the Data keys loaded for apfs_migrator (run 14 unmount said "will no longer be accessible")
		unsigned char one = 1;
		int fr = fsctl("/mnt2", 0x80014a22UL, &one, 0);
		snprintf(b, sizeof b, "APFS_FSCTL_UNMOUNT_CRYPTO_HINT on /mnt2: %d errno %d", fr, fr ? *__error() : 0); say(b); sum(b);
		// v20: before a split restored makes a SECOND hint call with hints = 4 (restored_preload_and_create_media_keys(..., 1)
		// -> sub_1000419e0 -> sub_100041bb4 "Calling APFS_FSCTL_UNMOUNT_CRYPTO_HINT with hints:%d"). Without it the kernel's
		// VolumeCreateAttachKeybag (IOUC 0x3f, flag 1) finds Data's key "not pre-loaded" -> 0xc002/ENOENT (runs 18-19).
		unsigned char hints = 4;
		fr = fsctl("/mnt2", 0x80014a22UL, &hints, 0);
		snprintf(b, sizeof b, "CRYPTO_HINT hints:4 on /mnt2: %d errno %d", fr, fr ? *__error() : 0); say(b); sum(b);
		snprintf(b, sizeof b, "hint4=%d", fr); nv(b);
		char *um[] = { "/sbin/umount", "/mnt2", 0 };
		run(um, 60, TMP "/mount_data.txt");
	} else {
		say("Data mount failed: not running apfs_migrator");
		goto out;
	}
	save_logs();

	// run 14: apfs_migrator rc 16: "Container is already loaded with temp_xp_enable 0 but requested to be 1, refusing" ->
	// no volume of the container may be mounted: unmount the fakefs (logs stay in the tmpfs) and xART first
	say("--- unmounting the fakefs and xART so apfs_migrator can load the container with a temporary checkpoint ---");
	{
		char *u8[] = { "/sbin/umount", "/mnt8", 0 };
		if (sdir[0] && run(u8, 60, 0) != 0) { char *u8f[] = { "/sbin/umount", "-f", "/mnt8", 0 }; run(u8f, 60, 0); }
		// restored force_unmount_partition(xART): ramrod_shutdown_gigalocker (seputil --gigalocker-shutdown) first, then a
		// plain unmount with retries. Run 15: `umount -f /mnt7` without the shutdown hung (gigalocker keeps the .gl open).
		if (xr == 0) {
			char *gs[] = { "/usr/libexec/seputil", "--gigalocker-shutdown", 0 };
			run(gs, 60, TMP "/gigalocker.txt");
			gl = idp = -1;   // shut down: don't repeat at the end
			char *u7[] = { "/sbin/umount", "/mnt7", 0 };
			int ur = -1;
			for (int i = 0; i < 10 && ur != 0; i++) {
				ur = run(u7, 30, 0);
				if (ur != 0) {
					if (i == 4) run(gs, 60, TMP "/gigalocker.txt");   // a second shutdown halfway
					sleep(3);
				}
			}
			if (ur == 0) { xr = -1; sum("xART unmounted"); }
			else { say("xART still busy after 10 tries: apfs_migrator will likely refuse (EBUSY)"); sum("xART STILL BUSY"); }
		}
		char *mnt[] = { "/sbin/mount", 0 };
		run(mnt, 30, 0);
	}

#ifdef REAL_SPLIT
	if (have_user) {
		say("a \"User\" volume already exists: the split was already done. NOT running apfs_migrator again");
		sum("User volume exists: migrator NOT run");
		goto out;
	}
	if (!bk_files) {
		say("the activation backup copied nothing: NOT splitting");
		sum("no backup: migrator NOT run");
		goto out;
	}
#endif
	say("--- apfs_migrator " MODE_NAME " ---");
	char *mig[] = { "/System/Library/Filesystems/apfs.fs/apfs_migrator",
#ifndef REAL_SPLIT
		"-n",
#endif
		"-o", "createtmpcp", "-v",
		"-l", TMP "/apfs_migrator.log", "-p", TMP "/apfs_migrator_verification.log",
		"-m", TMP "/apfs_migrator_metrics.log", "-t", "3600", rdev, 0 };
	int rc = run(mig, 3700, TMP "/apfs_migrator_stdout.txt");
	snprintf(b, sizeof b, "apfs_migrator " MODE_NAME " finished: rc %d (%s)", rc, rc == 0 ? "SUCCESS" : "FAILED");
	say(b); sum(b);
#ifdef REAL_SPLIT
	// restored: APFSContainerCommitTemporaryCheckpoint(<container node>) after a successful split. Not committed = the next
	// normal mount ignores the temporary checkpoint (as after the dry run), i.e. the split is dropped.
	if (rc == 0) {
		char cdev[48], rcdev[48];
		int n = (int)(strchr(data_dev + 4, 's') - (data_dev + 4));
		snprintf(cdev, sizeof cdev, "/dev/disk%.*s", n, data_dev + 4);
		snprintf(rcdev, sizeof rcdev, "/dev/rdisk%.*s", n, data_dev + 4);
		int cr = APFSContainerCommitTemporaryCheckpoint(cdev);
		snprintf(b, sizeof b, "APFSContainerCommitTemporaryCheckpoint(%s) = %d", cdev, cr); say(b); sum(b);
		if (cr != 0) {
			cr = APFSContainerCommitTemporaryCheckpoint(rcdev);
			snprintf(b, sizeof b, "APFSContainerCommitTemporaryCheckpoint(%s) = %d", rcdev, cr); say(b); sum(b);
		}
		snprintf(b, sizeof b, "commit=%d", cr); nv(b);
		say("--- volumes after the split ---");
		for (int i = 1; i <= 12; i++) {
			char sl[32], nm[64];
			snprintf(sl, sizeof sl, "disk%.*ss%d", n, data_dev + 4, i);
			char dp[48]; snprintf(dp, sizeof dp, "/dev/%s", sl);
			if (!exists(dp)) continue;
			vol_name(sl, nm, sizeof nm);
			snprintf(b, sizeof b, "  %s = \"%s\"", sl, nm); say(b); sum(b);
		}
	} else say("migrator failed: NOT committing (the split is dropped at the next mount)");
#endif
	snprintf(b, sizeof b, "mig=%d", rc); nv(b);
	show_tail(TMP "/apfs_migrator_stdout.txt", 20);
	show_tail(TMP "/apfs_migrator.log", 25);
	if (sdir[0]) {   // the fakefs back, for the logs
		char *mf[] = { "/sbin/mount_apfs", fdev, "/mnt8", 0 };
		if (run(mf, 60, 0) != 0) { say("fakefs remount failed: logs only on screen"); sdir[0] = 0; }
	}

out:
	if (gl == 0 || idp == 0) {   // gigalocker is up if either initialized it
		char *gs[] = { "/usr/libexec/seputil", "--gigalocker-shutdown", 0 };
		run(gs, 60, TMP "/gigalocker.txt");
	}
	if (xr == 0) { char *ux[] = { "/sbin/umount", "/mnt7", 0 }; run(ux, 60, TMP "/gigalocker.txt"); }
	save_logs();
	if (sdir[0]) {
		char *um[] = { "/sbin/umount", "/mnt8", 0 };
		run(um, 60, 0);
		nv("saved");
	}
	sync();
	say("================ SUMMARY (photograph this) ================");
	{
		char *p = summary;
		while (*p) { char *e = strchr(p, '\n'); if (e) *e = 0; say(p); if (!e) break; p = e + 1; }
	}
	show_tail(TMP "/apfs_migrator_stdout.txt", 8);
	say("================ rd17 done: rebooting in 30 s ================");
	sleep(30);   // v21: was 5 min (user: 30 s is enough)
	sync();
	reboot(0);
	return 0;
}
