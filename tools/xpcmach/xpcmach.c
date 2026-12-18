// xpcmach.dylib (iPhone 7 / 7 Plus iOS 17 port): reach SE 2 framework XPC services that iOS 17 launchd won't attach.
// launchd only attaches a framework's XPCServices/*.xpc to its clients (pid domain) when the service is in the signed
// /System/Library/xpc/launchd.plist; `launchctl bootstrap pid/<pid> <svc>.xpc` is refused. So the service runs as an
// ordinary on-demand launchd job (registered by launchreg) with MachServices { <bundle id> }, and this dylib, loaded through
// an LC_LOAD_WEAK_DYLIB into both sides, bridges the two:
//  - client: -[NSXPCConnection initWithServiceName:] for a listed name -> initWithMachServiceName:<name> options:0
//  - service: +[NSXPCListener serviceListener] in a process whose bundle id is listed -> a Mach listener on that id;
//    -[NSXPCListener resume] on it returns into CFRunLoopRun(), as the XPC-service listener never returns either.
// Listed names: NAMES below.
#include <stddef.h>
typedef void *id; typedef void *SEL; typedef void *Class; typedef void *Method; typedef id (*IMP)(id, SEL, ...);
extern Class objc_getClass(const char *);
extern Method class_getInstanceMethod(Class, SEL);
extern Method class_getClassMethod(Class, SEL);
extern IMP method_setImplementation(Method, IMP);
extern SEL sel_registerName(const char *);
extern id objc_msgSend(id, SEL, ...);
extern id CFStringCreateWithCString(void *, const char *, unsigned);
extern int CFStringGetCString(id, char *, long, unsigned);
extern void CFRunLoopRun(void);
extern void *CFBundleGetMainBundle(void);
extern id CFBundleGetIdentifier(void *);
extern int strcmp(const char *, const char *);
extern void syslog(int, const char *, ...);
#define UTF8 0x08000100

static const char *NAMES[] = { "com.apple.NTKFaceSnapshotService", 0 };
static const char *listed(id s) {
	static char buf[256];
	if (!s || !CFStringGetCString(s, buf, sizeof buf, UTF8)) return 0;
	for (int i = 0; NAMES[i]; i++) if (!strcmp(buf, NAMES[i])) return NAMES[i];
	return 0;
}

static IMP orig_conn_init, orig_listener, orig_resume;
static id our_listener;
static int in_resume;   // -[NSXPCListener resume] asks +serviceListener whether self is the XPC-service listener

static id conn_init(id self, SEL cmd, id name) {
	if (listed(name)) {
		syslog(5, "xpcmach: connection to %s via Mach name", listed(name));
		return ((id (*)(id, SEL, id, unsigned long))objc_msgSend)(self, sel_registerName("initWithMachServiceName:options:"), name, 0);
	}
	return ((id (*)(id, SEL, id))orig_conn_init)(self, cmd, name);
}

static id service_listener(id cls, SEL cmd) {
	void *mb = CFBundleGetMainBundle();
	id bid = mb ? CFBundleGetIdentifier(mb) : 0;
	if (listed(bid) && !in_resume) {
		if (!our_listener) {
			id l = objc_msgSend(objc_getClass("NSXPCListener"), sel_registerName("alloc"));
			our_listener = ((id (*)(id, SEL, id))objc_msgSend)(l, sel_registerName("initWithMachServiceName:"), bid);
			syslog(5, "xpcmach: %s listens on its Mach name", listed(bid));
		}
		return our_listener;
	}
	return ((id (*)(id, SEL))orig_listener)(cls, cmd);
}

static void listener_resume(id self, SEL cmd) {
	int ours = self && self == our_listener;
	if (ours) in_resume = 1;
	((void (*)(id, SEL))orig_resume)(self, cmd);
	if (ours) { in_resume = 0; for (;;) CFRunLoopRun(); }
}

__attribute__((constructor)) static void xpcmach_init(void) {
	Class c = objc_getClass("NSXPCConnection"), l = objc_getClass("NSXPCListener");
	Method m;
	if (c && (m = class_getInstanceMethod(c, sel_registerName("initWithServiceName:")))) orig_conn_init = method_setImplementation(m, (IMP)conn_init);
	if (l && (m = class_getClassMethod(l, sel_registerName("serviceListener")))) orig_listener = method_setImplementation(m, (IMP)service_listener);
	if (l && (m = class_getInstanceMethod(l, sel_registerName("resume")))) orig_resume = method_setImplementation(m, (IMP)listener_resume);
}
