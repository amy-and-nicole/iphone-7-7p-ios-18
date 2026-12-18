// bbspoof: let iOS 17.7 / 18.7.12 telephony (CommCenter) bring up the iPhone 7's modem. Written for 17 (the history
// below); this copy carries only what the 18 port uses, with 18 addresses (the 17 diagnostics live in the 17 port).
// 17's libTelephonyUtilDynamic dropped the iPhone 7 boards from its hardware-model table: D101AP gives product 0,
// radio 0, vendor 0, so CommCenter logs "unrecognized machine/model" and runs NoBBRadioModule, and BBUpdater says
// "Unable to determine radio vendor". The iPhone 8 boards are still known and use the same modem families
// (D201/D211 Intel: product 0x41/0x42, radio 6, vendor 2 (Intel); D20/D21 Qualcomm: radio 5, vendor 1). The ICE16
// BBUpdater classes are still in 17. So, inside this process only, the telephony hardware model is replaced with
// the iPhone 8 sibling:
//   D101AP -> D201AP, D111AP -> D211AP (Intel ICE16)    D10AP -> D20AP, D11AP -> D21AP (Qualcomm, 7 Plus D11)
// How: at load, run TelephonyCapabilitiesGetHardwareModel's once-block (reads MobileGestalt HWModelStr), then
// TelephonyCapabilitiesSetHardwareModelFromString(sibling) and TelephonyRadiosGetProduct() so the radio is decided
// (and cached) from the sibling. TelephonyCapabilitiesSetHardwareModelFromString is also inline-hooked, because
// BBUpdater calls it with sysctl hw.model (D101AP) and that call crosses shared-cache images (no dyld interposing).
// iOS 17 also emptied the iPhone 8 rows of libTelephonyCapabilities (supportsCellRadio, getBasebandBootStrategy,
// supportsVoiceCall, radio::chipID ... all 0), so CommCenter's BasebandModeManager picks the NoBB evaluator. Those
// getters are cached once per process: every scalar capabilities::ct:: getter (caps.h, generated from the 17.7 dylib
// by shape) is first evaluated with the model set to D79AP (iPhone SE 2: Intel, single SIM + eSIM, supported by 17);
// then the model goes back to the iPhone 8 sibling for the radio identity, the capabilities::radio:: getters are
// evaluated, and radio::chipID's cached 0 becomes the ICE17 id 0x65 (as the iOS 16 port: FactoryData bbcl/bbpc/bbpv
// -00000065 -> -00000060 links and Baseband/ICE17 -> ICE16). The donor is "ctdonor" (default D79AP).
// MobileGestalt, ProductType and sysctl are untouched. /private/var/db/bbspoof containing "off" disables it.
// Logs to syslog as "bbspoof: ...". Loaded by an LC_LOAD_WEAK_DYLIB /usr/lib/bbspoof.dylib in CommCenter.
#include <stdint.h>
#include <stddef.h>
extern int strcmp(const char *, const char *);
extern int open(const char *, int, ...);
extern long read(int, void *, unsigned long);
extern int close(int);
extern int sysctlbyname(const char *, void *, size_t *, void *, size_t);
extern void syslog(int, const char *, ...);
extern void *dlsym(void *, const char *);
extern void *dlopen(const char *, int);
extern void *mmap(void *, unsigned long, int, int, int, long long);
extern int mprotect(void *, unsigned long, int);
extern int mach_vm_protect(unsigned, uint64_t, uint64_t, int, int);
extern unsigned mach_task_self_;
extern void sys_icache_invalidate(void *, unsigned long);
extern const char *getprogname(void);
extern unsigned _dyld_image_count(void);
extern const char *_dyld_get_image_name(unsigned);
extern const void *_dyld_get_image_header(unsigned);
extern void _dyld_register_func_for_add_image(void (*)(const void *, long));
extern long write(int, const void *, unsigned long);
extern int snprintf(char *, unsigned long, const char *, ...);
#include "caps.h"
#define LOG(...) syslog(5, "bbspoof: " __VA_ARGS__)

static const char *map[][2] = { { "D101AP", "D201AP" }, { "D111AP", "D211AP" }, { "D10AP", "J208AP" }, { "D11AP", "J208AP" } };
static const char *sibling(const char *m) {
    if (m) for (unsigned i = 0; i < sizeof map / sizeof *map; i++) if (!strcmp(m, map[i][0])) return map[i][1];
    return 0;
}

static int (*o_set)(const char *);
static int h_set(const char *m) {
    const char *s = sibling(m);
    if (s) LOG("%s: SetHardwareModelFromString(%s) -> %s", getprogname(), m, s);
    return o_set(s ? s : m);
}

