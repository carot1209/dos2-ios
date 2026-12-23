// Chay tren may macOS (arm64) cua GitHub Actions: hang doi GPU lon va uu tien luong phu.
#import <Foundation/Foundation.h>
#include <pthread/qos.h>
static NSMutableString *gOut;
static void LogLine(NSString *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    NSString *s = [[NSString alloc] initWithFormat:fmt arguments:ap];
    va_end(ap);
    @synchronized (gOut) { [gOut appendFormat:@"%@\n", s]; }
    printf("  log: %s\n", s.UTF8String); fflush(stdout);
}
#pragma clang diagnostic ignored "-Wunused-function"
#define DOS2_TEST 1
#include <os/proc.h>
#define os_proc_available_memory() ((size_t)0)      // chi co tren iOS
static int gTicks = 0;
#include "DOS2Queue.h"
#import <Metal/Metal.h>
static int gBad = 0;
#define CHECK(c, ...) do { BOOL ok_ = (c); printf("%s ", ok_ ? "DAT " : "HONG"); printf(__VA_ARGS__); puts(""); fflush(stdout); if (!ok_) gBad++; } while (0)
#define NOINL __attribute__((noinline))
#define STAY __asm__ volatile("" ::: "memory")               // khong cho goi duoi, de dia chi tro ve nam trong ham nay

NOINL static id<MTLCommandQueue> EngineQueue(id<MTLDevice> d) { id q = [d newCommandQueueWithMaxCommandBufferCount:32]; STAY; return q; }
NOINL static id<MTLCommandBuffer> DynCB(id<MTLCommandQueue> q) { id c = [q commandBuffer]; STAY; return c; }
NOINL static id<MTLCommandBuffer> MeshCB(id<MTLCommandQueue> q) { id c = [q commandBuffer]; STAY; return c; }
NOINL static id<MTLCommandBuffer> TexCB(id<MTLCommandQueue> q) { id c = [q commandBufferWithUnretainedReferences]; STAY; return c; }
NOINL static id<MTLBuffer> DynBuf(id<MTLDevice> d, size_t n) { id b = [d newBufferWithLength:n options:0]; STAY; return b; }
NOINL static void PoolQos(pthread_attr_t *a) { pthread_attr_set_qos_class_np(a, QOS_CLASS_BACKGROUND, 0); STAY; }
NOINL static void OtherQos(pthread_attr_t *a, qos_class_t c) { pthread_attr_set_qos_class_np(a, c, 0); STAY; }
static void *SelfQos(void *a) { *(qos_class_t *)a = qos_class_self(); return NULL; }
static qos_class_t RunQos(pthread_attr_t *a) { qos_class_t q = 0; pthread_t t; pthread_create(&t, a, SelfQos, &q); pthread_join(t, NULL); return q; }

// Xin n lenh ma khong gui, giu lai het. Tra ve so lenh xin duoc trong 'sec' giay.
static int Hold(id<MTLCommandQueue> q, id<MTLCommandBuffer> (*mk)(id<MTLCommandQueue>), int n, double sec, NSMutableArray *keep) {
    __block int got = 0; dispatch_semaphore_t done = dispatch_semaphore_create(0);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        for (int i = 0; i < n; i++) @autoreleasepool { id c = mk(q); @synchronized (keep) { [keep addObject:c]; got++; } }
        dispatch_semaphore_signal(done);
    });
    dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(sec * NSEC_PER_SEC)));
    @synchronized (keep) { return got; }
}
static int FreeLoadSlots(void) { int n = 0; while (n < 100 && dispatch_semaphore_wait(gLoadSem, DISPATCH_TIME_NOW) == 0) n++; for (int i = 0; i < n; i++) dispatch_semaphore_signal(gLoadSem); return n; }

