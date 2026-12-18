// locspoof: make locationd (only) see another iPhone model, like the iOS 16 port's iPhone 8 spoof, but per-process
// (camfix-style weak LC_LOAD_DYLIB in /usr/libexec/locationd). Interposes:
//   MGIsDeviceOfType(const uint8_t digest[20])  -> true only for the target's digest
//   MGGetProductType()                           -> target's product value
//   MGCopyAnswer("ProductType"/"HWModelStr")     -> target strings
//   sysctlbyname hw.machine/hw.product/hw.model/hw.target -> target strings
//   MGCopyAnswer/MGGetBoolAnswer("contains-cellular-radio") -> false (v2: as the SE 2, locationd otherwise waits
//   forever on the Intel baseband through libARI/libICEClient; the modem isn't up under 17)
// Device table: libMobileGestalt 17.7 (21H16) 0x1a0216d80, 0x1aa rows x 32 B {sha1[20], ..., +0x18 product value},
// rows sorted by board name (row 28 = D101, this phone). Target chosen by /private/var/db/locspoof (one word:
// ipad7 | se2 | iphone8 | off); default se2, iphone8 on the Qualcomm D10/D11. syslog: "locspoof: ...".
#include <stdint.h>
#include <stddef.h>
typedef const void *CFTypeRef;
extern int memcmp(const void *, const void *, size_t);
extern int strcmp(const char *, const char *);
extern size_t strlen(const char *);
extern void *memcpy(void *, const void *, size_t);
extern int open(const char *, int, ...);
extern long read(int, void *, size_t);
extern int close(int);
extern int sysctlbyname(const char *, void *, size_t *, void *, size_t);
extern void syslog(int, const char *, ...) __asm("_syslog");
extern long write(int, const void *, size_t);
struct lsigaction { void (*h)(int, void *, void *); uint32_t mask; int flags; };
extern int sigaction(int, const struct lsigaction *, struct lsigaction *);
extern intptr_t _dyld_get_image_vmaddr_slide(uint32_t);
extern uint32_t _dyld_image_count(void);
extern const char *_dyld_get_image_name(uint32_t);
extern char *strstr(const char *, const char *);
extern int MGIsDeviceOfType(const uint8_t *);
extern uint64_t MGGetProductType(void);
extern CFTypeRef MGCopyAnswer(CFTypeRef, CFTypeRef);
extern int MGGetBoolAnswer(CFTypeRef);
extern const CFTypeRef kCFBooleanFalse;
extern CFTypeRef CFStringCreateWithCString(CFTypeRef, const char *, uint32_t);
extern int CFStringGetCString(CFTypeRef, char *, long, uint32_t);
extern long CFGetTypeID(CFTypeRef);
extern long CFStringGetTypeID(void);

struct target { const char *tag, *product, *model; uint8_t digest[20]; uint64_t pt; };
static const struct target targets[] = {
    { "se2", "iPhone12,8", "D79AP",
      { 0xc4,0x59,0xfd,0xb0,0xee,0xf4,0x55,0x58,0x8d,0xbc,0x6f,0x58,0x7c,0x20,0xa5,0x37,0x27,0x92,0xbb,0xf8 }, 0x80bb21e1 },
    { "ipad7", "iPad7,11", "J171AP",
      { 0x4d,0x01,0x3e,0x8f,0xae,0x97,0x6e,0x61,0xa7,0xb3,0xb6,0x9c,0xdb,0x5a,0x01,0x5f,0xa7,0xff,0x04,0xbb }, 0xd9472b31 },
    { "iphone8", "iPhone10,1", "D20AP",
      { 0xa9,0xb0,0x14,0xbc,0x70,0xd7,0xa9,0x91,0xa4,0xdb,0x2d,0x1a,0x54,0x15,0x62,0x86,0x44,0x26,0xb3,0x18 }, 0x89cccc92 },
};
static const struct target *T;   // NULL = off (pass through)
static int diag_on(void);
static void hook_spulib(void);
static const char *visit_fmt;


