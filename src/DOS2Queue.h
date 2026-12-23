#pragma once
// v3.17: hai cho lam luong chinh phai dung doi trong tran danh (do bang v3.16, xem handoff muc 33).
//
// 1. Hang doi lenh GPU. Engine tao hang doi chinh chi 32 cho (0x100b1c3bc), ma moi vat the doi hinh trong khung hinh
//    lai xin rieng mot command buffer (0x100b30e1c). Het cho thi luong chinh dung doi GPU, ~20 ms moi khung.
//    -> Hang doi 512 cho. Mo hinh va texture dang nap cung di qua hang doi nay: gioi han 32 cu vo tinh giu cho RAM
//    khong vot len luc nap map, nen hai duong do van bi giu o 32 bang mot semaphore rieng.
// 2. Nhom luong phu WT_W duoc tao voi QOS_CLASS_BACKGROUND (0x1008a25e4) -> bi day sang nhan yeu, doc file bi bop.
//    -> QOS_CLASS_USER_INITIATED, van thap hon luong chinh.
#import "DOS2Engine.h"
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <pthread.h>
#include "fishhook.h"

#define kQueueSlots 512
#define kLoadSlots 32
// Dia chi tro ve sau cac loi goi trong file chay (0 = khong dung)
static uintptr_t gRetNewQueue, gRetDyn, gRetDynBuf, gRetMesh, gRetTex, gRetQos;
static IMP o_newq, o_cb, o_cbu, o_dynbuf;
static void *volatile gBigQ;                                   // hang doi chinh cua engine
static dispatch_semaphore_t gLoadSem;
static int gQueueOn = 0, gQosN = 0;
static int32_t gDynIn = 0, gDynInMax = 0;                      // lenh chep trong khung dang cho GPU
static int64_t gDynBytesIn = 0, gDynBytesMax = 0, gDynBytes = 0, gDynN = 0, gLoadWaitNs = 0;
static __thread size_t tDynBuf;
#ifdef DOS2_TEST
static uintptr_t gRaSeen;
#define SEEN(ra) (gRaSeen = (ra))
#else
#define SEEN(ra) ((void)0)
#endif