static int pcrel(uint32_t i) {
    return (i & 0x1f000000) == 0x10000000 || (i & 0x7c000000) == 0x14000000 || (i & 0x7e000000) == 0x34000000 ||
           (i & 0x7e000000) == 0x36000000 || (i & 0xff000010) == 0x54000000 || (i & 0x3b000000) == 0x18000000;
}
static int hook(uint32_t *t, void *repl, void **orig) {
    while ((t[0] & 0xfc000000) == 0x14000000) t += ((int32_t)(t[0] << 6)) >> 6;
    for (int k = 0; k < 4; k++) if (pcrel(t[k])) { LOG("hook: pc-relative insn %d %08x", k, t[k]); return -1; }
    uint32_t *tr = mmap(0, 0x4000, 3, 0x1002, -1, 0);
    if (tr == (void *)-1) return -2;
    for (int k = 0; k < 4; k++) tr[k] = t[k];
    tr[4] = 0x58000050; tr[5] = 0xd61f0200; *(uint64_t *)&tr[6] = (uint64_t)(t + 4);
    mprotect(tr, 0x4000, 1 | 4); sys_icache_invalidate(tr, 32);
    uint64_t pg = (uint64_t)t & ~0x3fffull, len = (((uint64_t)t + 16 + 0x3fff) & ~0x3fffull) - pg;
    int kr = mach_vm_protect(mach_task_self_, pg, len, 0, 1 | 2 | 0x10);
    if (kr) { LOG("hook: vm_protect rw %#x", kr); return -3; }
    t[0] = 0x58000050; t[1] = 0xd61f0200; *(uint64_t *)&t[2] = (uint64_t)repl;
    mach_vm_protect(mach_task_self_, pg, len, 0, 1 | 4);
    sys_icache_invalidate(t, 16);
    *orig = tr;
    return 0;
}

// Overwrite a function's first 16 bytes with a jump to repl (no trampoline: for getters replaced outright).
static int replace(uint32_t *t, void *repl) {
    if (!t) return -1;
    uint64_t pg = (uint64_t)t & ~0x3fffull, len = (((uint64_t)t + 16 + 0x3fff) & ~0x3fffull) - pg;
    if (mach_vm_protect(mach_task_self_, pg, len, 0, 1 | 2 | 0x10)) return -3;
    t[0] = 0x58000050; t[1] = 0xd61f0200; *(uint64_t *)&t[2] = (uint64_t)repl;
    mach_vm_protect(mach_task_self_, pg, len, 0, 1 | 4);
    sys_icache_invalidate(t, 16);
    return 0;
}

// ct::compatibleHardwareConfigurationString() names the carrier-bundle model (overrides_<...>.plist, Overlay
// device+carrier+<plmn>+<model>+<ver>.plist). iOS 17 returns "" for the iPhone 7 and 8, and CommCenter's carrier bundle
// code then asserts (___TUAssertTrigger -> std::runtime_error "false") as soon as a SIM's bundle is applied. Return the
// real board ("D101" from hw.model D101AP), as iOS 15 did. libc++ short string: chars, then the size in byte 23.
struct s24 { char b[24]; };
static char board[24];
static struct s24 h_chcs(void) {
    struct s24 r; for (int i = 0; i < 24; i++) r.b[i] = 0;
    int n = 0; while (board[n] && n < 22) { r.b[n] = board[n]; n++; }
    r.b[23] = (char)n;
    return r;
}

// ct::supportedPDPContextCount() is computed live from the product (not cached), and iOS 17 answers 0 for the iPhone 8
// (8 for the SE 2 / XS). With 0, CommCenter refuses every data activation locally ("activate service ... result -1",
// err 17). The ICE16 PDP manager creates pdp_ip0..pdp_ip4, so report 5.
static int h_pdpcount(void) { return 5; }