// Diagnostic: on SIGSEGV/SIGBUS, append to /private/var/db/locspoof.crash the pc and,
// for each register x0-x28 that points at a C++ object, its vtable and typeinfo name. Then re-fault.
static int cfd = -1;
static void wr(const char *s) { write(cfd, s, strlen(s)); }
static void hx(uint64_t v) { char b[19]; b[0]='0'; b[1]='x'; for (int i = 0; i < 16; i++) b[2+i] = "0123456789abcdef"[(v >> (60 - 4*i)) & 15]; b[18]=0; wr(b); }
static int plausible(uint64_t p) { return p > 0x100000000ULL && p < 0x800000000000ULL && !(p & 7); }
static uint64_t x0slide(void) { return 0; }
static void segv(int sig, void *info, void *uc) {
    struct lsigaction d = { 0, 0, 0 }; sigaction(11, &d, 0); sigaction(10, &d, 0);
    cfd = open("/private/var/db/locspoof.crash", 1 | 0x200 | 0x8, 0644);
    if (cfd < 0) return;
    uint64_t slide = x0slide();
    uint64_t *mc = *(uint64_t **)((char *)uc + 0x30);
    uint64_t *x = mc + 2;
    wr("crash target="); wr(T ? T->tag : "off"); wr(" pc(unslid)="); hx(x[32] - slide); wr("\n");
    for (int r = 0; r <= 28; r++) {
        uint64_t o = x[r]; if (!plausible(o)) continue;
        uint64_t vt = *(uint64_t *)o; if (!plausible(vt)) continue;
        wr(" x"); { char rb[3] = { (char)('0' + r / 10), (char)('0' + r % 10), 0 }; wr(rb); } wr(" obj="); hx(o); wr(" vt="); hx(vt - slide); wr("\n");
        uint64_t ti = *(uint64_t *)(vt - 8); if (!plausible(ti)) continue;
        uint64_t nm = *(uint64_t *)(ti + 8); if (!plausible(nm & 0x7fffffffffffffffULL)) continue;
        const char *n = (const char *)(nm & 0x7fffffffffffffffULL);
        int ok = 1; for (int i = 0; i < 4; i++) if (n[i] < 0x20 || n[i] > 0x7e) ok = 0;
        if (!ok) continue;
        wr(" x"); char rb[3] = { (char)('0' + r / 10), (char)('0' + r % 10), 0 }; wr(rb);
        wr(" vt(unslid)="); hx(vt - slide); wr(" "); wr(n); wr("\n");
    }
    close(cfd);
}

__attribute__((constructor)) static void locspoof_init(void) {
    { struct lsigaction a = { segv, 0, 0x40 }; sigaction(11, &a, 0); sigaction(10, &a, 0); }
    char buf[32] = { 0 };
    int fd = open("/private/var/db/locspoof", 0);
    if (fd >= 0) { long n = read(fd, buf, sizeof buf - 1); close(fd); if (n < 0) n = 0; buf[n] = 0; }
    for (char *p = buf; *p; p++) if (*p == '\n' || *p == ' ' || *p == '\r') { *p = 0; break; }
    // default: se2 (Intel modem, like the D101/D111) or, on the Qualcomm D10/D11, iphone8 (D20: the same Mav16 modem).
    // The SE 2 identity makes locationd start its Intel baseband client (CLIceController -> libARI), whose registration
    // waits forever on a Qualcomm phone: locationd then answers no client and Maps/Compass hang at launch.
    T = &targets[0];
    { char hm[32] = { 0 }; size_t l = sizeof hm - 1;   // real board: our own sysctlbyname call is not interposed
      if (!sysctlbyname("hw.model", hm, &l, 0, 0) && (!strcmp(hm, "D10AP") || !strcmp(hm, "D11AP"))) T = &targets[2]; }
    if (buf[0]) {
        T = NULL;
        for (unsigned i = 0; i < sizeof targets / sizeof *targets; i++) if (!strcmp(buf, targets[i].tag)) T = &targets[i];
    }
    syslog(5, "locspoof v4: target %s (contains-cellular-radio=false), spudiag %d", T ? T->tag : "off", diag_on());
    if (diag_on()) {
        // locationd 17.7 (21H16): the visit() failure format string, unslid 0x10205e1c7
        for (uint32_t i = 0; i < _dyld_image_count(); i++) {
            const char *nm = _dyld_get_image_name(i);
            if (!nm || !strstr(nm, "/usr/libexec/locationd")) continue;
            const char *f = (const char *)(0x10205e1c7ULL + (uint64_t)_dyld_get_image_vmaddr_slide(i));
            if (!memcmp(f, "CMMotionCoprocessorReply::visit() type", 38)) visit_fmt = f;
        }
        syslog(5, "spudiag: visit fmt %s", visit_fmt ? "found" : "NOT found");
    }
    // always: the iOS 15 AOP rejects some iOS 17 command sizes (e.g. configure 0x06 65 -> 54); without the size probe
    // the motion coprocessor is never configured and locationd gets no compass/device-motion data
    hook_spulib();
}

