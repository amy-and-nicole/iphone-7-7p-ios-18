// dmfix: makes the iOS 15 Compass app work on iOS 17 with the iOS 15 AOP firmware. Loaded by a weak LC_LOAD_DYLIB
// (tools/locspoof/add_weak_dylib.py) in Compass.app's binary.
// In-app CoreMotion fusion never produces a CMDeviceMotion here (CompassMotionManager.deviceMotion is nil every frame;
// CoreMotion reaches IOKit through direct shared-cache stubs, so the 88 -> 100 padding interpose below does not reach
// it). locationd does work (locspoof fixes its AOP sizes) and computes a correct heading, so dmfix:
//  - starts its own CLLocationManager heading updates (cur_heading),
//  - when deviceMotion is nil, returns the app's own CompassTestDeviceMotion with that heading and a low-passed
//    accelerometer gravity (the crosshair level),
//  - maps reference frames 4/8 to 2 and swizzles -[CMDeviceMotion heading]/magneticField as a fallback.
#include <stdint.h>
#include <stddef.h>
extern void *memcpy(void *, const void *, size_t);
extern void IOHIDEventGetVendorDefinedData(const void *ev, uint8_t **data, long *len);
extern void syslog(int, const char *, ...);
static int said;
static uint8_t ring[64][104];
static uint32_t idx;
static void my_IOHIDEventGetVendorDefinedData(const void *ev, uint8_t **data, long *len) {
    IOHIDEventGetVendorDefinedData(ev, data, len);
    if (data && *data && len && *len == 88 && (*data)[0] == 2) {
        uint8_t *b = ring[__atomic_fetch_add(&idx, 1, __ATOMIC_RELAXED) & 63];
        memcpy(b, *data, 88);
        for (int i = 88; i < 100; i++) b[i] = 0;
        *data = b; *len = 100;
        if (!said) { said = 1; syslog(5, "dmfix: padding device-motion reports 88 -> 100"); }
    }
}
__attribute__((used)) static const struct { const void *rep, *orig; } interposers[] __attribute__((section("__DATA,__interpose"))) = {
    { (const void *)my_IOHIDEventGetVendorDefinedData, (const void *)IOHIDEventGetVendorDefinedData },
};

__attribute__((constructor)) static void dmfix_init(void) { syslog(5, "dmfix: loaded"); }

