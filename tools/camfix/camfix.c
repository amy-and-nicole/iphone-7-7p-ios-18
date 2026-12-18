// camfix (iPhone 7 port): give the iPhone 7 (D10/D101/D11/D111) the iPhone SE 2 (D79) row of AVFCapture's
// AVGestalt device-feature table. The iPadOS 17.7 / 18.7.12 AVFCapture has no D10x/D11x row, so CameraUI's
// CAMCaptureCapabilities reports no rear camera and no video modes. D79 is the nearest hardware: one 12 MP
// rear camera with flash, 4K, a plain (non-TrueDepth) front camera. Data-only: rewrites the table's
// group-name pointer "D79" -> "D79-D10-D101-D11-D111". Based on the iPad Pro 2 port's camfix.
// The row's video limits are then lowered to the iPhone 7's: rear 1080p slo-mo 240 -> 120 fps and rear 4K 60 -> 30 fps
// (int64 answers at 18 row offsets 0x110 AVGQRearFacingCameraHFRVideoCapture1080pMaxFPS and 0x140
// AVGQRearFacingCameraVideoCapture4kMaxFPS, from AVGestaltGetDeviceFeatures). Otherwise Camera offers Slo-mo 1080p240
// and 4K60, finds no format for them and records at 30 fps.
// Portrait is switched off too (bool bytes below): D79's single-camera Portrait needs the person-segmentation model,
// which has no execution target without a Neural Engine (A10), so the mode only ever says "Move closer".
// 7 Plus telephoto: the XS (D321) row, the oldest dual wide + 2x tele in 17.7, gets the group "D321-D11-D111" (it sits before
// D79 in the table, so the D11/D111 match it first; the iPhone 7 still matches D79). Its A12-only answers are turned off:
// TrueDepth front (Pearl), front Smart HDR, rear Smart HDR (HDREV0), dual-camera and single-camera Portrait, front 1080p/720p
// 60 fps (the 7 Plus front does 30), rear 4K60 and 1080p240 like D79; tele focal length 52 -> 56 mm (the 7 Plus tele).
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach.h>
#include <string.h>
#include <stdint.h>
#define LOG_ERR 3
#define LOG_NOTICE 5
// iOS libSystem exports plain _syslog; the macOS SDK header renames it to _syslog$DARWIN_EXTSN (absent on iOS)
extern void syslog(int, const char *, ...) __asm("_syslog");

// iOS 18.7.12 row layout (AVGestaltGetDeviceFeatures, 22H390): 18 inserted fields, so every offset moved against 17.7
// (e.g. rear Portrait 0x4d -> 0x58, rear 4K max fps 0x120 -> 0x140). Offsets and key names read from the 18 code, values
// checked in the 18 D79 / D321 rows (PORT_LOG 2026-12-09 "camfix for 18"). Last field 0x188 (8 bytes).
#define ROW_SIZE 0x190
static const char kOldGroup[] = "D79";
static const char kNewGroup[] = "D79-D10-D101-D11-D111";
static const char kXSGroup[] = "D321";
static const char kXSNewGroup[] = "D321-D11-D111";
static int done;

// D321 row changes: {offset, size (1 bool / 8 int64), expected old value, new value}
static const struct { unsigned off, size; int64_t old, val; const char *key; } kXS[] = {
    {0x0a, 1, 1, 0, "DeviceSupportsBravoPortrait"},      {0x19, 1, 1, 0, "DeviceSupportsFrontFacingCameraSmartHDR"},
    {0x1d, 1, 1, 0, "DeviceSupportsHDREV0Capture"},      {0x4c, 1, 1, 0, "PearlCameraCapability"},
    {0x1c, 1, 1, 0, "DeviceSupportsFrontPortrait"},      {0x24, 1, 1, 0, "DeviceSupportsPortraitIntensityAdjustments"},
    {0x25, 1, 1, 0, "DeviceSupportsPortraitLightEffectFilters"}, {0x30, 1, 1, 0, "DeviceSupportsStageLightPortraitPreview"},
    {0x34, 1, 1, 0, "DeviceSupportsStudioLightPortraitPreview"}, {0x45, 1, 1, 0, "FrontFacingCameraPortraitModeCapability"},
    {0x47, 1, 1, 0, "FrontFacingCameraStageLightPortraitCaptureCapability"},
    {0x58, 1, 1, 0, "RearFacingCameraPortraitModeCapability"},
    {0x59, 1, 1, 0, "RearFacingCameraStageLightPortraitCaptureCapability"},
    {0xf0, 8, 60, 30, "FrontFacingCameraVideoCapture1080pMaxFPS"}, {0x100, 8, 60, 30, "FrontFacingCameraVideoCapture720pMaxFPS"},
    {0x110, 8, 240, 120, "RearFacingCameraHFRVideoCapture1080pMaxFPS"}, {0x140, 8, 60, 30, "RearFacingCameraVideoCapture4kMaxFPS"},
    {0x158, 8, 52, 56, "RearFacingTeleCameraFocalLengthIn35mm"},
};