static int my_MGIsDeviceOfType(const uint8_t *d) {
    if (!T) return MGIsDeviceOfType(d);
    return d && !memcmp(d, T->digest, 20);
}
static uint64_t my_MGGetProductType(void) { return T ? T->pt : MGGetProductType(); }
static CFTypeRef my_MGCopyAnswer(CFTypeRef key, CFTypeRef opts) {
    if (T && key && CFGetTypeID(key) == CFStringGetTypeID()) {
        char k[64];
        if (CFStringGetCString(key, k, sizeof k, 0x08000100)) {
            if (!strcmp(k, "ProductType")) return CFStringCreateWithCString(0, T->product, 0x08000100);
            if (!strcmp(k, "HWModelStr")) return CFStringCreateWithCString(0, T->model, 0x08000100);
            if (!strcmp(k, "contains-cellular-radio")) return kCFBooleanFalse;   // CF booleans are immortal
        }
    }
    return MGCopyAnswer(key, opts);
}
static int my_MGGetBoolAnswer(CFTypeRef key) {
    if (T && key && CFGetTypeID(key) == CFStringGetTypeID()) {
        char k[64];
        if (CFStringGetCString(key, k, sizeof k, 0x08000100) && !strcmp(k, "contains-cellular-radio")) return 0;
    }
    return MGGetBoolAnswer(key);
}
static int my_sysctlbyname(const char *name, void *old, size_t *oldlen, void *nw, size_t nwlen) {
    const char *v = 0;
    if (T && name && !nw) {
        if (!strcmp(name, "hw.machine") || !strcmp(name, "hw.product")) v = T->product;
        else if (!strcmp(name, "hw.model") || !strcmp(name, "hw.target")) v = T->model;
    }
    if (!v) return sysctlbyname(name, old, oldlen, nw, nwlen);
    size_t n = strlen(v) + 1;
    if (!oldlen) return -1;
    if (old) { if (*oldlen < n) { *oldlen = n; return -1; } memcpy(old, v, n); }
    *oldlen = n;
    return 0;
}