static void MaxI32(int32_t *m, int32_t v) { int32_t o = __atomic_load_n(m, __ATOMIC_RELAXED); while (v > o && !__atomic_compare_exchange_n(m, &o, v, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {} }
static void MaxI64(int64_t *m, int64_t v) { int64_t o = __atomic_load_n(m, __ATOMIC_RELAXED); while (v > o && !__atomic_compare_exchange_n(m, &o, v, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {} }

// Song cung command buffer: GPU lam xong, hoac lenh bi bo khong gui, thi deu tra cho.
@interface DOS2CmdToken : NSObject { @public BOOL load; int64_t bytes; }
- (void)keep;
@end
@implementation DOS2CmdToken
- (void)keep {}
- (void)dealloc {
    if (load) dispatch_semaphore_signal(gLoadSem);
    else { __atomic_sub_fetch(&gDynIn, 1, __ATOMIC_RELAXED); __atomic_sub_fetch(&gDynBytesIn, bytes, __ATOMIC_RELAXED); }
}
@end

// void* thay cho id: khong de ARC dong vao doi tuong tra ve cua engine
static void *CmdBuf(void *q, SEL s, IMP orig, uintptr_t ra) {
    void *(*mk)(void *, SEL) = (void *(*)(void *, SEL))(void *)orig;
    SEEN(ra);
    if (q != gBigQ) return mk(q, s);
    BOOL dyn = ra == gRetDyn, load = ra == gRetMesh || ra == gRetTex;
    if (load && dispatch_semaphore_wait(gLoadSem, DISPATCH_TIME_NOW) != 0) {
        uint64_t t = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        if (dispatch_semaphore_wait(gLoadSem, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC)) != 0) {
            load = NO;                                         // khong de game ket: qua 2 giay thi cho qua
            static int once; if (!once++) LogLine(@"HANGDOI: cho nap qua 2 giay, cho qua");
        }
        __atomic_add_fetch(&gLoadWaitNs, (int64_t)(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t), __ATOMIC_RELAXED);
    }
    void *cb = mk(q, s);
    if (!dyn && !load) return cb;
    if (!cb) { if (load) dispatch_semaphore_signal(gLoadSem); return cb; }
    DOS2CmdToken *k = [DOS2CmdToken new];
    k->load = load;
    if (dyn) {
        k->bytes = (int64_t)tDynBuf; tDynBuf = 0;
        __atomic_add_fetch(&gDynN, 1, __ATOMIC_RELAXED); __atomic_add_fetch(&gDynBytes, k->bytes, __ATOMIC_RELAXED);
        MaxI32(&gDynInMax, __atomic_add_fetch(&gDynIn, 1, __ATOMIC_RELAXED));
        MaxI64(&gDynBytesMax, __atomic_add_fetch(&gDynBytesIn, k->bytes, __ATOMIC_RELAXED));
    }
    void (^done)(id) = ^(id c) { (void)c; [k keep]; };
    ((void (*)(void *, SEL, id))(void *)objc_msgSend)(cb, sel_registerName("addCompletedHandler:"), done);
    return cb;
}
static void *h_cb(void *q, SEL s) { return CmdBuf(q, s, o_cb, (uintptr_t)__builtin_return_address(0)); }
static void *h_cbu(void *q, SEL s) { return CmdBuf(q, s, o_cbu, (uintptr_t)__builtin_return_address(0)); }
static void *h_dynbuf(void *d, SEL s, size_t n, size_t opt) {
    uintptr_t ra = (uintptr_t)__builtin_return_address(0);
    SEEN(ra);
    if (ra == gRetDynBuf) tDynBuf = n;
    return ((void *(*)(void *, SEL, size_t, size_t))(void *)o_dynbuf)(d, s, n, opt);
}
static BOOL Swap1(Class c, const char *sel, IMP hook, IMP *orig) {
    Method m = c ? class_getInstanceMethod(c, sel_registerName(sel)) : NULL;
    if (!m) return NO;
    *orig = method_getImplementation(m);                       // gan truoc khi doi, luong khac co the goi ngay
    method_setImplementation(m, hook);
    return YES;
}
static void *h_newq(void *d, SEL s, size_t n) {
    void *(*mk)(void *, SEL, size_t) = (void *(*)(void *, SEL, size_t))(void *)o_newq;
    uintptr_t ra = (uintptr_t)__builtin_return_address(0);
    SEEN(ra);
    if (ra != gRetNewQueue || n >= kQueueSlots) return mk(d, s, n);
    void *q = mk(d, s, kQueueSlots);
    if (!q) return mk(d, s, n);
    if (!o_cb) {
        Class c = object_getClass((__bridge id)q);
        if (!Swap1(c, "commandBuffer", (IMP)h_cb, &o_cb) || !Swap1(c, "commandBufferWithUnretainedReferences", (IMP)h_cbu, &o_cbu)) {
            LogLine(@"HANGDOI: khong gan duoc commandBuffer, giu nhu cu");
            ((void (*)(void *, SEL))(void *)objc_msgSend)(q, sel_registerName("release"));
            return mk(d, s, n);
        }
    }
    gBigQ = q;
    LogLine(@"HANGDOI: hang doi chinh %zu -> %d cho (nap mo hinh/texture van giu %d)", n, kQueueSlots, kLoadSlots);
    return q;
}
static BOOL HookQueue(id dev) {
    if (!dev) return NO;
    gLoadSem = dispatch_semaphore_create(kLoadSlots);
    Class c = object_getClass(dev);
    if (!Swap1(c, "newBufferWithLength:options:", (IMP)h_dynbuf, &o_dynbuf)) return NO;    // chi de dem dung luong
    return Swap1(c, "newCommandQueueWithMaxCommandBufferCount:", (IMP)h_newq, &o_newq);
}
// Goi SAU StartMemTrace: ham dem dung luong can thay dung dia chi tro ve trong file chay
static void InstallQueue(void) {
    if (!gEngineOK) return;
    if (CodeAt(0x100b1c3bc) != 0x52800402 || CodeAt(0x100b30ef4) != 0x52800001 || CodeAt(0x100b30ed4) != 0xaa0003f8) { LogLine(@"HANGDOI: ma lenh khong khop, khong dung"); return; }
    uintptr_t s = (uintptr_t)gSlide;
    gRetNewQueue = 0x100b1c3c4 + s; gRetDyn = 0x100b30efc + s; gRetDynBuf = 0x100b30ed4 + s; gRetMesh = 0x100b1e854 + s; gRetTex = 0x100b24254 + s;
    id (*mk)(void) = (id (*)(void))dlsym(RTLD_DEFAULT, "MTLCreateSystemDefaultDevice");
    gQueueOn = HookQueue(mk ? mk() : nil);
    LogLine(@"HANGDOI: %s", gQueueOn ? "da san sang" : "khong gan duoc, giu nhu cu");
}
// Goi moi 10 giay tren luong chinh
static void QueueTick10(uint64_t framesTotal) {
    static uint64_t lastF; static int64_t lastN, lastB, lastW;
    if (!gBigQ) return;
    int64_t n = __atomic_load_n(&gDynN, __ATOMIC_RELAXED), b = __atomic_load_n(&gDynBytes, __ATOMIC_RELAXED), w = __atomic_load_n(&gLoadWaitNs, __ATOMIC_RELAXED);
    double f = (double)(framesTotal - lastF);
    if (lastF && f > 0)
        LogLine(@"HANGDOI 10s: chep %.0f lan/khung (%.2f MB/khung), cho GPU nhieu nhat %d lenh / %.1f MB, luong nap doi %.0f ms, luong phu nang uu tien=%d",
                (double)(n - lastN) / f, (double)(b - lastB) / 1048576.0 / f, __atomic_exchange_n(&gDynInMax, 0, __ATOMIC_RELAXED),
                (double)__atomic_exchange_n(&gDynBytesMax, 0, __ATOMIC_RELAXED) / 1048576.0, (double)(w - lastW) / 1e6, gQosN);
    lastF = framesTotal; lastN = n; lastB = b; lastW = w;
}

// ---------- Uu tien luong phu ----------
static int (*o_setqos)(pthread_attr_t *, qos_class_t, int);
static int h_setqos(pthread_attr_t *a, qos_class_t c, int rel) {
    uintptr_t ra = (uintptr_t)__builtin_return_address(0);
    SEEN(ra);
    if (c == QOS_CLASS_BACKGROUND && ra == gRetQos) { c = QOS_CLASS_USER_INITIATED; __atomic_add_fetch(&gQosN, 1, __ATOMIC_RELAXED); }
    return o_setqos(a, c, rel);
}
static BOOL HookQos(const void *mh, intptr_t slide) {
    static void *ignored;
    o_setqos = (int (*)(pthread_attr_t *, qos_class_t, int))dlsym(RTLD_DEFAULT, "pthread_attr_set_qos_class_np");
    if (!o_setqos) return NO;
    struct rebinding rb = { "pthread_attr_set_qos_class_np", (void *)h_setqos, &ignored };
    return rebind_symbols_image((void *)mh, slide, &rb, 1) == 0;
}
static BOOL InstallQos(void) {
    if (!gEngineOK) return NO;
    if (CodeAt(0x1008a25e4) != 0x52800121) { LogLine(@"LUONGPHU: ma lenh khong khop, khong dung"); return NO; }
    gRetQos = 0x1008a25f0 + (uintptr_t)gSlide;
    BOOL ok = HookQos(_dyld_get_image_header(0), gSlide);
    LogLine(@"LUONGPHU: %s", ok ? "se tao voi uu tien cao hon" : "khong gan duoc, giu nhu cu");
    return ok;
}