static uint8_t *image_named(const char *suffix) {
    int sl = 0; while (suffix[sl]) sl++;
    for (unsigned i = 0, n = _dyld_image_count(); i < n; i++) {
        const char *nm = _dyld_get_image_name(i); int l = 0; while (nm && nm[l]) l++;
        if (l > sl && !strcmp(nm + l - sl, suffix)) return (uint8_t *)_dyld_get_image_header(i);
    }
    return 0;
}
// Fix (only if /var/mobile/bbspoof_novolte exists): IBINetworkRegistrationDriver::enableIms (21H16 iPad) fills the
// IBINetDcSetVoiceDomainPreferenceConfigReq voice-domain field with `cmp w22, #2; mov w8, #3; csel w8, w8, wzr, eq`:
// 3 (IMS PS voice preferred) when CommCenter reports kWithVoLTE, else 0 (CS voice). CommCenter reports kWithVoLTE
// although IMS never registers here (VoLTE disabled), so the voice-centric ICE16 modem drops E-UTRA and stays on UTRAN.
// Patch the `mov w8, #3` to `mov w8, #0`: always CS voice (CSFB), as the iPhone 8 userland did on iOS 16.
static int patch1(uint32_t *t, uint32_t insn) {
    uint64_t pg = (uint64_t)t & ~0x3fffull;
    if (mach_vm_protect(mach_task_self_, pg, 0x4000, 0, 1 | 2 | 0x10)) return -3;
    *t = insn;
    mach_vm_protect(mach_task_self_, pg, 0x4000, 0, 1 | 4);
    sys_icache_invalidate(t, 4);
    return 0;
}
// LTE band bitmap off-by-one (always on). IBIBasebandSettingsDriver::handleGetBandCapabilityResponse reads the legacy
// LTE band TLV (used because supportsExtendedLTEBands is forced to 0) as bit k = band k: it calls
// ctConvertLteBandToMask(k). setActiveBands writes the mask back as bit = band-1, which is also the ICE16 encoding
// (the reported bits, read as band = bit+1, are exactly the A1778 list 1,2,3,4,5,7,8,12,13,17-20,25-30,38-41). So every
// band was shifted down by one before being enabled: bands 6, 11, 24 and 37 asked for, and 5, 8, 13, 20, 30 and 41 lost.
// Patch the legacy loops' "and w0, w22, #0xffff" to "add w0, w22, #1" (band = bit + 1), as the extended-band loops
// already do: two in the band status response, one in handleBandStatusIndication_sync.
#define KCD18_TEXT 0x220a9c000ull
static int patch_lteband_set(uint8_t *b, uint64_t text, const uint64_t *at, int n) {
    for (int i = 0; i < n; i++) { uint32_t *t = (uint32_t *)(b + (at[i] - text));
        if (t[0] != 0x12003ec0 || t[-1] != 0x36000088 || (t[1] >> 26) != 0x25) return -8 - i; }
    for (int i = 0; i < n; i++) { int r = patch1((uint32_t *)(b + (at[i] - text)), 0x110006c0); if (r) return r; }
    return 0;
}
static int patch_lteband_now(void) {
    uint8_t *b = image_named("/libCommCenterKCommandDrivers.dylib"); if (!b) return -7;
    static const uint64_t at18[2] = { 0x220b2e424ull, 0x220b2e468ull };
    int r = patch_lteband_set(b, KCD18_TEXT, at18, 2); return r ? r : 18;   // 18 = patched, -8/-9 = other build
}