// ---- spudiag (v3): enabled when /private/var/db/spudiag exists. Logs (syslog "spudiag: ...") every distinct
// (first byte, length) of IOHID vendor-defined event data (AOP motion replies) with a hex dump, and IOConnect calls
// (AppleSPULib commands) with selector, input struct and result: the first 300 and every failure.
typedef uint32_t kern_return_t;
extern int access(const char *, int);
extern int snprintf(char *, size_t, const char *, ...);
typedef struct { uint32_t o; } os_unfair_lock;
extern void os_unfair_lock_lock(os_unfair_lock *);
extern void os_unfair_lock_unlock(os_unfair_lock *);
extern void IOHIDEventGetVendorDefinedData(const void *ev, uint8_t **data, long *len);
extern kern_return_t IOConnectCallMethod(uint32_t, uint32_t, const uint64_t *, uint32_t, const void *, size_t, uint64_t *, uint32_t *, void *, size_t *);
extern kern_return_t IOConnectCallStructMethod(uint32_t, uint32_t, const void *, size_t, void *, size_t *);
extern kern_return_t IOConnectCallScalarMethod(uint32_t, uint32_t, const uint64_t *, uint32_t, uint64_t *, uint32_t *);
static int diag = -1;
static os_unfair_lock dlk;
static int ncalls;
static struct { uint8_t t; uint16_t l; uint32_t n; } seen[512];
static int nseen;
static int diag_on(void) { if (diag < 0) diag = access("/private/var/db/spudiag", 0) == 0; return diag; }
static void hexs(char *o, size_t cap, const uint8_t *p, size_t n) {
    size_t k = 0; if (n > 112) n = 112;
    for (size_t i = 0; i < n && k + 3 < cap; i++) { o[k++] = "0123456789abcdef"[p[i] >> 4]; o[k++] = "0123456789abcdef"[p[i] & 15]; if ((i & 3) == 3) o[k++] = ' '; }
    o[k] = 0;
}
// Device-motion fix: the iOS 15 AOP's device-motion report (type 2) is 88 bytes; iOS 17's is 100, the same first 88 bytes
// (flags, u64, mag field 0x10, quaternion 0x1c, rotation rate 0x2c, gravity 0x38, mag bias 0x4c) plus three floats at
// 0x58-0x63. locationd drops anything not exactly 100 bytes ("Bad device motion report"), so hand it a padded copy.
// (Motion-coprocessor replies also start with 2 but are 72 bytes and pass through.)
static uint8_t dmring[64][104];
static uint32_t dmidx;
static void my_IOHIDEventGetVendorDefinedData(const void *ev, uint8_t **data, long *len) {
    IOHIDEventGetVendorDefinedData(ev, data, len);
    if (data && *data && len && *len == 88 && (*data)[0] == 2) {
        uint8_t *b = dmring[__atomic_fetch_add(&dmidx, 1, __ATOMIC_RELAXED) & 63];
        memcpy(b, *data, 88);
        for (int i = 88; i < 100; i++) b[i] = 0;
        *data = b; *len = 100;
        return;
    }
    // Compass calibration (motion-coprocessor reply type 24): iOS 15 AOP 77 bytes, iOS 17 89. iOS 17 inserted the
    // 12-byte pose vec3 at 0x29 (after bias 0x05, biasEstVar 0x11, scale 0x1d); quality/cost/coverage/earthDiffRatio/
    // planarity and the four temperatures move from 0x29 to 0x35.
    if (data && *data && len && *len == 77 && (*data)[0] == 24) {
        uint8_t *b = dmring[__atomic_fetch_add(&dmidx, 1, __ATOMIC_RELAXED) & 63];
        memcpy(b, *data, 0x29);
        for (int i = 0x29; i < 0x35; i++) b[i] = 0;
        memcpy(b + 0x35, *data + 0x29, 77 - 0x29);
        *data = b; *len = 89;
        return;
    }
    if (!diag_on() || !data || !*data || !len || *len <= 0) return;
    uint8_t t = (*data)[0]; uint16_t l = (uint16_t)*len; int i, newone = 0; uint32_t n = 0;
    os_unfair_lock_lock(&dlk);
    for (i = 0; i < nseen; i++) if (seen[i].t == t && seen[i].l == l) break;
    if (i == nseen && nseen < 512) { seen[nseen].t = t; seen[nseen].l = l; seen[nseen].n = 0; nseen++; newone = 1; }
    if (i < 512) n = ++seen[i].n;
    os_unfair_lock_unlock(&dlk);
    if (newone || n == 100 || n == 10000) {
        char h[300]; hexs(h, sizeof h, *data, (size_t)*len);
        syslog(5, "spudiag: vd type %u len %u n %u: %s", t, l, n, h);
    }
}
static void logcall(const char *k, uint32_t sel, const void *in, size_t inn, const uint64_t *sc, uint32_t scn, kern_return_t kr, const void *out, size_t outn) {
    int c; os_unfair_lock_lock(&dlk); c = ++ncalls; os_unfair_lock_unlock(&dlk);
    if (c > 300 && kr == 0) return;
    char h[200], h2[200], s[80] = "";
    hexs(h, sizeof h, (const uint8_t *)in, in ? inn : 0);
    hexs(h2, sizeof h2, (const uint8_t *)out, out ? outn : 0);
    if (sc && scn) snprintf(s, sizeof s, " sc0 0x%llx n%u", (unsigned long long)sc[0], scn);
    syslog(5, "spudiag: %s #%d sel %u kr 0x%x%s in[%zu] %s out[%zu] %s", k, c, sel, kr, s, inn, h, outn, h2);
}
static kern_return_t my_IOConnectCallMethod(uint32_t c, uint32_t sel, const uint64_t *in, uint32_t inc, const void *is, size_t isc, uint64_t *out, uint32_t *outc, void *os, size_t *osc) {
    kern_return_t kr = IOConnectCallMethod(c, sel, in, inc, is, isc, out, outc, os, osc);
    if (diag_on()) logcall("call", sel, is, isc, in, inc, kr, os, osc ? *osc : 0);
    return kr;
}
static kern_return_t my_IOConnectCallStructMethod(uint32_t c, uint32_t sel, const void *is, size_t isc, void *os, size_t *osc) {
    kern_return_t kr = IOConnectCallStructMethod(c, sel, is, isc, os, osc);
    if (diag_on()) logcall("struct", sel, is, isc, 0, 0, kr, os, osc ? *osc : 0);
    return kr;
}
static kern_return_t my_IOConnectCallScalarMethod(uint32_t c, uint32_t sel, const uint64_t *in, uint32_t inc, uint64_t *out, uint32_t *outc) {
    kern_return_t kr = IOConnectCallScalarMethod(c, sel, in, inc, out, outc);
    if (diag_on()) logcall("scalar", sel, 0, 0, in, inc, kr, 0, 0);
    return kr;
}