// ---- Compass app shim (v2). In an app process the iOS 17 CoreMotion reads the AOP device-motion HID stream itself
// (cache-internal calls: the interposer above never sees them), so magnetic-north device motion (88-byte type 2
// reports) stays dead. locationd's heading works (locspoof pads the same reports there). So, in-process:
//  - -[CMMotionManager startDeviceMotionUpdatesUsingReferenceFrame:(toQueue:withHandler:)] with a magnetic or true
//    north frame (4, 8) starts the gyro-only frame 2 (xArbitraryCorrectedZVertical) instead: gravity/attitude work;
//  - a CLLocationManager started here supplies -[CMDeviceMotion heading] (magnetic heading, degrees);
//  - -[CMDeviceMotion magneticField] reports accuracy High.
typedef void *id; typedef void *SEL; typedef void *Class; typedef void *Method; typedef void (*IMP)(void);
extern Class objc_getClass(const char *);
extern SEL sel_registerName(const char *);
extern Method class_getInstanceMethod(Class, SEL);
extern IMP method_getImplementation(Method);
extern IMP method_setImplementation(Method, IMP);
extern Class objc_allocateClassPair(Class, const char *, size_t);
extern void objc_registerClassPair(Class);
extern int class_addMethod(Class, SEL, IMP, const char *);
extern void objc_msgSend(void);
static IMP o_start, o_startq, o_heading, o_magfield;
static id locmgr;
static volatile double cur_heading = -1;
static void heading_cb(id self, SEL _c, id mgr, id heading) {
    double h = ((double (*)(id, SEL))objc_msgSend)(heading, sel_registerName("magneticHeading"));
    if (h >= 0) { cur_heading = h; if (said < 2) { said = 2; syslog(5, "dmfix: CLHeading %.1f", h); } }
}
static int should_cb(id self, SEL _c, id mgr) { return 0; }
static void start_heading(void) {
    if (locmgr) return;
    Class C = objc_getClass("CLLocationManager");
    if (!C) { syslog(5, "dmfix: no CLLocationManager"); return; }
    Class D = objc_allocateClassPair(objc_getClass("NSObject"), "DMFixHeadingDelegate", 0);
    if (D) {
        class_addMethod(D, sel_registerName("locationManager:didUpdateHeading:"), (IMP)heading_cb, "v32@0:8@16@24");
        class_addMethod(D, sel_registerName("locationManagerShouldDisplayHeadingCalibration:"), (IMP)should_cb, "B24@0:8@16");
        objc_registerClassPair(D);
    } else D = objc_getClass("DMFixHeadingDelegate");
    id del = ((id (*)(id, SEL))objc_msgSend)(((id (*)(Class, SEL))objc_msgSend)(D, sel_registerName("alloc")), sel_registerName("init"));
    locmgr = ((id (*)(id, SEL))objc_msgSend)(((id (*)(Class, SEL))objc_msgSend)(C, sel_registerName("alloc")), sel_registerName("init"));
    ((void (*)(id, SEL, id))objc_msgSend)(locmgr, sel_registerName("setDelegate:"), del);
    ((void (*)(id, SEL, double))objc_msgSend)(locmgr, sel_registerName("setHeadingFilter:"), 0.5);
    ((void (*)(id, SEL))objc_msgSend)(locmgr, sel_registerName("startUpdatingHeading"));
    syslog(5, "dmfix: started CLLocationManager heading updates");
}
static unsigned long fixframe(unsigned long f) { return (f == 4 || f == 8) ? 2 : f; }
static void my_start(id self, SEL c, unsigned long f) {
    syslog(5, "dmfix: startDeviceMotionUpdatesUsingReferenceFrame %lu -> %lu", f, fixframe(f));
    start_heading();
    ((void (*)(id, SEL, unsigned long))o_start)(self, c, fixframe(f));
}
static void my_startq(id self, SEL c, unsigned long f, id q, id h) {
    syslog(5, "dmfix: startDeviceMotionUpdatesUsingReferenceFrame:toQueue: %lu -> %lu", f, fixframe(f));
    start_heading();
    ((void (*)(id, SEL, unsigned long, id, id))o_startq)(self, c, fixframe(f), q, h);
}
static double my_heading(id self, SEL c) {
    if (cur_heading >= 0) return cur_heading;
    return ((double (*)(id, SEL))o_heading)(self, c);
}
typedef struct { double x, y, z; int accuracy; } calfield;
static calfield my_magfield(id self, SEL c) {
    calfield r = ((calfield (*)(id, SEL))o_magfield)(self, c);
    if (cur_heading >= 0) r.accuracy = 2;
    return r;
}
static void swz(const char *cls, const char *sel, IMP rep, IMP *orig) {
    Class C = objc_getClass(cls); Method m = C ? class_getInstanceMethod(C, sel_registerName(sel)) : 0;
    if (!m) { syslog(5, "dmfix: no -[%s %s]", cls, sel); return; }
    *orig = method_setImplementation(m, rep);
}
static IMP o_cdm;
// iOS 17 CoreMotion never produces a CMDeviceMotion here (nil every frame), so when it is nil hand the app its own
// CompassTestDeviceMotion (settable heading + gravity): heading from CLLocationManager (locationd), gravity from a
// low-passed accelerometer (that HID stream works in-process).
typedef struct { double x, y, z; } v3;
static id fake, accmgr;
static v3 grav;
static id fake_motion(void) {
    if (cur_heading < 0) return 0;
    if (!fake) {
        Class T = objc_getClass("CompassTestDeviceMotion");
        Class M = objc_getClass("CMMotionManager");
        if (!T || !M) return 0;
        fake = ((id (*)(id, SEL))objc_msgSend)(((id (*)(Class, SEL))objc_msgSend)(T, sel_registerName("alloc")), sel_registerName("init"));
        accmgr = ((id (*)(id, SEL))objc_msgSend)(((id (*)(Class, SEL))objc_msgSend)(M, sel_registerName("alloc")), sel_registerName("init"));
        ((void (*)(id, SEL, double))objc_msgSend)(accmgr, sel_registerName("setAccelerometerUpdateInterval:"), 0.02);
        ((void (*)(id, SEL))objc_msgSend)(accmgr, sel_registerName("startAccelerometerUpdates"));
        grav.z = -1;
        syslog(5, "dmfix: using CompassTestDeviceMotion %p", fake);
    }
    id ad = ((id (*)(id, SEL))objc_msgSend)(accmgr, sel_registerName("accelerometerData"));
    if (ad) {
        v3 a = ((v3 (*)(id, SEL))objc_msgSend)(ad, sel_registerName("acceleration"));
        grav.x += 0.15 * (a.x - grav.x); grav.y += 0.15 * (a.y - grav.y); grav.z += 0.15 * (a.z - grav.z);
    }
    ((void (*)(id, SEL, double))objc_msgSend)(fake, sel_registerName("setHeading:"), cur_heading);
    ((void (*)(id, SEL, v3))objc_msgSend)(fake, sel_registerName("setGravity:"), grav);
    return fake;
}
static id my_cdm(id self, SEL c) {
    id r = ((id (*)(id, SEL))o_cdm)(self, c);
    if (!r) r = fake_motion();
    return r;
}
__attribute__((constructor)) static void dmfix_compass_init(void) {
    swz("CompassMotionManager", "deviceMotion", (IMP)my_cdm, &o_cdm);
    swz("CMMotionManager", "startDeviceMotionUpdatesUsingReferenceFrame:", (IMP)my_start, &o_start);
    swz("CMMotionManager", "startDeviceMotionUpdatesUsingReferenceFrame:toQueue:withHandler:", (IMP)my_startq, &o_startq);
    swz("CMDeviceMotion", "heading", (IMP)my_heading, &o_heading);
    swz("CMDeviceMotion", "magneticField", (IMP)my_magfield, &o_magfield);
    syslog(5, "dmfix: compass shim installed");
}
