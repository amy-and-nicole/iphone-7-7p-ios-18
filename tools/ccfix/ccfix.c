// ccfix.dylib: Control Center layout on the iPhone 7 Plus (414x736 pt, home button) under iOS 18.
//
// ControlCenterUI/ControlCenterUIKit pick their insets, status-bar header, grid top margin and module sizes from a ladder
// of reference-screen widths (430/428/414/393/390/375). Every branch from 390 up is a Face ID phone; the home-button
// layout exists only for widths 375..389 (iOS 18 has no 5.5" home-button iPhone). So the 7 Plus got the Face ID layout:
// grid ~110 pt too low and the expanded modules ran off the bottom.
// All of it reads CCUIReferenceScreenBounds() (ControlCenterUIKit), which caches [[UIScreen mainScreen] _referenceBounds]
// once in __DATA. Weak-loaded into SpringBoard, this fills that cache (and marks its dispatch_once done) with a width in
// the home-button range before Control Center first asks, and the grid geometry (CCUIPortraitMainListGridGeometryInfo, also
// cached once) with the 414-pt values, so the grid keeps the full width. The addresses are decoded from each function:
//   adrp x8,tok@PAGE; ldr x8,[x8,tok@OFF]; cmn x8,#1; b.ne slow; then 4x (adrp x8,b@PAGE; ldr dN,[x8,b@OFF]) for x,y,w,h
// Anything else (another iOS build) → leaves it alone.
#include <stdint.h>
#include <dlfcn.h>

#ifndef CC_WIDTH
#define CC_WIDTH 389.0
#endif
#define CC_HEIGHT 736.0

static int adrp(uint32_t w, uint64_t pc, uint64_t *page)
{
	if ((w & 0x9f00001f) != 0x90000008) return 0;           // adrp x8
	int64_t imm = (int64_t)(((w >> 29) & 3) | (((w >> 5) & 0x7ffff) << 2));
	if (imm & (1 << 20)) imm -= 1 << 21;
	*page = (pc & ~0xfffULL) + (uint64_t)(imm << 12);
	return 1;
}

static uint64_t ldr_off(uint32_t w, uint32_t opc)          // ldr x8/dN,[x8,#imm] (64-bit, scaled)
{
	if ((w & 0xffc003e0) != (opc | (8 << 5))) return (uint64_t)-1;
	return ((w >> 10) & 0xfff) * 8;
}

// prefill <sym> = the once-cached getter "adrp/ldr tok; cmn x8,#1; b.ne; n x (adrp/ldr dI)": store v[0..n-1], mark done
static void prefill(void *h, const char *sym, int n, const double *v)
{
	const uint32_t *f = (const uint32_t *)dlsym(h, sym);
	if (!f) return;
	uint64_t pc = (uint64_t)f, page, off, tok, b[4];
	if (!adrp(f[0], pc, &page) || (off = ldr_off(f[1], 0xf9400000)) == (uint64_t)-1) return;
	tok = page + off;
	if (f[2] != 0xb100051f) return;                            // cmn x8, #1
	for (int i = 0; i < n; i++) {
		uint32_t a = f[4 + 2 * i], l = f[5 + 2 * i];
		if (!adrp(a, pc + 4 * (4 + 2 * i), &page)) return;
		if ((l & 0x1f) != (uint32_t)i || (off = ldr_off(l & ~0x1fu, 0xfd400000)) == (uint64_t)-1) return;
		b[i] = page + off;
	}
	for (int i = 0; i < n; i++) *(double *)b[i] = v[i];
	__atomic_store_n((long *)tok, ~0L, __ATOMIC_RELEASE);     // dispatch_once: done
}

__attribute__((constructor)) static void ccfix(void)
{
	void *h = dlopen("/System/Library/PrivateFrameworks/ControlCenterUIKit.framework/ControlCenterUIKit", RTLD_NOW);
	if (!h) return;
	// grid geometry first: CCUIPortraitMainListGridGeometryInfo would otherwise derive it from the narrowed width (65 pt
	// modules, grid off-center). Its own formula for a 414-pt home-button phone: side margin 44, w = 414 - 88 = 326,
	// module = round(w / 4.661764705882353) = 70, spacing = (w - 4 * module) / 3 = 46/3 (exact at @3x).
	const double geo[2] = { 70.0, 46.0 / 3.0 };
	prefill(h, "CCUIPortraitMainListGridGeometryInfo", 2, geo);
	const double rb[4] = { 0, 0, CC_WIDTH, CC_HEIGHT };
	prefill(h, "CCUIReferenceScreenBounds", 4, rb);
}
