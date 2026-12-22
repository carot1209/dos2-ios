// Chay tren may macOS (arm64) cua GitHub Actions: bo cap phat tren file tam. Quan trong nhat: RAM bi tinh co tang khong.
#import <Foundation/Foundation.h>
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
#define CHECK(c, ...) do { BOOL ok_ = (c); printf("%s ", ok_ ? "DAT " : "HONG"); printf(__VA_ARGS__); puts(""); fflush(stdout); if (!ok_) gBad++; } while (0)

// Hai ham goi malloc giong engine, co nhan ngay sau lenh goi (nop de trinh lien ket khong gop hai ham lam mot)
__asm__(".text\n.p2align 2\n"
        "_EngineAlloc: stp x29, x30, [sp, #-16]!\n mov x29, sp\n bl _malloc\n _EngineRet: ldp x29, x30, [sp], #16\n ret\n"
        "_LevelAlloc: stp x29, x30, [sp, #-16]!\n mov x29, sp\n nop\n bl _malloc\n _LevelRet: nop\n ldp x29, x30, [sp], #16\n ret\n");
extern void *EngineAlloc(size_t), *LevelAlloc(size_t);
extern char EngineRet[], LevelRet[];

static size_t PickSize(unsigned r) {
    unsigned k = r >> 28;
    return k < 11 ? 1 + (r >> 6) % 700 : k < 14 ? 700 + (r >> 6) % 32000 : k < 15 ? 32000 + (r >> 6) % 3000 : 66000 + (r >> 6) % 400000;
}
enum { SLOTS = 6000, TH = 6 };
static struct { os_unfair_lock l; uint8_t *p; size_t n; uint8_t tag; } gS[SLOTS];
static int gWrong = 0;
static void Verify(uint8_t *p, size_t n, uint8_t t) {
    size_t step = n > 4096 ? 509 : 1;
    for (size_t i = 0; i < n; i += step) if (p[i] != t) { __atomic_add_fetch(&gWrong, 1, 0); return; }
    if (p[n - 1] != t) __atomic_add_fetch(&gWrong, 1, 0);
}
static void *Worker(void *arg) {                                              // cac luong tra khoi cua nhau
    unsigned r = (unsigned)(uintptr_t)arg * 7919 + 1;
    for (int it = 0; it < 250000; it++) {
        r = r * 1664525u + 1013904223u; int i = (int)((r >> 7) % SLOTS);
        r = r * 1664525u + 1013904223u;
        os_unfair_lock_lock(&gS[i].l);
        if (gS[i].p) {
            Verify(gS[i].p, gS[i].n, gS[i].tag);
            if ((r >> 12 & 7) == 0) {
                size_t n = PickSize(r * 31u); uint8_t *q = realloc(gS[i].p, n);
                Verify(q, n < gS[i].n ? n : gS[i].n, gS[i].tag);
                memset(q, gS[i].tag, n); gS[i].p = q; gS[i].n = n;
            } else { free(gS[i].p); gS[i].p = NULL; }
        } else {
            size_t n = PickSize(r); uint8_t *p = EngineAlloc(n);
            if (!p || ((uintptr_t)p & 15) || malloc_size(p) < n) { __atomic_add_fetch(&gWrong, 1, 0); if (!p) { os_unfair_lock_unlock(&gS[i].l); continue; } }
            gS[i].tag = (uint8_t)(r >> 9); gS[i].p = p; gS[i].n = n; memset(p, gS[i].tag, n);
        }
        os_unfair_lock_unlock(&gS[i].l);
    }
    return NULL;
}
static double Speed(void *(*al)(size_t)) {
    enum { K = 512 }; void *a[K] = {0};
    double t = CACurrentMediaTime();
    for (int i = 0; i < 3000000; i++) { int k = (i * 7) & (K - 1); free(a[k]); a[k] = al(32 + (size_t)(i * 13 & 511)); }
    t = CACurrentMediaTime() - t;
    for (int k = 0; k < K; k++) free(a[k]);
    return t * 1e9 / 3000000;
}
__attribute__((noinline)) static void *Plain(size_t n) { void *volatile p = malloc(n); return p; }

