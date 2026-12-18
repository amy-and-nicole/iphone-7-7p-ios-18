// a10dispatch.dylib: Metal's -dispatchThreads:threadsPerThreadgroup: needs non-uniform threadgroups (A11+); on the
// A10 the call throws. Face bundles that use it get the selector renamed in place (same length) to
// -dispatchThreadz:threadsPerThreadgroup:, which this dylib adds to NSObject (the encoder is a private AGX class).
// It calls -dispatchThreadgroups:threadsPerThreadgroup: with a threadgroup whose sizes divide the grid exactly,
// so every grid thread runs once and no extra threads are launched (same shader-visible work, maybe less parallel).
// Loaded by LC_LOAD_WEAK_DYLIB in each patched bundle (see a10dispatch_patch.py).
typedef unsigned long NSUInteger;
typedef struct { NSUInteger width, height, depth; } MTLSize;
typedef struct objc_class *Class; typedef struct objc_object *id; typedef struct objc_selector *SEL;
extern Class objc_getClass(const char *); extern SEL sel_registerName(const char *);
extern int class_addMethod(Class, SEL, void (*)(void), const char *);
extern void objc_msgSend(void);

static NSUInteger div_le(NSUInteger n, NSUInteger lim) {        // largest divisor of n that is <= lim (>= 1)
	if (lim >= n) return n;
	for (NSUInteger d = lim; d > 1; d--) if (n % d == 0) return d;
	return 1;
}

static SEL s_groups;
static void dispatch_z(id self, SEL _cmd, MTLSize grid, MTLSize tg) {
	if (!grid.width || !grid.height || !grid.depth) return;
	NSUInteger maxt = (tg.width ? tg.width : 1) * (tg.height ? tg.height : 1) * (tg.depth ? tg.depth : 1);
	MTLSize t, g;
	t.width = div_le(grid.width, tg.width ? tg.width : 1);
	t.height = div_le(grid.height, tg.height && maxt / t.width ? (tg.height < maxt / t.width ? tg.height : maxt / t.width) : 1);
	NSUInteger rem = maxt / (t.width * t.height);
	t.depth = div_le(grid.depth, tg.depth && rem ? (tg.depth < rem ? tg.depth : rem) : 1);
	g.width = grid.width / t.width; g.height = grid.height / t.height; g.depth = grid.depth / t.depth;
	((void (*)(id, SEL, MTLSize, MTLSize))objc_msgSend)(self, s_groups, g, t);
}

__attribute__((constructor)) static void init(void) {
	s_groups = sel_registerName("dispatchThreadgroups:threadsPerThreadgroup:");
	class_addMethod(objc_getClass("NSObject"), sel_registerName("dispatchThreadz:threadsPerThreadgroup:"),
		(void (*)(void))dispatch_z, "v@:{?=QQQ}{?=QQQ}");
}