// row byte offsets of D79's Portrait answers (all 1 in D79), cleared to 0
static const struct { unsigned off; const char *key; } kPortrait[] = {
    {0x1c, "DeviceSupportsFrontPortrait"}, {0x24, "DeviceSupportsPortraitIntensityAdjustments"},
    {0x25, "DeviceSupportsPortraitLightEffectFilters"}, {0x2c, "DeviceSupportsSingleCameraPortrait"},
    {0x30, "DeviceSupportsStageLightPortraitPreview"}, {0x34, "DeviceSupportsStudioLightPortraitPreview"},
    {0x45, "FrontFacingCameraPortraitModeCapability"}, {0x46, "FrontFacingCameraSingleCameraPortrait"},
    {0x47, "FrontFacingCameraStageLightPortraitCaptureCapability"}, {0x58, "RearFacingCameraPortraitModeCapability"},
    {0x59, "RearFacingCameraStageLightPortraitCaptureCapability"},
};

static int clear_portrait(uint64_t row) {
    uint8_t *r = (uint8_t *)(uintptr_t)row;
    for (unsigned i = 0; i < sizeof kPortrait / sizeof kPortrait[0]; i++)
        if (r[kPortrait[i].off] != 1) { syslog(LOG_ERR, "camfix: AVGQ%s is %u, expected 1; Portrait left alone", kPortrait[i].key, r[kPortrait[i].off]); return 0; }
    vm_address_t page = (vm_address_t)r & ~(vm_address_t)(vm_page_size - 1);
    vm_size_t len = ((vm_address_t)r + 0x60 - page + vm_page_size - 1) & ~(vm_address_t)(vm_page_size - 1);
    if (vm_protect(mach_task_self(), page, len, 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) != KERN_SUCCESS) return 0;
    for (unsigned i = 0; i < sizeof kPortrait / sizeof kPortrait[0]; i++) r[kPortrait[i].off] = 0;
    vm_protect(mach_task_self(), page, len, 0, VM_PROT_READ);
    return 1;
}

static int set_row_int(uint64_t row, unsigned off, int64_t want_old, int64_t new_val) {
    int64_t *v = (int64_t *)(uintptr_t)(row + off);
    if (*v != want_old) { syslog(LOG_ERR, "camfix: row+0x%x is %lld, expected %lld; left alone", off, (long long)*v, (long long)want_old); return 0; }
    vm_address_t page = (vm_address_t)v & ~(vm_address_t)(vm_page_size - 1);
    if (vm_protect(mach_task_self(), page, vm_page_size, 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) != KERN_SUCCESS) return 0;
    *v = new_val;
    vm_protect(mach_task_self(), page, vm_page_size, 0, VM_PROT_READ);
    return 1;
}

// all-or-nothing: every expected old value must match, else the row is left alone (logged)
static int patch_xs_row(uint64_t row) {
    uint8_t *r = (uint8_t *)(uintptr_t)row;
    for (unsigned i = 0; i < sizeof kXS / sizeof kXS[0]; i++) {
        int64_t v = kXS[i].size == 1 ? r[kXS[i].off] : *(int64_t *)(r + kXS[i].off);
        if (v != kXS[i].old) { syslog(LOG_ERR, "camfix: XS AVGQ%s is %lld, expected %lld; XS row left alone", kXS[i].key, (long long)v, (long long)kXS[i].old); return 0; }
    }
    vm_address_t page = (vm_address_t)r & ~(vm_address_t)(vm_page_size - 1);
    vm_size_t len = ((vm_address_t)r + ROW_SIZE - page + vm_page_size - 1) & ~(vm_address_t)(vm_page_size - 1);
    if (vm_protect(mach_task_self(), page, len, 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) != KERN_SUCCESS) return 0;
    for (unsigned i = 0; i < sizeof kXS / sizeof kXS[0]; i++) {
        if (kXS[i].size == 1) r[kXS[i].off] = (uint8_t)kXS[i].val; else *(int64_t *)(r + kXS[i].off) = kXS[i].val;
    }
    vm_protect(mach_task_self(), page, len, 0, VM_PROT_READ);
    return 1;
}