static int patch_novolte_now(void) {
    int fd = open("/var/mobile/bbspoof_novolte", 0); if (fd < 0) return 1; close(fd);
    uint8_t *b = image_named("/libCommCenterKCommandDrivers.dylib"); if (!b) return -7;
    // iOS 18 (iPad 18.7.12 cache): the code is there twice (plain path and the logging path), register w21
    static const uint64_t at18[2] = { 0x220b97ac8ull, 0x220b97bacull };
    for (int i = 0; i < 2; i++) { uint32_t *u = (uint32_t *)(b + (at18[i] - KCD18_TEXT));
        if (u[-1] != 0x71000abf || u[0] != 0x52800068 || u[1] != 0x1a9f0108) return -8 - i; }
    for (int i = 0; i < 2; i++) { int r = patch1((uint32_t *)(b + (at18[i] - KCD18_TEXT)), 0x52800008); if (r) return r; }
    return 18;
}
// libCommCenterKCommandDrivers is loaded after our constructor, so patch from dyld's add-image callback.
static int kcd_done;
static void kcd_added(const void *mh, long slide) {
    (void)slide;
    if (kcd_done || mh != image_named("/libCommCenterKCommandDrivers.dylib")) return;
    kcd_done = 1;
    LOG("%s: novolte patch=%d", getprogname(), patch_novolte_now());
    LOG("%s: lteband patch=%d", getprogname(), patch_lteband_now());
}
static uint8_t *cc_base(void) {     // CommCenter's mach header (static vmaddr 0x100000000)
    for (unsigned i = 0, n = _dyld_image_count(); i < n; i++) {
        const char *nm = _dyld_get_image_name(i); int l = 0; while (nm && nm[l]) l++;
        if (l > 11 && !strcmp(nm + l - 11, "/CommCenter")) return (uint8_t *)_dyld_get_image_header(i);
    }
    return 0;
}
// Intel carrier PRI (iOS 18 CommCenter, iPad 18.7.12 build). The ICE16 modem needs the carrier's iPhone 7 PRI; without
// one it reports PRI 0.0.0 and the network rejects LTE (3G only). CommCenter reads DerPriFileName / DerPriFileVersion
// from the carrier bundle's merged settings through sub_1005c5b90(out, nameKey, versionKey, type, bundleDir, lookup);
// the SE 2 bundles have no D101 override, so it finds none ("No PRI available to send"), and the 15.8.8 override can't
// be added to the bundle (any extra file fails validation: kSetupError). When the lookup comes back empty for
// DerPriFileName, use /usr/share/bbspoof/pri/<carrier bundle folder name>/ instead: Info.plist (from the 15.8.8 bundle),
// the .der.pri, and "pri" = "<file name>\n<version>\n" (run.tool builds these from the 15.8.8 carrier bundles).
#define CC_PRIFIND 0x1005c5b90ull
struct priout { void **ver; void **name; void *dir; uint8_t *type; };   // filled: versionKey first, then nameKey
static int (*o_prifind)(struct priout *, void *, void *, uint64_t, void *, void *);
static int cfstr_is(void *cf, const char *want) {
    static int (*gs)(const void *, char *, long, unsigned);
    if (!gs) gs = dlsym((void *)-2, "CFStringGetCString");
    char b[64]; if (!cf || !gs || !gs(cf, b, sizeof b, 0x08000100)) return 0;
    return !strcmp(b, want);
}
static int h_prifind(struct priout *o, void *nk, void *vk, uint64_t type, void *dir, void *fn) {
    int r = o_prifind(o, nk, vk, type, dir, fn);
    if (r || !cfstr_is(nk, "DerPriFileName")) return r;
    // bundle folder: the std::string at dir (libc++ short/long layout), symlinks resolved
    const uint8_t *sb = dir; const char *path = (sb[23] & 0x80) ? *(const char **)dir : (const char *)dir;
    if (!path || !path[0]) return r;
    // Default.bundle too: 15 sends its iPhone 7 PRI for carriers that have none (pri/Default.bundle; the bundle link is
    // redirected to the system Default.bundle by the link-path hook below, so it resolves)
    char lk[1024];   // BundleLinks/Carrier1Bundle.bundle -> .../iPhone/72406 -> vivo_br.bundle: resolve the whole chain
    char *(*rp)(const char *, char *) = dlsym((void *)-2, "realpath");
    const char *real = (rp && rp(path, lk)) ? lk : path;
    const char *base = real; for (const char *q = real; *q; q++) if (*q == '/' && q[1]) base = q + 1;
    int bl = 0; while (base[bl] && base[bl] != '/') bl++;
    char ours[256]; snprintf(ours, sizeof ours, "/usr/share/bbspoof/pri/%.*s", bl, base);
    char pf[300]; snprintf(pf, sizeof pf, "%s/pri", ours);
    int fd = open(pf, 0); if (fd < 0) { LOG("CommCenter: PRI: none for %.*s", bl, base); return r; }
    char buf[160]; long got = read(fd, buf, sizeof buf - 1); close(fd);
    if (got <= 0) return r; buf[got] = 0;
    char *nm = buf, *ver = 0; for (char *q = buf; *q; q++) if (*q == '\n') { *q = 0; if (!ver) ver = q + 1; }
    if (!ver || !nm[0] || !ver[0]) return r;
    void *(*mk)(void *, const char *, unsigned) = dlsym((void *)-2, "CFStringCreateWithCString");
    void (*rel)(const void *) = dlsym((void *)-2, "CFRelease");
    void *(*assign)(void *, const char *) = dlsym((void *)-2, "_ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE6assignEPKc");
    if (!mk || !rel || !assign) return r;
    if (*o->name) rel(*o->name);
    if (*o->ver) rel(*o->ver);
    *o->name = mk(0, nm, 0x08000100); *o->ver = mk(0, ver, 0x08000100);
    assign(o->dir, ours); *o->type = (uint8_t)type;
    LOG("CommCenter: PRI: %s %s from %s (carrier bundle %.*s had none)", nm, ver, ours, bl, base);
    return 1;
}
// Intel LTE bands (iOS 18 CommCenter, iPad 18.7.12 build). 18 misreads the ICE16 band capability report: bands up to
// 13 come through, then 17-20 arrive as 15-18, 25-30 as 21-26, 38-41 as 32-35 (kRatLTE active bands 0xf07e7b1be),
// and it then sets that list as the modem's active bands, so B28 (and B17-20, B25-30, B38-41) would be off. 15 never
// sends a band set (setBandFilterInfo "not supported") and the modem keeps its own band config, so don't either (the
// 3G-only cause turned out to be the missing PRI + GRI, not this; skipping it just matches 15). The band setter
// (dispatch function at 0x100209b84) builds the per-RAT map, logs it and hands it to the driver with one call at
// 0x10020a05c (blr x8: driver vtable +0x28); nop that call. Cleanup after it is unchanged.
#define CC_SETBANDS_CALL 0x10020a05cull
static int patch_nobands18(void) {
    { int fd = open("/var/mobile/bbspoof_sendbands", 0); if (fd >= 0) { close(fd); return 2; } }   // test switch
    uint8_t *b = cc_base(); if (!b) return -7;
    uint32_t *t = (uint32_t *)(b + (CC_SETBANDS_CALL - 0x100000000ull));
    if (t[-2] != 0xd10103a2 || t[-1] != 0x52800041 || t[0] != 0xd63f0100 || t[1] != 0xf85c83a1) return -8;
    return patch1(t, 0xd503201f);
}
// Intel GRI (global RAT settings). 15.8.8's Default.bundle overrides_D101_D111 names global_setting_B.gri 8.2.1 (raw
// format) and 15 pushes it with the PRI; the modem only does LTE with it. 18's Default.bundle has no D101 section,
// so 18 logs "No GRI file in carrier or default bundles". The lookup helper 0x1005cae88(ctx, nameKey, versionKey,
// bundleType (1 carrier, 4 default), format (2 DerGriFileName, 1 GRIFileName), {name, version, format} *out)
// move-assigns the result into out (0x1005ccb1c) and returns found. If the default-bundle raw lookup finds nothing, append the name and
// version from /usr/share/bbspoof/gri ("name\nversion\n"); run.tool copies the file into Default.bundle and its
// signatures into Default.bundle/signatures/common.plist.
#define CC_GRIFIND 0x1005cae88ull
#define CC_GRIPUSH 0x1005ccb1cull
static int (*o_grifind)(void *, void *, void *, int, int, void *);
static int h_grifind(void *ctx, void *k1, void *k2, int type, int fmt, void *vec) {
    int r = o_grifind(ctx, k1, k2, type, fmt, vec);   // vec: the out struct
    if (r & 1 || type != 4 || fmt != 1) return r;
    char s[200] = {0}; int fd = open("/usr/share/bbspoof/gri", 0); if (fd < 0) return r;
    int n = read(fd, s, sizeof s - 1); close(fd); if (n <= 0) return r;
    char *nm = s, *ver = s; while (*ver && *ver != '\n') ver++; if (!*ver) return r; *ver++ = 0;
    char *e = ver; while (*e && *e != '\n') e++; *e = 0; if (!*nm || !*ver) return r;
    void *(*mk)(void *, const char *, unsigned) = dlsym((void *)-2, "CFStringCreateWithCString");
    void (*rel)(const void *) = dlsym((void *)-2, "CFRelease");
    if (!mk || !rel) return r;
    struct { void *name, *ver; uint8_t fmt; } t = { mk(0, nm, 0x08000100), mk(0, ver, 0x08000100), (uint8_t)fmt };
    void (*assign)(void *, void *) = (void (*)(void *, void *))(cc_base() + (CC_GRIPUSH - 0x100000000ull));
    assign(vec, &t);                         // move-assign: takes both strings and clears them in t
    if (t.name) rel(t.name); if (t.ver) rel(t.ver);
    LOG("CommCenter: GRI: %s %s (default bundle had none)", nm, ver);
    return 1;
}
// Bundle link path: 0x1006a4340(type, slot) -> std::string ".../Carrier Bundles/BundleLinks/<name>" (type 4 =
// CarrierDefault.bundle), returned through x8 (a 24-byte struct return in C). 18 never creates CarrierDefault.bundle
// and CommCenter (uid _wireless) cannot, so the GRI read fails; when that link is missing return the system
// Default.bundle instead.
#define CC_LINKPATH 0x1006a4340ull
typedef struct { uint64_t a, b, c; } s24;
// A second copy of the same builder sits at 0x1006a4568 (also type 4 = CarrierDefault.bundle); hook both.
#define CC_LINKPATH2 0x1006a4568ull
static s24 (*o_linkpath)(int, int), (*o_linkpath2)(int, int);
static s24 fix_linkpath(s24 r, int type);
static s24 h_linkpath(int type, int slot) { return fix_linkpath(o_linkpath(type, slot), type); }
static s24 h_linkpath2(int type, int slot) { return fix_linkpath(o_linkpath2(type, slot), type); }
static s24 fix_linkpath(s24 r, int type) {
    if (type != 4) return r;
    const char *p = ((int8_t)(r.c >> 56) < 0) ? (const char *)r.a : (const char *)&r;   // libc++ long/short string
    int (*acc)(const char *, int) = dlsym((void *)-2, "access");
    if (!acc || !acc(p, 0)) return r;
    void (*assign)(void *, const char *) = dlsym((void *)-2, "_ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE6assignEPKc");
    if (assign) assign(&r, "/System/Library/Carrier Bundles/iPhone/Default.bundle");
    static int logged; if (!logged++) LOG("CommCenter: default bundle link missing, using the system Default.bundle");
    return r;
}
static int patch_linkpath(void) {
    uint8_t *b = cc_base(); if (!b) return -7;
    uint32_t *f = (uint32_t *)(b + (CC_LINKPATH - 0x100000000ull));
    uint32_t *g = (uint32_t *)(b + (CC_LINKPATH2 - 0x100000000ull));
    if (f[0] != 0xd10183ff || f[1] != 0xa9044ff4 || f[2] != 0xa9057bfd || f[3] != 0x910143fd) return -8;
    if (g[0] != 0xd10203ff || g[1] != 0xa9064ff4 || g[2] != 0xa9077bfd || g[3] != 0x9101c3fd) return -9;
    int r = hook(f, (void *)h_linkpath, (void **)&o_linkpath); if (r) return r;
    return hook(g, (void *)h_linkpath2, (void **)&o_linkpath2);
}
static int patch_grifind(void) {
    uint8_t *b = cc_base(); if (!b) return -7;
    uint32_t *f = (uint32_t *)(b + (CC_GRIFIND - 0x100000000ull));
    if (f[0] != 0xd10203ff || f[1] != 0xa9045ff8 || f[2] != 0xa90557f6 || f[3] != 0xa9064ff4) return -8;
    return hook(f, (void *)h_grifind, (void **)&o_grifind);
}
static int patch_prifind(void) {
    uint8_t *b = cc_base(); if (!b) return -7;
    uint32_t *f = (uint32_t *)(b + (CC_PRIFIND - 0x100000000ull));
    if (f[0] != 0xd10143ff || f[1] != 0xa9015ff8 || f[2] != 0xa90257f6 || f[3] != 0xa9034ff4 || f[4] != 0xa9047bfd)
        return -8;  // other build
    return hook(f, (void *)h_prifind, (void **)&o_prifind);
}

