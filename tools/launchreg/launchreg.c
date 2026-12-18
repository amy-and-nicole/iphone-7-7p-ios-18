// launchreg (iPhone 7 / 7 Plus iOS 17 port): register launchd services that aren't in the signed
// /System/Library/xpc/launchd.plist (iOS 17 launchd ignores loose plists in LaunchDaemons/LaunchAngels and refuses to
// bootstrap a /System path that isn't in that cache). Used for the SE 2's momentsd + MomentsUIService (Journal).
//
// rc.d (no launchd bootstrap port there, binpack launchctl crashes) can't do it, so rc.d/launchreg.sh puts this binary
// at /usr/libexec/fseventsd (root, KeepAlive, launchctl bootstrap allowed from its context) with the real one at
// fseventsd.real, and kills fseventsd. launchd respawns us with its bootstrap port. We double-fork a worker, then move
// fseventsd.real back and exec it at once (fseventsd is down for a moment only). The worker, reparented to launchd,
// waits until the target domain exists (user/501 appears after boot) and runs
//   /cores/binpack/bin/launchctl bootstrap <domain> <plist>
// for each "<domain> <plist>" line of /usr/share/launchreg/launchreg.cmd. Log: /var/root/launchreg.log.
#include <stddef.h>
extern int posix_spawn(int *, const char *, void *, void *, char *const[], char *const[]);
extern int waitpid(int, int *, int);
extern int rename(const char *, const char *);
extern int execve(const char *, char *const[], char *const[]);
extern int open(const char *, int, ...);
extern int read(int, void *, size_t);
extern int write(int, const void *, size_t);
extern int close(int);
extern int dup2(int, int);
extern int snprintf(char *, size_t, const char *, ...);
extern size_t strlen(const char *);
extern void sync(void);
extern int fork(void);
extern int setsid(void);
extern void _exit(int);
extern unsigned sleep(unsigned);

// iOS 18: launchd refuses bootstraps into user/501 (where "system" jobs land) from the binpack launchctl ("Caller not
// allowed to perform action", even as root or mobile); a copy re-signed with more com.apple.private.xpc.* entitlements
// works (PORT_LOG 2026-12-10 "Watch from the SE 2's 18"). run.tool puts it at LC18 when it installs the Watch app.
#define LC17 "/cores/binpack/bin/launchctl"
#define LC18 "/usr/share/launchreg/launchctl"
static char *LC = LC17;
extern int access(const char *, int);
static char **env;
static int lg = -1;
static void logs(const char *s) { if (lg >= 0) write(lg, s, strlen(s)); }

static int run(char *const av[]) {
	int pid = 0, st = -1;
	if (posix_spawn(&pid, av[0], 0, 0, av, env) != 0) return -1;
	waitpid(pid, &st, 0);
	return st;
}

static void worker(void) {
	static char cmds[16384], b[700];
	lg = open("/var/root/launchreg.log", 0x209 /* O_WRONLY|O_CREAT|O_APPEND */, 0644);
	if (lg >= 0) { dup2(lg, 1); dup2(lg, 2); }
	int fd = open("/usr/share/launchreg/launchreg.cmd", 0), n = 0;
	if (fd >= 0) { n = read(fd, cmds, sizeof cmds - 1); close(fd); }
	if (n < 0) n = 0;
	cmds[n] = 0;
	if (access(LC18, 1) == 0) LC = LC18;
	snprintf(b, sizeof b, "launchreg: start (%s)\n", LC); logs(b);
	for (char *line = cmds; *line; ) {
		char *end = line; while (*end && *end != '\n') end++;
		char nl = *end; *end = 0;
		char *dom = line, *pl = line;
		while (*pl && *pl != ' ') pl++;
		if (*pl && *line != '#') {
			*pl++ = 0;
			char *pr[] = { LC, "print", dom, 0 };
			int t = 0, nul = open("/dev/null", 1);
			if (nul >= 0) { dup2(nul, 1); dup2(nul, 2); }              // launchctl print dumps the whole domain
			while (run(pr) != 0 && t < 180) { sleep(2); t += 2; }      // wait for the domain (up to 3 min)
			if (lg >= 0) { dup2(lg, 1); dup2(lg, 2); }
			if (nul >= 0) close(nul);
			char *bs[] = { LC, "bootstrap", dom, pl, 0 };
			int st = run(bs);
			snprintf(b, sizeof b, "launchreg: bootstrap %s %s -> 0x%x (waited %ds)\n", dom, pl, st, t); logs(b);
		}
		line = nl ? end + 1 : end;
	}
	logs("launchreg: done\n");
	_exit(0);
}

int main(int argc, char **argv, char **envp) {
	static char real[1100];
	env = envp;
	int pid = fork();
	if (pid == 0) {                                // child: detach, fork the worker, exit (worker -> launchd)
		setsid();
		if (fork() == 0) worker();
		_exit(0);
	}
	if (pid > 0) { int st; waitpid(pid, &st, 0); }
	snprintf(real, sizeof real, "%s.real", argv[0]);
	if (rename(real, argv[0]) != 0) return 1;     // no <path>.real: never exec ourselves in a loop
	sync();
	execve(argv[0], argv, envp);
	return 1;
}