// spudiag part 2: AOP commands. locationd's CLMotionCoprocessorCommander::sendCommandPayload calls slot +0x50 of
// AppleSPUHIDDriverClass::vtbl_v1 (AppleSPULib, shared cache), a thunk to SendCommand(drv, 0x20, in, inlen, out, outlen)
// = IOConnectCallMethod(sel 0, scalar 0x20). The vtable is in AppleSPULib's writable __DATA, so we swap that slot.
extern void *dlopen(const char *, int);
extern void *dlsym(void *, const char *);
extern int mprotect(void *, size_t, int);
typedef kern_return_t (*sendfn)(void *, const void *, size_t, void *, size_t *);
static sendfn orig_send;
// Size probe: the iOS 15 AOP (SPU builder 373) rejects some iOS 17 commands with kIOReturnUnsupported (0xe00002c7);
// its handlers check the input size exactly. For those command bytes, retry with shorter lengths (newer protocol
// revisions append fields) and remember the first length the AOP accepts.
static uint16_t fitlen[256];      // 0 = unknown, 0xffff = no length works
static kern_return_t my_send(void *iface, const void *in, size_t inn, void *out, size_t *outn) {
    uint8_t cmd = (in && inn) ? ((const uint8_t *)in)[0] : 0;
    size_t useln = inn;
    if (in && inn && fitlen[cmd] && fitlen[cmd] != 0xffff && fitlen[cmd] < inn) useln = fitlen[cmd];
    size_t osave = outn ? *outn : 0;
    kern_return_t kr = orig_send(iface, in, useln, out, outn);
    if (kr == 0xe00002c7 && in && inn > 1 && !fitlen[cmd]) {
        for (size_t l = inn - 1; l >= 1; l--) {
            if (outn) *outn = osave;
            kern_return_t k2 = orig_send(iface, in, l, out, outn);
            if (k2 == 0) { fitlen[cmd] = (uint16_t)l; kr = 0; useln = l; break; }
            if (k2 != 0xe00002c7) { syslog(5, "spudiag: probe cmd 0x%x len %zu -> 0x%x (stop)", cmd, l, k2); break; }
        }
        if (!fitlen[cmd]) fitlen[cmd] = 0xffff;
        syslog(5, "spudiag: probe cmd 0x%x orig len %zu -> fit %u", cmd, inn, fitlen[cmd]);
    }
    if (diag_on()) {
        int c; os_unfair_lock_lock(&dlk); c = ++ncalls; os_unfair_lock_unlock(&dlk);
        if (c <= 400 || kr) {
            char h[200], h2[200];
            hexs(h, sizeof h, (const uint8_t *)in, in ? inn : 0);
            hexs(h2, sizeof h2, (const uint8_t *)out, (out && outn && !kr) ? *outn : 0);
            syslog(5, "spudiag: cmd #%d kr 0x%x in[%zu->%zu] %s out[%zu] %s", c, kr, inn, useln, h, (outn && !kr) ? *outn : 0, h2);
        }
    }
    return kr;
}
static void hook_spulib(void) {
    void *h = dlopen("/System/Library/Extensions/AppleSPU.kext/PlugIns/AppleSPULib.plugin/AppleSPULib", 2);
    void **vt = h ? (void **)dlsym(h, "_ZN22AppleSPUHIDDriverClass7vtbl_v1E") : 0;
    if (!vt) { syslog(5, "spudiag: no AppleSPULib vtbl_v1"); return; }
    void **slot = (void **)((char *)vt + 0x50);
    orig_send = (sendfn)*slot;
    uintptr_t pg = (uintptr_t)slot & ~(uintptr_t)0x3fff;
    mprotect((void *)pg, 0x4000, 3);
    *slot = (void *)my_send;
    syslog(5, "spudiag: vtbl_v1 %p slot+0x50 %p -> %p", (void *)vt, (void *)orig_send, (void *)my_send);
}
// spudiag part 3: the locationd "CMMotionCoprocessorReply::visit() type %d, length %lu failed." log redacts both
// numbers; read them out of the os_log buffer (type u32 at +4, length u64 at +10).
extern void _os_log_impl(void *, void *, int, const char *, uint8_t *, uint32_t);
static void my_os_log_impl(void *dso, void *log, int type, const char *fmt, uint8_t *buf, uint32_t size) {
    _os_log_impl(dso, log, type, fmt, buf, size);
    if (visit_fmt && fmt == visit_fmt && buf && size >= 18 && diag_on()) {
        uint32_t t; uint64_t l; memcpy(&t, buf + 4, 4); memcpy(&l, buf + 10, 8);
        uint8_t tt = (uint8_t)t; uint16_t ll = (uint16_t)l; int i, newone = 0; uint32_t n = 0;
        os_unfair_lock_lock(&dlk);
        for (i = 0; i < nseen; i++) if (seen[i].t == (uint8_t)(tt | 0) && seen[i].l == (uint16_t)(ll | 0x8000)) break;
        if (i == nseen && nseen < 512) { seen[nseen].t = tt; seen[nseen].l = ll | 0x8000; seen[nseen].n = 0; nseen++; newone = 1; }
        if (i < 512) n = ++seen[i].n;
        os_unfair_lock_unlock(&dlk);
        if (newone || n == 100 || n == 1000) syslog(5, "spudiag: visit FAILED type %u len %llu n %u", t, (unsigned long long)l, n);
    }
}

__attribute__((used)) static const struct { const void *rep, *orig; } interposers[] __attribute__((section("__DATA,__interpose"))) = {
    { (const void *)my_MGIsDeviceOfType, (const void *)MGIsDeviceOfType },
    { (const void *)my_MGGetProductType, (const void *)MGGetProductType },
    { (const void *)my_MGCopyAnswer,     (const void *)MGCopyAnswer },
    { (const void *)my_MGGetBoolAnswer,  (const void *)MGGetBoolAnswer },
    { (const void *)my_sysctlbyname,     (const void *)sysctlbyname },
    { (const void *)my_IOHIDEventGetVendorDefinedData, (const void *)IOHIDEventGetVendorDefinedData },
    { (const void *)my_IOConnectCallMethod,       (const void *)IOConnectCallMethod },
    { (const void *)my_IOConnectCallStructMethod, (const void *)IOConnectCallStructMethod },
    { (const void *)my_IOConnectCallScalarMethod, (const void *)IOConnectCallScalarMethod },
    { (const void *)my_os_log_impl,               (const void *)_os_log_impl },
};