// A scalar cached getter: stp x20,x19; stp fp,lr; add fp; adrp+add guard; ldarb w8,[x8]; tbz w8,#0; adrp; ldr(b) w0,[x8,#v]
// capget calls it (only if it has that shape, else -999); capset rewrites its cached value (after it was computed).
static int capshape(uint32_t *w, uint64_t *val, int *wide) {
    if (!w || w[0] != 0xa9be4ff4 || w[1] != 0xa9017bfd || (w[3] & 0x9f000000) != 0x90000000 || w[5] != 0x08dffd08 ||
        (w[6] & 0xff00001f) != 0x36000008 || (w[7] & 0x9f000000) != 0x90000000) return 0;
    uint32_t l = w[8];
    if ((l & 0xffc0001f) == 0xb9400000) *wide = 1; else if ((l & 0xffc0001f) == 0x39400000) *wide = 0; else return 0;
    uint32_t a = w[7];
    int64_t imm = ((int64_t)(((a >> 5) & 0x7ffff) << 2 | ((a >> 29) & 3)) << 43) >> 31;
    *val = (((uint64_t)&w[7]) & ~0xfffull) + imm + ((l >> 10) & 0xfff) * (*wide ? 4 : 1);
    return 1;
}
static int capget(void *tc, const char *n) {
    uint32_t *w = dlsym(tc, n); uint64_t v; int wide;
    if (!capshape(w, &v, &wide)) { LOG("cap %s: unexpected shape", n); return -999; }
    return ((int (*)(void))w)();
}
static void capset(void *tc, const char *n, int x) {
    uint32_t *w = dlsym(tc, n); uint64_t v; int wide;
    if (!capshape(w, &v, &wide)) { LOG("cap %s: unexpected shape", n); return; }
    ((int (*)(void))w)();         // make sure it is computed (guard set), then overwrite the cache
    if (wide) *(volatile int *)v = x; else *(volatile uint8_t *)v = (uint8_t)x;
}

