// Chay tren macOS arm64 cua GitHub Actions: giu nong trang hay dung cua file tam.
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
#include "DOS2Warm.h"
static int gBad = 0;
#define CHECK(c, ...) do { BOOL ok_ = (c); printf("%s ", ok_ ? "DAT " : "HONG"); printf(__VA_ARGS__); puts(""); fflush(stdout); if (!ok_) gBad++; } while (0)
static void Out(void) { if (msync((void *)gSwBase, gSwMapped, MS_SYNC | MS_INVALIDATE) != 0) printf("  msync loi %d\n", errno); }
static uint32_t InRam(uint8_t **q, int a, int b) {                            // so trang 16 KB dang trong RAM cua cac khoi 64 KB
    uint32_t n = 0; char v[4];
    for (int i = a; i < b; i++) if (mincore(q[i], 65536, v) == 0) for (int k = 0; k < 4; k++) n += v[k] & MINCORE_INCORE ? 1 : 0;
    return n;
}
static int Wrong(uint8_t **q, int a, int b) { int bad = 0; for (int i = a; i < b; i++) for (int k = 0; k < 65536; k += 4093) if (q[i][k] != (uint8_t)(i * 7 + 1)) { bad++; break; } return bad; }
static void Use(uint8_t **q, int a, int b) { for (int i = a; i < b; i++) for (int k = 0; k < 4; k++) (void)*(volatile uint8_t *)(q[i] + k * 16384); }