int main(void) {
    @autoreleasepool {
        gOut = [NSMutableString string];
        int badc = 0;
        for (size_t n = 1; n <= kSwSmall; n++) {
            uint32_t c = SwClass(n);
            if (c >= kSwClasses || SwClassSize(c) < n || (c && SwClassSize(c - 1) >= n) || SwClassSize(c) % 16) badc++;
        }
        CHECK(!badc, "bang 40 co: %d sai", badc);
        double plain = Speed(Plain);
        gEngineOK = YES; gSlide = _dyld_get_image_vmaddr_slide(0);
        gSwRetEngine = (uintptr_t)EngineRet; gSwRetLevel = (uintptr_t)LevelRet;
        InstallSwap(NSTemporaryDirectory());                                  // dung thu tu nhu trong dylib
        CHECK(gSwapOn, "da bat vung file tam");
        if (!gSwapOn) { puts("CO LOI"); return 1; }
        StartMemTrace();

        // ---- RAM bi tinh ----
        double f0 = MemFootprint();
        uint8_t *big = Plain(300 << 20); memset(big, 7, 300 << 20);
        double f1 = MemFootprint();
        free(big);
        double f2 = MemFootprint();
        enum { Q = 4800 }; static uint8_t *q[Q];
        for (int i = 0; i < Q; i++) { q[i] = EngineAlloc(65536); memset(q[i], i & 255, 65536); }                                 // 300 MB
        double f3 = MemFootprint(), rs, dt; SwapResident(&rs, &dt);
        CHECK(f1 - f0 > 280, "malloc 300 MB: RAM bi tinh them %.0f MB", f1 - f0);
        CHECK(f3 - f2 < 12, "file tam 300 MB: RAM bi tinh them %.1f MB (nam trong RAM %.0f, chua luu %.0f)", f3 - f2, rs, dt);
        CHECK(rs > 250, "co cham that vao 300 MB");
        // ep he dieu hanh day het ra file roi doc lai
        int ms = msync((void *)gSwBase, gSwMapped, MS_SYNC | MS_INVALIDATE);
        SwapResident(&rs, &dt);
        int bad = 0;
        double t0 = CACurrentMediaTime();
        for (int i = 0; i < Q; i++) for (int k = 0; k < 65536; k += 4093) if (q[i][k] != (i & 255)) { bad++; break; }
        CHECK(ms == 0 && !bad, "day ra file (con trong RAM %.0f MB) roi doc lai: %d khoi sai, %.0f ms", rs, bad, (CACurrentMediaTime() - t0) * 1e3);
        for (int i = 0; i < Q; i++) free(q[i]);
        CHECK(gSwLive == 0, "tra het: con %lld byte", gSwLive);

        // ---- Chon dung noi can chuyen ----
        void *a = EngineAlloc(100), *b = Plain(100), *c = EngineAlloc(9 << 20), *d = LevelAlloc(0x4400000), *e = LevelAlloc(0x6900000), *f = LevelAlloc(100);
        CHECK(SwapOwns(a) && !SwapOwns(b) && !SwapOwns(c) && SwapOwns(d) && SwapOwns(e) && !SwapOwns(f), "chi nhan dung cac loi goi can chuyen");
        memset(d, 1, 0x4400000); memset(e, 2, 0x6900000);
        CHECK(malloc_size(a) >= 100 && malloc_size(d) >= 0x4400000 && malloc_size(b) >= 100, "malloc_size dung");
        MemDump(MemFootprint(), 500);
        CHECK([gOut containsString:@"file tam: game dung"], "co ghi muc dung file tam");
        // thu vien he thong tra / doi co
        void (*sfree)(void *) = dlsym(RTLD_DEFAULT, "free"); void *(*sre)(void *, size_t) = dlsym(RTLD_DEFAULT, "realloc");
        size_t (*sms)(const void *) = dlsym(RTLD_DEFAULT, "malloc_size");
        strcpy(a, "xin chao");
        CHECK(sms(a) >= 100, "he thong nhan ra con tro: %zu", sms(a));
        a = sre(a, 5000);
        CHECK(a && !strcmp(a, "xin chao"), "he thong realloc duoc");
        sfree(a);
        void *n1 = EngineAlloc(4000); memset(n1, 65, 4000);
        @autoreleasepool { NSData *nd = [NSData dataWithBytesNoCopy:n1 length:4000 freeWhenDone:YES]; (void)nd.length; }
        free(b); free(c); free(d); free(e); free(f);
        CHECK(gSwLive == 0, "NSData tu tra, tra het: con %lld byte", gSwLive);

        // ---- Nhieu luong ----
        double t1 = CACurrentMediaTime();
        pthread_t t[TH];
        for (long i = 0; i < TH; i++) pthread_create(&t[i], NULL, Worker, (void *)(i + 1));
        for (int i = 0; i < TH; i++) pthread_join(t[i], NULL);
        double want = 0; for (int i = 0; i < SLOTS; i++) if (gS[i].p) want += (double)gS[i].n;
        CHECK(!gWrong, "6 luong, 1,5 trieu luot: %d loi, %.1f giay", gWrong, CACurrentMediaTime() - t1);
        CHECK(MB(gSwLive) < MB(want) * 1.35, "can %.0f MB, dung %.0f MB, da mo %zu MB", MB(want), MB(gSwLive), gSwMapped >> 20);
        for (int i = 0; i < SLOTS; i++) if (gS[i].p) free(gS[i].p);
        int busy = 0; for (uint32_t i = 0; i < kSwPages; i++) busy += gSwState[i] != SW_FREE;
        CHECK(gSwLive == 0 && busy <= kSwClasses, "tra het: con %lld byte, giu lai %d trang", gSwLive, busy);
        CHECK(fabs(MB(gMemKindLive[MK_SWAP])) < 0.1, "phan do ve 0: %.2f MB", MB(gMemKindLive[MK_SWAP]));

        double sw = Speed(EngineAlloc), pl = Speed(Plain);
        printf("toc do cap+tra: malloc goc %.0f ns, malloc co do %.0f ns, file tam %.0f ns\n", plain, pl, sw);
        CHECK(sw < plain + 120, "khong cham hon nhieu");

        // ---- Het cho thi quay ve malloc thuong ----
        int n = 0; static void *g[400];
        while (n < 400) { g[n] = EngineAlloc(7 << 20); if (!g[n]) break; if (!SwapOwns(g[n++])) break; }
        CHECK(n > 150 && n < 400 && g[n - 1] && !SwapOwns(g[n - 1]), "het file tam sau %d x 7 MB thi dung malloc thuong", n - 1);
        for (int i = 0; i < n; i++) free(g[i]);
        CHECK(gSwLive == 0, "tra het");
        CHECK(![gOut containsString:@"con tro la"], "khong co con tro la");
    }
    printf("%s\n", gBad ? "CO LOI" : "TAT CA DAT");
    return gBad != 0;
}
