// Chay tren may macOS cua GitHub Actions: phan cap RAM do hoa theo nhu cau, bang Metal that, goi giong het engine.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <os/proc.h>
#define os_proc_available_memory() ((size_t)1 << 30)      // ham nay chi co tren iOS
static NSMutableString *gOut;
static void LogLine(NSString *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    NSString *s = [[NSString alloc] initWithFormat:fmt arguments:ap];
    va_end(ap);
    @synchronized (gOut) { [gOut appendFormat:@"%@\n", s]; }
    printf("  log: %s\n", s.UTF8String); fflush(stdout);
}
#pragma clang diagnostic ignored "-Wunused-function"
#include "DOS2Mem.h"
static int gBad = 0;
#define CHECK(c, ...) do { BOOL ok_ = (c); printf("%s ", ok_ ? "DAT " : "HONG"); printf(__VA_ARGS__); puts(""); if (!ok_) gBad++; } while (0)

// Dung selector tran nhu engine (khong ARC): giu/tra bang tay
static void *EHeap(void *dev, void *desc) { return ((void *(*)(void *, SEL, void *))(void *)objc_msgSend)(dev, sel_registerName("newHeapWithDescriptor:"), desc); }
static void *EBuf(void *heap, size_t n) { return ((void *(*)(void *, SEL, size_t, size_t))(void *)objc_msgSend)(heap, sel_registerName("newBufferWithLength:options:"), n, 0x20); }
static void ERel(void *o) { ((void (*)(void *, SEL))(void *)objc_msgSend)(o, sel_registerName("release")); }