int main(void) {
    @autoreleasepool {
        gOut = [NSMutableString string];
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        CHECK(dev != nil, "co thiet bi Metal");
        if (!dev) return 1;
        // ---- ban cu: dung la bi chan o lenh thu 33 ----
        {
            id<MTLCommandQueue> q = [dev newCommandQueueWithMaxCommandBufferCount:32]; NSMutableArray *k = [NSMutableArray array];
            int n = Hold(q, DynCB, 40, 0.6, k);
            CHECK(n == 32, "hang doi 32 cho nhu ban cu: xin duoc %d/40 roi dung doi", n);
            @synchronized (k) { [k removeAllObjects]; }
            usleep(300000);
        }
        CHECK(HookQueue(dev), "da gan");
        (void)EngineQueue(dev); gRetNewQueue = gRaSeen;
        id<MTLCommandQueue> other = [dev newCommandQueueWithMaxCommandBufferCount:32];
        CHECK(gBigQ == NULL && other, "hang doi khac khong bi doi");
        id<MTLCommandQueue> q = EngineQueue(dev);
        CHECK(gBigQ == (__bridge void *)q, "nhan ra hang doi chinh");
        CHECK([gOut containsString:@"32 -> 256"], "co ghi log");
        @autoreleasepool { (void)DynCB(q); gRetDyn = gRaSeen; (void)MeshCB(q); gRetMesh = gRaSeen; (void)TexCB(q); gRetTex = gRaSeen; (void)DynBuf(dev, 16); gRetDynBuf = gRaSeen; }
        CHECK(gRetDyn && gRetMesh && gRetTex && gRetDynBuf && gRetDyn != gRetMesh && gRetMesh != gRetTex, "phan biet duoc cac noi goi");

        // ---- lenh trong khung hinh: khong bi chan ----
        NSMutableArray *k = [NSMutableArray array];
        gDynN = 0; int n = Hold(q, DynCB, 200, 5, k);
        CHECK(n == 200 && gDynN == 200, "200 lenh trong khung khong bi chan: %d, dem %lld", n, gDynN);
        // ---- lenh nap: van 32 ----
        NSMutableArray *lk = [NSMutableArray array];
        n = Hold(q, MeshCB, 33, 0.6, lk);
        CHECK(n == 32, "lenh nap van bi giu o 32: %d", n);
        @synchronized (lk) { [lk removeObjectAtIndex:0]; }
        usleep(400000); @synchronized (lk) { n = (int)lk.count; }
        CHECK(n == 32, "tra mot cho thi lenh thu 33 di tiep (%d)", n);
        CHECK(gLoadWaitNs > 300000000, "ghi duoc thoi gian doi: %.0f ms", (double)gLoadWaitNs / 1e6);
        @synchronized (k) { [k removeAllObjects]; } @synchronized (lk) { [lk removeAllObjects]; }
        usleep(200000);
        CHECK(FreeLoadSlots() == 32, "du %d cho nap", FreeLoadSlots());

        n = Hold(q, DynCB, 300, 0.6, k);
        CHECK(n == 256, "tran moi la %d", n);
        for (int i = 0; i < 2; i++) { @synchronized (k) { [k removeAllObjects]; } usleep(300000); }

        // ---- chep that, nhieu luong cung luc, giong engine ----
        enum { TH = 4, IT = 1500 };
        InstallGpuTimer(); gDynBytes = 0; uint32_t cb0 = gCbN;
        __block int32_t bad = 0, err = 0; double t0 = CACurrentMediaTime();
        dispatch_group_t g = dispatch_group_create();
        for (int t = 0; t < TH; t++) dispatch_group_async(g, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            id<MTLBuffer> dst = [dev newBufferWithLength:4096 options:MTLResourceStorageModeShared];
            id<MTLCommandBuffer> last = nil;
            for (int i = 0; i < IT; i++) @autoreleasepool {
                id<MTLBuffer> src = DynBuf(dev, 4096);
                memset(src.contents, (i * 7 + t) & 255, 4096);
                id<MTLCommandBuffer> c = t == 0 ? DynCB(q) : t == 1 ? MeshCB(q) : t == 2 ? TexCB(q) : [q commandBuffer];
                __block id keep = src; [c addCompletedHandler:^(id<MTLCommandBuffer> x) { if (x.error) __atomic_add_fetch(&err, 1, __ATOMIC_RELAXED); keep = nil; }];
                id<MTLBlitCommandEncoder> e = [c blitCommandEncoder];
                [e copyFromBuffer:src sourceOffset:0 toBuffer:dst destinationOffset:0 size:4096];
                [e endEncoding]; [c commit]; last = c;
            }
            [last waitUntilCompleted];
            const uint8_t *p = dst.contents; for (int j = 0; j < 4096; j++) if (p[j] != (((IT - 1) * 7 + t) & 255)) { __atomic_add_fetch(&bad, 1, __ATOMIC_RELAXED); break; }
        });
        long to = dispatch_group_wait(g, dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC));
        CHECK(!to, "4 luong x %d lenh chep xong trong %.1f giay, khong ket", IT, CACurrentMediaTime() - t0);
        CHECK(!bad && !err, "du lieu dung (%d sai, %d loi GPU)", bad, err);
        for (int i = 0; i < 200 && gCbIn; i++) usleep(10000);
        CHECK(gCbIn == 0 && gCbN - cb0 == TH * IT && gCbInMax > 0 && gCbInMax <= 256, "dem lenh: %u gui, con %d, nhieu nhat %d", gCbN - cb0, gCbIn, gCbInMax);
        CHECK(FreeLoadSlots() == 32, "du %d cho nap", FreeLoadSlots());
        CHECK(gDynBytes == (int64_t)TH * IT * 4096, "dem dung dung luong: %lld", gDynBytes);
        CHECK(![gOut containsString:@"cho qua"], "khong lan nao phai cho qua");
        QueueTick10(100); (void)DynBuf(dev, 1 << 20); (void)DynCB(q); QueueTick10(110);
        CHECK([gOut containsString:@"HANGDOI 10s: chep"], "co dong HANGDOI 10s");

        // ---- chi phi ----
        double c1 = 0, c0 = 0;
        for (int r = 0; r < 20; r++) {
            @autoreleasepool { double t = CACurrentMediaTime(); for (int i = 0; i < 100; i++) (void)DynCB(q); c1 += CACurrentMediaTime() - t; }
            usleep(20000);
            usleep(20000); @autoreleasepool { void *s = gBigQ; gBigQ = NULL; double t = CACurrentMediaTime(); for (int i = 0; i < 100; i++) (void)DynCB(q); c0 += CACurrentMediaTime() - t; gBigQ = s; }
        }
        printf("  xin lenh: %.2f us -> %.2f us\n", c0 / 2000 * 1e6, c1 / 2000 * 1e6);
        CHECK(c1 / 2000 < c0 / 2000 + 5e-6, "khong ton them dang ke");

        // ---- uu tien luong phu ----
        CHECK(HookQos(_dyld_get_image_header(0), _dyld_get_image_vmaddr_slide(0)), "da gan QoS");
        pthread_attr_t a; pthread_attr_init(&a);
        PoolQos(&a); gRetQos = gRaSeen;
        CHECK(gRetQos != 0 && RunQos(&a) == QOS_CLASS_BACKGROUND, "chua chi dinh dia chi thi giu nguyen");
        PoolQos(&a); qos_class_t v = RunQos(&a);
        CHECK(v == QOS_CLASS_USER_INITIATED && gQosN == 1, "nhom luong phu: 0x%x", v);
        OtherQos(&a, QOS_CLASS_BACKGROUND); v = RunQos(&a); CHECK(v == QOS_CLASS_BACKGROUND, "noi khac xin chay nen: giu nguyen 0x%x", v);
        OtherQos(&a, QOS_CLASS_UTILITY); v = RunQos(&a); CHECK(v == QOS_CLASS_UTILITY, "muc khac: giu nguyen 0x%x", v);
        puts(gBad ? "CO LOI" : "TAT CA DAT");
        return gBad != 0;
    }
}
