// Chay tren may macOS cua GitHub Actions: kiem tra phan do RAM va phan bo qua Game Center bang API that.
#import <Foundation/Foundation.h>
#import <GameKit/GameKit.h>
#import <Metal/Metal.h>
#include <os/proc.h>
#define os_proc_available_memory() ((size_t)1 << 30)      // ham nay chi co tren iOS
static void LogLine(NSString *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    NSString *s = [[NSString alloc] initWithFormat:fmt arguments:ap];
    va_end(ap);
    printf("  log: %s\n", s.UTF8String); fflush(stdout);
}
#pragma clang diagnostic ignored "-Wunused-function"
#include "DOS2Mem.h"
#include "DOS2GameCenter.h"

extern void *cxx_new(size_t) __asm__("__Znwm");
extern void cxx_del(void *) __asm__("__ZdlPv");
static int gBad = 0;
#define CHECK(c, ...) do { BOOL ok_ = (c); printf("%s ", ok_ ? "DAT " : "HONG"); printf(__VA_ARGS__); puts(""); if (!ok_) gBad++; } while (0)
// volatile: trinh bien dich coi malloc la khong dung toi bien toan cuc nen co the dung lai gia tri cu
static double Live(int k) { return MB(*(volatile int64_t *)&gMemKindLive[k]); }

__attribute__((noinline)) static void *AllocA(size_t n) { void *volatile p = malloc(n); return p; }
__attribute__((noinline)) static void *AllocB(size_t n) { void *volatile p = cxx_new(n); return p; }

static int64_t gReal = 0;
static void *Worker(void *arg) {
    unsigned r = (unsigned)(uintptr_t)arg * 7919 + 1;
    enum { N = 40000 };
    void **P = calloc(N, sizeof *P); size_t *S = calloc(N, sizeof *S); char *K = calloc(N, 1);
    for (int it = 0; it < 800000; it++) {
        r = r * 1664525u + 1013904223u; int i = (int)((r >> 8) % N);
        if (P[i]) {
            if ((r >> 28) < 3 && !K[i]) { size_t n = S[i] * 2; P[i] = realloc(P[i], n); __atomic_add_fetch(&gReal, (int64_t)(n - S[i]), 0); S[i] = n; continue; }
            __atomic_sub_fetch(&gReal, (int64_t)S[i], 0);
            if (K[i]) cxx_del(P[i]); else free(P[i]);
            P[i] = NULL;
        } else {
            r = r * 1664525u + 1013904223u; unsigned k = r >> 28;
            size_t n = k < 12 ? 16 + (r >> 8) % 600 : k < 15 ? 1000 + (r >> 8) % 30000 : 65536 + (r >> 8) % 100000;
            K[i] = (r >> 5) & 1; P[i] = K[i] ? AllocB(n) : AllocA(n); S[i] = n; __atomic_add_fetch(&gReal, (int64_t)n, 0);
        }
    }
    static os_unfair_lock l = OS_UNFAIR_LOCK_INIT; static int done = 0;
    os_unfair_lock_lock(&l); done++; os_unfair_lock_unlock(&l);
    while (__atomic_load_n(&done, 0) < 4) usleep(1000);
    if ((uintptr_t)arg == 1) {
        double real = MB(gReal), est = Live(MK_MALLOC) - 100;       // tru khoi 100 MB cua main
        CHECK(fabs(est - real) < real * 0.04, "4 luong: that %.1f MB, uoc %.1f MB, bo %u mau", real, est, gMemDrop);
    }
    usleep(300000);
    for (int i = 0; i < N; i++) if (P[i]) { if (K[i]) cxx_del(P[i]); else free(P[i]); }
    free(P); free(S); free(K);
    return NULL;
}
static double Speed(void) {
    double t = CACurrentMediaTime();
    for (int i = 0; i < 3000000; i++) { void *p = AllocA(64 + (size_t)(i & 255)); free(p); }
    return (CACurrentMediaTime() - t) * 1e9 / 3000000;
}

int main(void) {
    @autoreleasepool {
        double before = Speed();
        gEngineOK = YES; gSlide = _dyld_get_image_vmaddr_slide(0);
        StartMemTrace();
        CHECK(o_malloc && o_free && o_new, "da gan ham cap phat");
        double base = Live(MK_MALLOC);
        void *big = AllocA(100 << 20);
        memset(big, 1, 100 << 20);
        CHECK(fabs(Live(MK_MALLOC) - base - 100) < 0.5, "khoi 100 MB: %.1f", Live(MK_MALLOC) - base);
        void *m = mmap(NULL, 32 << 20, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
        CHECK(fabs(Live(MK_MMAP) - 32) < 0.5, "mmap 32 MB: %.1f", Live(MK_MMAP));
        munmap(m, 32 << 20);
        pthread_t t[4];
        for (long i = 0; i < 4; i++) pthread_create(&t[i], NULL, Worker, (void *)(i + 1));
        for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
        CHECK(fabs(Live(MK_MALLOC) - base - 100) < 1, "sau khi tra: con %.2f MB (dung la 100)", Live(MK_MALLOC) - base);
        int deep = 0; for (int i = 0; i < kMemSites; i++) deep = MAX(deep, gMemSite[i].depth);
        CHECK(deep >= 2, "day goi ham sau %d tang", deep);
        if (gMemDev) {
            id<MTLDevice> d = gMemDev;
            @autoreleasepool {
                MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:2048 height:2048 mipmapped:NO];
                id<MTLTexture> a = [d newTextureWithDescriptor:td];
                id<MTLBuffer> b = [d newBufferWithLength:8 << 20 options:0];
                CHECK(Live(MK_TEX) > 15 && Live(MK_BUF) > 7.9, "Metal: texture %.1f MB, buffer %.1f MB", Live(MK_TEX), Live(MK_BUF));
                MemDump(MemFootprint(), 500);
                (void)a.width; (void)b.length;
            }
            CHECK(Live(MK_TEX) < 0.1 && Live(MK_BUF) < 0.1, "Metal da tra het: %.1f / %.1f", Live(MK_TEX), Live(MK_BUF));
        } else { puts("BO QUA phan Metal: may ao khong co GPU"); MemDump(MemFootprint(), 500); }
        free(big);
        CHECK(fabs(Live(MK_MALLOC) - base) < 1, "tra het: %.2f MB", Live(MK_MALLOC) - base);
        double after = Speed();
        printf("toc do cap phat+tra: %.0f ns -> %.0f ns\n", before, after);
        CHECK(after < before + 60, "khong lam cham nhieu");

        InstallGameCenterSkip();
        __block int called = 0; __block BOOL nilVC = NO;
        GKLocalPlayer *p = [GKLocalPlayer localPlayer];
        p.authenticateHandler = ^(NSViewController *vc, NSError *e) { called++; nilVC = vc == nil && e != nil; };
        [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.5]];
        CHECK(called == 1 && nilVC, "Game Center: ham cua game duoc goi %d lan, khong co man dang nhap", called);
        CHECK(!p.isAuthenticated && p.authenticateHandler != nil, "Game Center: bao chua dang nhap");
    }
    printf("%s\n", gBad ? "CO LOI" : "TAT CA DAT");
    return gBad != 0;
}