enum { N = 6000 };
static void *gB[N]; static uint32_t gLen[N];
static void Fill(id<MTLDevice> dev, id<MTLCommandQueue> q, void *heap, int from, int to) {      // giong 0x100b1e7f8..0x100b1e8b0
    for (int i = from; i < to; i++) {
        @autoreleasepool {
            uint32_t r = (uint32_t)i * 2654435761u >> 12;
            gLen[i] = i % 500 == 7 ? (6u << 20) : ((256 + r % 60000) & ~3u);
            gB[i] = EBuf(heap, gLen[i]);
            if (!gB[i]) continue;
            id<MTLBuffer> up = [dev newBufferWithLength:gLen[i] options:0];
            uint32_t *w = up.contents; for (uint32_t k = 0; k < gLen[i] / 4; k++) w[k] = (uint32_t)i * 31u + k;
            id<MTLCommandBuffer> cb = [q commandBuffer];
            id<MTLBlitCommandEncoder> e = [cb blitCommandEncoder];
            [e copyFromBuffer:up sourceOffset:0 toBuffer:(__bridge id<MTLBuffer>)gB[i] destinationOffset:0 size:gLen[i]];
            [e endEncoding]; [cb commit];
        }
    }
}
static int Wrong(id<MTLDevice> dev, id<MTLCommandQueue> q, int step) {
    int bad = 0;
    for (int i = 0; i < N; i += step) {
        if (!gB[i]) continue;
        @autoreleasepool {
            id<MTLBuffer> dn = [dev newBufferWithLength:gLen[i] options:0];
            id<MTLCommandBuffer> cb = [q commandBuffer];
            id<MTLBlitCommandEncoder> e = [cb blitCommandEncoder];
            [e copyFromBuffer:(__bridge id<MTLBuffer>)gB[i] sourceOffset:0 toBuffer:dn destinationOffset:0 size:gLen[i]];
            [e endEncoding]; [cb commit]; [cb waitUntilCompleted];
            uint32_t *w = dn.contents; for (uint32_t k = 0; k < gLen[i] / 4; k++) if (w[k] != (uint32_t)i * 31u + k) { bad++; break; }
        }
    }
    return bad;
}
int main(void) {
    @autoreleasepool {
        gOut = [NSMutableString string];
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        if (!dev) { puts("HONG may thu khong co Metal, chua kiem tra duoc gi"); return 1; }
        id<MTLCommandQueue> q = [dev newCommandQueue];
        gEngineOK = YES; gSlide = _dyld_get_image_vmaddr_slide(0);
        InstallHeapGrow();                                                    // dung thu tu nhu trong dylib
        StartMemTrace();
        double base = MB(dev.currentAllocatedSize);
        void *heap;
        @autoreleasepool {
            MTLHeapDescriptor *d = [MTLHeapDescriptor new]; d.size = 0xf500000; d.storageMode = MTLStorageModePrivate;
            heap = EHeap((__bridge void *)dev, (__bridge void *)d);
            MTLHeapDescriptor *s = [MTLHeapDescriptor new]; s.size = 48 << 20; s.storageMode = MTLStorageModePrivate;
            void *other = EHeap((__bridge void *)dev, (__bridge void *)s);
            CHECK(other && object_getClass((__bridge id)other) != [DOS2HeapPool class] && ((__bridge id<MTLHeap>)other).size >= 48 << 20, "heap khac cua engine giu nguyen");
            ERel(other);
        }
        CHECK(heap && object_getClass((__bridge id)heap) == [DOS2HeapPool class], "heap 245 MB da duoc thay");
        CHECK(MB(dev.currentAllocatedSize) - base < 4, "luc mo game: them %.1f MB (ban cu 245)", MB(dev.currentAllocatedSize) - base);
        DOS2HeapPool *p = gPool;
        Fill(dev, q, heap, 0, N);
        int nil_ = 0; double need = 0;
        for (int i = 0; i < N; i++) { if (!gB[i]) nil_++; need += MB(gLen[i]); }
        double got = MB(dev.currentAllocatedSize) - base;
        CHECK(!nil_, "%d buffer deu xin duoc (%d loi)", N, nil_);
        CHECK(got < need * 1.1 + 32, "can %.0f MB, xin %.0f MB, %lu khoi", need, got, (unsigned long)p.chunkCount);
        CHECK(Wrong(dev, q, 7) == 0, "du lieu trong buffer dung");
        void *volatile keep = malloc(20 << 20);                               // de bang gop theo ham co gi ma ghi
        MemDump(MemFootprint(), 500);
        free(keep);
        CHECK([gOut containsString:@"heap Metal"] && [gOut containsString:@"RAMCT 1> "], "co ghi muc dung heap va bang gop theo ham");
        // tra xen ke roi xin lai, lap lai nhu doi ban do
        for (int round = 0; round < 3; round++) {
            for (int i = round; i < N; i += 2) if (gB[i]) { ERel(gB[i]); gB[i] = NULL; }
            for (int i = round; i < N; i += 2) Fill(dev, q, heap, i, i + 1);
        }
        CHECK(Wrong(dev, q, 11) == 0, "du lieu van dung sau khi tra va xin lai");
        double again = MB(dev.currentAllocatedSize) - base;
        CHECK(again < need * 1.25 + 48, "khong phinh ra: %.0f MB", again);
        // nhieu luong cung xin
        int fail = 0; int *pf = &fail;                                // bo dem rieng, khong lan voi loi truoc do
        dispatch_apply(8, dispatch_get_global_queue(0, 0), ^(size_t t) {
            for (int k = 0; k < 2000; k++) { void *b = EBuf(heap, 1000 + (t * 7919 + (size_t)k * 104729) % 90000); if (!b) __atomic_add_fetch(pf, 1, 0); else ERel(b); }
        });
        CHECK(!fail, "8 luong cung xin/tra: %d loi", fail);
        for (int i = 0; i < N; i++) if (gB[i]) { ERel(gB[i]); gB[i] = NULL; }
        id<MTLCommandBuffer> last = [q commandBuffer]; [last commit]; [last waitUntilCompleted];
        usleep(200000);
        [p trim];
        CHECK(p.chunkCount == 0 && MB(dev.currentAllocatedSize) - base < 8, "tra het: con %lu khoi, %.1f MB", (unsigned long)p.chunkCount, MB(dev.currentAllocatedSize) - base);
        CHECK(MB(gMemKindLive[MK_HEAP]) < 0.1, "phan do heap ve 0: %.1f MB", MB(gMemKindLive[MK_HEAP]));
    }
    printf("%s\n", gBad ? "CO LOI" : "TAT CA DAT");
    return gBad != 0;
}