// rewrite the group-name pointer of the table entry whose name is the exact cstring `target`; returns its row (0 = none)
static uint64_t retarget(uint64_t *dc, unsigned long dsz, const char *target, const char *repl) {
    for (unsigned long j = 0; j + 1 < dsz / 8; j++) {
        if (dc[j] != (uint64_t)(uintptr_t)target) continue;
        uint64_t row = dc[j + 1];
        if (row < (uint64_t)(uintptr_t)dc || row + ROW_SIZE > (uint64_t)(uintptr_t)dc + dsz) continue;
        vm_address_t page = (vm_address_t)&dc[j] & ~(vm_address_t)(vm_page_size - 1);
        kern_return_t kr = vm_protect(mach_task_self(), page, vm_page_size, 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY);
        if (kr != KERN_SUCCESS) { syslog(LOG_ERR, "camfix: vm_protect failed %d", kr); return 0; }
        dc[j] = (uint64_t)(uintptr_t)repl;
        vm_protect(mach_task_self(), page, vm_page_size, 0, VM_PROT_READ);
        return row;
    }
    return 0;
}

static void patch_image(const struct mach_header *mh, intptr_t slide) {
    if (done) return;
    const struct mach_header_64 *h = (const struct mach_header_64 *)mh;
    unsigned long csz = 0, dsz = 0;
    char *cs = (char *)getsectiondata(h, "__TEXT", "__cstring", &csz);
    uint64_t *dc = (uint64_t *)getsectiondata(h, "__DATA_CONST", "__const", &dsz);
    if (!cs || !dc) return;
    // AVFCapture is the image whose cstrings hold both "J171-J172" and the exact string "D79"
    const char *marker = NULL, *target = NULL, *xs = NULL;
    for (unsigned long i = 1; i + sizeof(kXSGroup) <= csz; i++) {
        if (cs[i-1] != 0) continue;
        if (!marker && i + 10 <= csz && memcmp(cs + i, "J171-J172", 10) == 0) marker = cs + i;
        if (!target && memcmp(cs + i, kOldGroup, sizeof(kOldGroup)) == 0) target = cs + i;
        if (!xs && memcmp(cs + i, kXSGroup, sizeof(kXSGroup)) == 0) xs = cs + i;
        if (marker && target && xs) break;
    }
    if (!marker || !target) return;
    int n = 0;
    for (unsigned long j = 0; j < dsz / 8; j++) {
        // table rows are {group name, feature row}; only rewrite a name followed by a pointer into __const
        if (dc[j] != (uint64_t)(uintptr_t)target || j + 1 >= dsz / 8) continue;
        uint64_t row = dc[j + 1];
        if (row < (uint64_t)(uintptr_t)dc || row >= (uint64_t)(uintptr_t)dc + dsz) continue;
        vm_address_t page = (vm_address_t)&dc[j] & ~(vm_address_t)(vm_page_size - 1);
        kern_return_t kr = vm_protect(mach_task_self(), page, vm_page_size, 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY);
        if (kr != KERN_SUCCESS) { syslog(LOG_ERR, "camfix: vm_protect failed %d", kr); continue; }
        dc[j] = (uint64_t)(uintptr_t)kNewGroup;
        vm_protect(mach_task_self(), page, vm_page_size, 0, VM_PROT_READ);
        n++;
        if (row + ROW_SIZE <= (uint64_t)(uintptr_t)dc + dsz) {
            int a = set_row_int(row, 0x110, 240, 120);  // rear HFR 1080p max fps
            int b = set_row_int(row, 0x140, 60, 30);    // rear 4K max fps
            int c = clear_portrait(row);
            syslog(LOG_NOTICE, "camfix: rear slo-mo 1080p 120 fps %s, rear 4K 30 fps %s, Portrait %s", a ? "set" : "NOT set",
                   b ? "set" : "NOT set", c ? "off" : "NOT off");
        }
    }
    // XS row for the 7 Plus: patch the row values first, and only point D11/D111 at it if all of them matched
    if (xs) {
        uint64_t xrow = 0;
        for (unsigned long j = 0; j + 1 < dsz / 8; j++) if (dc[j] == (uint64_t)(uintptr_t)xs) { xrow = dc[j + 1]; break; }
        if (xrow >= (uint64_t)(uintptr_t)dc && xrow + ROW_SIZE <= (uint64_t)(uintptr_t)dc + dsz && patch_xs_row(xrow)
            && retarget(dc, dsz, xs, kXSNewGroup))
            syslog(LOG_NOTICE, "camfix: XS row (dual + tele, A12 features off) -> %s", kXSNewGroup);
        else syslog(LOG_ERR, "camfix: XS row not used; the 7 Plus stays on D79 (single rear camera)");
    }
    done = 1;
    syslog(LOG_NOTICE, "camfix: patched %d AVGestalt group pointer(s) %s -> %s", n, kOldGroup, kNewGroup);
}

__attribute__((constructor)) static void camfix_init(void) {
    _dyld_register_func_for_add_image(patch_image);
}