// The iPhone SE 2 donor is dual-SIM (physical + eSIM "Vinyl" on slot 2). The iPhone 7 is single physical SIM: with
// Gemini on, CommCenter runs a second subscription slot, the ICE16 firmware NACKs its settings (AttachAPN.2) and ABM
// soft-resets the modem ("Resetting baseband after Failure to Push"). These ct:: caps are zeroed after the donor stage.
static const char *caps_single_sim[] = {
    "_ZN12capabilities2ct14supportsGeminiEv",
    "_ZN12capabilities2ct18defaultVinylSlotIDEv",
    "_ZN12capabilities2ct23defaultDebugVinylSlotIDEv",
    "_ZN12capabilities2ct28firmwarePreflightVinylSlotIDEv",
    "_ZN12capabilities2ct40cellularPlanDeleteSupportedOnVinylSlotIDEv",
    "_ZN12capabilities2ct35defaultMobileEquipmentInfoCSNSlotIDEv",
    "_ZN12capabilities2ct27supportsVinylFirmwareUpdateEv",
    "_ZN12capabilities2ct26defaultVinylCardTypeToGSMAEv",
    "_ZN12capabilities2ct33supportsBundleUpdateFromVinylInfoEv",
    "_ZN12capabilities2ct26supportsRemoteCellularPlanEv",
    "_ZN12capabilities2ct31supportsLocalCellularPlanSignupEv",
    "_ZN12capabilities2ct37supportsSIMProvisioningAsSignupSourceEv",
    0 };