enum { SLOTS = 3000, TH = 4 };
static struct { os_unfair_lock l; uint8_t *p; size_t n; uint8_t tag; } gS[SLOTS];
static int gWrong = 0; static volatile BOOL gStop = NO; static uint64_t gOps = 0;
static void *Worker(void *arg) {
    unsigned r = (unsigned)(uintptr_t)arg * 7919 + 1;
    while (!gStop) {
        r = r * 1664525u + 1013904223u; int i = (int)((r >> 7) % SLOTS);
        os_unfair_lock_lock(&gS[i].l);
        if (gS[i].p) {
            if (gS[i].p[0] != gS[i].tag || gS[i].p[gS[i].n - 1] != gS[i].tag) __atomic_add_fetch(&gWrong, 1, 0);
            SwapFree(gS[i].p); gS[i].p = NULL;
        } else {
            size_t n = (r >> 28) < 12 ? 1 + (r >> 5) % 30000 : 33000 + (r >> 5) % 300000;
            if ((gS[i].p = SwapAlloc(n))) { gS[i].n = n; gS[i].tag = (uint8_t)r; memset(gS[i].p, (uint8_t)r, n); }
        }
        os_unfair_lock_unlock(&gS[i].l);
        __atomic_add_fetch(&gOps, 1, 0);
    }
    return NULL;
}
int main(void) {
    @autoreleasepool {
        gOut = [NSMutableString string];
        CHECK(vm_page_size == kWmPage, "trang 16 KB nhu iPhone");
        gSwapOn = SwapInit(NSTemporaryDirectory());
        CHECK(gSwapOn, "da tao file tam");
        if (!gSwapOn) { puts("CO LOI"); return 1; }
        enum { Q = 2048, A = 512 };                                           // 128 MB; 32 MB dau la phan "hay dung"
        static uint8_t *q[Q];
        for (int i = 0; i < Q; i++) { q[i] = SwapAlloc(65536); memset(q[i], i * 7 + 1, 65536); }
        WmStat r = WmScan(YES, 0);
        CHECK(!r.bad && r.used == Q * 4 && r.in == Q * 4, "quet: dung %u trang, trong RAM %u", r.used, r.in);
        CHECK(!r.back && !r.hot, "cap phat lan dau khong bi coi la doc lai (%u)", r.back);
        Out(); r = WmScan(YES, 0);
        double a, b; SwapResident(&a, &b);
        CHECK(r.in < Q * 4 / 20, "ep ra file: quet thay con %.0f MB, he thong bao %.0f MB", r.in / 64.0, a);
        CHECK(!r.hot && !r.pre, "chua ai doc lai thi khong giu gi");

        // game doc lai 32 MB -> chi 32 MB do duoc giu nong
        Use(q, 0, A); r = WmScan(YES, 0);
        CHECK(r.back >= A * 4 && r.back < A * 4 * 5 / 4, "nhan ra %u trang bi doc lai (that %d)", r.back, A * 4);
        CHECK(r.hot == r.back && r.group[WM_BIG] == r.back, "giu nong %u trang, dung nhom", r.hot);
        uint32_t hot = r.hot;
        Out(); CHECK(InRam(q, 0, A) < A / 4, "lai bi day ra het (con %u trang)", InRam(q, 0, A));
        r = WmScan(YES, 0); CHECK(r.pre == gWmBudget, "nap truoc %u trang, dung muc toi da moi vong", r.pre);
        r = WmScan(YES, 0); uint32_t p2 = r.pre; r = WmScan(YES, 0);
        CHECK(InRam(q, 0, A) == A * 4, "sau 3 vong phan hay dung da nam san trong RAM: %u/%d (nap them %u)", InRam(q, 0, A), A * 4, p2);
        CHECK(InRam(q, A + A / 2, Q) < (Q - A) / 5, "phan it dung khong bi keo vao: %u trang", InRam(q, A + A / 2, Q));
        CHECK(!r.back && r.hot == hot, "trang tu nap khong bi dem la game doc lai (%u), van giu %u", r.back, r.hot);
        CHECK(!Wrong(q, 0, Q), "du lieu nguyen ven");

        // tat: chi do, khong cham
        Out(); r = WmScan(NO, 0); CHECK(!r.pre && InRam(q, 0, A) < A / 4, "tat thi khong nap truoc");

        // tran: 128 MB cung bi doc lai mot luc, chi giu 40 MB, khong bo sach
        memset(gWmHot, 0, sizeof gWmHot); memset(gWmTimes, 0, sizeof gWmTimes);
        uint32_t cap = gWmCap; gWmCap = 2560;
        Out(); WmScan(NO, 0); Use(q, 0, Q); r = WmScan(NO, 0); uint32_t h1 = r.hot; r = WmScan(NO, 0);
        CHECK(h1 == Q * 4 && r.hot == 2560, "tran: %u trang nong -> %u (muc tran 2560)", h1, r.hot);
        gWmCap = cap;
        // het han
        for (int i = 0; i < WM_TTL + 2; i++) r = WmScan(NO, 0);
        CHECK(!r.hot, "sau %d vong khong bi doc lai nua thi thoi giu (%u)", WM_TTL + 2, r.hot);
        // tra bo nho
        Out(); WmScan(NO, 0); Use(q, 0, A); r = WmScan(NO, 0); CHECK(r.hot >= A * 4, "nong lai %u", r.hot);
        for (int i = 0; i < Q; i++) SwapFree(q[i]);
        r = WmScan(YES, 0); CHECK(!r.used && !r.hot, "tra het thi khong con giu gi (%u, %u)", r.used, r.hot);
        for (int i = 0; i < Q; i++) { q[i] = SwapAlloc(65536); memset(q[i], i * 7 + 1, 65536); }
        r = WmScan(YES, 0); CHECK(!r.back, "cap phat lai cho cu khong bi coi la doc lai (%u)", r.back);
        Out(); WmScan(NO, 0); Use(q, 0, A);

        // ---- chay that: luong giu nong + 4 luong cap phat/tra + lien tuc day ra file
        gWmFps = 12;
        StartWarm(YES);
        pthread_t t[TH];
        for (long i = 0; i < TH; i++) pthread_create(&t[i], NULL, Worker, (void *)(i + 1));
        for (int i = 0; i < 25; i++) {
            sleep(1); if (i % 3 == 2) Out();
            BOOL done; @synchronized (gOut) { done = [gOut containsString:@"MAY 10s:"]; }
            if (i >= 10 && done) break;
        }
        gStop = YES;
        for (int i = 0; i < TH; i++) pthread_join(t[i], NULL);
        CHECK(!gWrong && !Wrong(q, 0, Q), "%llu lan cap/tra dong thoi: %d sai", gOps, gWrong);
        NSString *o; @synchronized (gOut) { o = [gOut copy]; }
        CHECK([o containsString:@"GIUNONG 10s: file tam dung"] && [o containsString:@"MAY 10s: ca may dung"] && [o containsString:@"MAY: 12 FPS"], "co du cac dong log");
        WmHost h0 = WmHostNow(); double e = h0.at + 1; volatile double x = 1; while ((double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9 < e) x = x * 1.0000001 + 1e-9;
        WmHost h1b = WmHostNow();
        CHECK(h1b.own - h0.own > 0.5 && h1b.busy - h0.busy > 0.5 && h1b.freeMB > 0, "do CPU: chay 1 giay, game %.2f, ca may %.2f, trong %.0f MB", h1b.own - h0.own, h1b.busy - h0.busy, h1b.freeMB);
        // ton bao nhieu khi file tam lon nhu that (~960 MB dang mo)
        static uint8_t *z[12000]; int nz = 0; while (gSwMapped < (960u << 20) && nz < 12000) { if (!(z[nz] = SwapAlloc(65536))) break; z[nz][0] = 1; nz++; }
        gWarmOn = NO; sleep(2);
        uint64_t c0 = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID); r = WmScan(NO, 0); double ms = (double)(clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) - c0) / 1e6;
        CHECK(ms < 60, "quet %zu MB het %.1f ms CPU", gSwMapped >> 20, ms);
        puts(gBad ? "CO LOI" : "TAT CA DAT");
        fflush(stdout); _exit(gBad ? 1 : 0);
    }
}