__attribute__((constructor)) static void init(void) {
    char cfg[16] = {0};
    int fd = open("/private/var/db/bbspoof", 0);
    if (fd >= 0) { read(fd, cfg, sizeof cfg - 1); close(fd); }
    if (cfg[0] == 'o' && cfg[1] == 'f' && cfg[2] == 'f') { LOG("%s: disabled by /private/var/db/bbspoof", getprogname()); return; }
    char hw[32] = {0}; size_t n = sizeof hw - 1;
    if (sysctlbyname("hw.model", hw, &n, 0, 0)) { LOG("hw.model failed"); return; }
    const char *s = sibling(hw);
    if (!s) { LOG("%s: %s has no sibling, nothing to do", getprogname(), hw); return; }
    void *tu = dlopen("/usr/lib/libTelephonyUtilDynamic.dylib", 1);
    void *(*getm)(void) = tu ? dlsym(tu, "TelephonyCapabilitiesGetHardwareModel") : 0;
    int (*set)(const char *) = tu ? dlsym(tu, "TelephonyCapabilitiesSetHardwareModelFromString") : 0;
    int (*gp)(void) = tu ? dlsym(tu, "TelephonyRadiosGetProduct") : 0;
    int (*gr)(void) = tu ? dlsym(tu, "TelephonyRadiosGetRadio") : 0;
    int (*gv)(void) = tu ? dlsym(tu, "TelephonyRadiosGetRadioVendor") : 0;
    if (!getm || !set || !gp || !gr || !gv) { LOG("symbols missing"); return; }
    int (*parse)(const char *, void *) = dlsym(tu, "TelephonyUtilParseHardwareModel");
    int (*det)(void *) = dlsym(tu, "TelephonyRadiosDetermineRadio");
    if (!parse || !det) { LOG("symbols missing"); return; }
    // The 7 Plus / 7 with the Qualcomm modem (D11/D10) gets radio identity J208AP (native Mav16, chip id and programmer
    // untouched) and phone caps from the iPhone 12 (D52g). Verified 2026-12-08 on a D11: 4G, calls, SMS, mobile data.
    int qc = !strcmp(s, "J208AP");   // Qualcomm iPhone 7 / 7 Plus: radio identity of the iPad Pro 10.5 Cellular (same Mav16 MDM9645)
    const char *donor = cfg[0] >= 'A' && cfg[0] <= 'Z' ? cfg : qc ? "D52gAP" : "D79AP";   // /private/var/db/bbspoof may name another donor
    for (char *c = cfg; *c; c++) if (*c == '\n' || *c == ' ') *c = 0;
    getm();                       // run the MobileGestalt once-block first, so it can't overwrite us later
    void *tc = dlopen("/usr/lib/libTelephonyCapabilities.dylib", 1);
    if (!tc) { LOG("no libTelephonyCapabilities"); return; }
    uint8_t info[16] = {0};
    // 1. ct:: capabilities from the donor (iPhone SE 2), cached for the life of the process
    int before = gp();            // runs the radio once-block (if nobody has yet)
    if (parse(donor, info)) { set(donor); det(info); }
    int nct = 0;
    for (int i = 0; caps_ct[i]; i++) if (capget(tc, caps_ct[i]) != -999) nct++;
    int nss = 0;
    for (int i = 0; caps_single_sim[i]; i++) { capset(tc, caps_single_sim[i], 0); if (!capget(tc, caps_single_sim[i])) nss++; }
    // The SE 2 donor reports extended LTE bands (its XMM7660 takes the extended band messages); the XS (ICE18) says 0,
    // and the ICE16 modem answers the band query with no LTE section at all, so LTE never comes up. Use the XS value.
    capset(tc, "_ZN12capabilities2ct24supportsExtendedLTEBandsEv", 0);
    // The Qualcomm donor (iPhone 12) is 5G; the iPhone 7 (Plus) MDM9645 is LTE only: zero every ct:: cap named *5G*.
    int n5g = 0;
    if (qc) for (int i = 0; caps_ct[i]; i++) { const char *c = caps_ct[i]; int has = 0;
        for (int j = 0; c[j] && c[j + 1]; j++) if (c[j] == '5' && c[j + 1] == 'G') has = 1;
        if (has) { capset(tc, c, 0); n5g++; } }
    // The Mav16 firmware rejects the extended QMI data messages the iPhone 12 donor enables (CommCenter's 3GPP
    // ResetAndModifyProfileSettings -> QMI_ERR_INVALID_PROFILE_TYPE 0x1e, no data call). J208 (same modem) says 0.
    if (qc) capset(tc, "_ZN12capabilities2ct25supportsDataQMIExtensionsEv", 0);
    // Carrier PRI signatures (Intel): CommCenter attaches signature version 3 (ECDSA) when supportsECDSASignatures, else
    // version 2 (SHA2 RSA) when supportsSHA2Signature, else none. The SE 2 donor says ECDSA; the ICE16 modem rejects an
    // ECDSA-signed PRI (IBI_PRI_STATUS_SIGN_REJ_BY_SECURITY), and so it does an unsigned one. ECDSA off + SHA2 on: version 2.
    // (Carrier bundle verification then uses CBSignature2, which every 18 bundle also carries.)
    if (!qc) { capset(tc, "_ZN12capabilities2ct23supportsECDSASignaturesEv", 0);
        capset(tc, "_ZN12capabilities2ct21supportsSHA2SignatureEv", 1);   // the SE 2 donor says 0
        LOG("%s: signatures: ECDSA=%d SHA2=%d", getprogname(), capget(tc, "_ZN12capabilities2ct23supportsECDSASignaturesEv"),
            capget(tc, "_ZN12capabilities2ct21supportsSHA2SignatureEv")); }
    // 2. radio identity: the iPhone 8 sibling
    int ok = set(s);
    int hk = hook((uint32_t *)set, (void *)h_set, (void **)&o_set);
    for (int i = 0; i < 16; i++) info[i] = 0;
    if (parse(s, info)) det(info);
    int nrad = 0;
    for (int i = 0; caps_radio[i]; i++) if (capget(tc, caps_radio[i]) != -999) nrad++;
    // chip id names the FDR files (bbcl/bbpc/bbpv-<chipid>-...): run.tool links ICE17 0x65 -> the iPhone 7's ICE16 0x60, and
    // Mav17 0x3B0E1 -> the iPhone 7's Mav16 0x9540E1, as the iOS 16 port did.
    if (!qc) capset(tc, "_ZN12capabilities5radio6chipIDEv", 0x65);   // J208 is natively Mav16 (0x9540E1)
    // BBUProgrammer::create switches on updater::getProgrammerType(): 0 EUR10, 1 EUR2, 2 BBUICEProgrammer (ICE16/17),
    // 3 BBUICE18Programmer (XS), 4 throws "Unrecognized radio type". iOS 17 answers 4 for the iPhone 8 (and 7).
    // 2 boots the ICE16 modem (bootup succeeded, ARI All-Ready). Qualcomm keeps J208's native value.
    if (!qc) capset(tc, "_ZN12capabilities7updater17getProgrammerTypeEv", 2);
    { int n = 0; while (hw[n] && n < 22) { board[n] = hw[n]; n++; }
      if (n > 2 && board[n - 2] == 'A' && board[n - 1] == 'P') board[n - 2] = 0; }
    int hc = replace(dlsym(tc, "_ZN12capabilities2ct37compatibleHardwareConfigurationStringEv"), (void *)h_chcs);
    LOG("%s: compatibleHardwareConfigurationString -> \"%s\" (%d)", getprogname(), board, hc);
    int hp = replace(dlsym(tc, "_ZN12capabilities2ct24supportedPDPContextCountEv"), (void *)h_pdpcount);
    if (hp) LOG("%s: supportedPDPContextCount replace failed %d", getprogname(), hp);
    _dyld_register_func_for_add_image(kcd_added);   // also runs for images already loaded
    LOG("%s: carrier PRI lookup patch=%d", getprogname(), patch_prifind());
    if (!qc) LOG("%s: GRI lookup patch=%d link path patch=%d", getprogname(), patch_grifind(), patch_linkpath());
    if (!qc) LOG("%s: LTE band set skipped patch=%d", getprogname(), patch_nobands18());
    if (qc) LOG("%s: Qualcomm sibling: donor %s, %d 5G caps zeroed, radio J208AP", getprogname(), donor, n5g);
    LOG("%s: radio caps: type=%d product=%d chipID=%#x vendor=%d radioModuleType=%d cellRadio=%d bootStrategy=%d programmer=%d singleSIM=%d",
        getprogname(), capget(tc, "_ZN12capabilities5radio4typeEv"), capget(tc, "_ZN12capabilities5radio7productEv"),
        capget(tc, "_ZN12capabilities5radio6chipIDEv"), capget(tc, "_ZN12capabilities5radio6vendorEv"),
        capget(tc, "_ZN12capabilities2ct18getRadioModuleTypeEv"), capget(tc, "_ZN12capabilities2ct17supportsCellRadioEv"),
        capget(tc, "_ZN12capabilities2ct23getBasebandBootStrategyEv"),
        capget(tc, "_ZN12capabilities7updater17getProgrammerTypeEv"), nss);
    LOG("%s: %s -> %s set=%d hook=%d: product %#x -> %#x radio=%d vendor=%d ct=%d radio=%d", getprogname(), hw,
        s, ok, hk, before, gp(), gr(), gv(), nct, nrad);
}
