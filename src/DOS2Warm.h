#pragma once
// v3.18: bot khung giua tran do doc lai file tam (bat/tat bang muc "swap_warm"), va do xem cai gi chiem CPU luc khung.
//
// File tam (DOS2Swap.h) chua ~700 MB ma chi ~200-300 MB nam trong RAM. iOS uu tien day trang cua file ra truoc, nen thu game
// lau lau moi dung (vi du giua hai luot danh) bi day ra, den luc can thi ca 5 luong cung dung lai doi doc tung trang 16 KB.
//  - Moi 2 giay quet mot vong bang mincore (~30 ms CPU cho 960 MB): trang nao truoc o ngoai RAM ma nay da vao lai = game vua phai doc lai no.
//  - Trang nhu vay duoc "giu nong" 5 phut (bi lai lan nua thi lau hon): moi vong cham vao mot lan de iOS thay no con duoc dung
//    va day thu khac ra truoc. Neu van bi day ra thi luong nay nap lai truoc, toi da 32 MB moi vong.
//  - Toi da 256 MB. Day la trang cua file nen khong tinh vao muc RAM lam game bi tat.
//  - Chi doc, khong bao gio ghi vao du lieu cua game.
#import "DOS2Mem.h"
#include <mach/mach_host.h>
#include <pthread.h>
#include <sys/resource.h>
#include <time.h>

#define kWmPage 16384u
#define kWmPages ((uint32_t)(kSwMax / kWmPage))
#define kWmSlice 1024u                                                        // 16 MB moi lan quet, khong giu khoa cua he thong lau
enum { WM_SEEN = 1, WM_OUT = 2, WM_TTL = 150, WM_LEVEL = kSwClasses, WM_BIG, WM_GROUPS };
static uint16_t gWmHot[kWmPages];                                             // con giu nong bao nhieu vong quet (150 = 5 phut)
static uint8_t gWmFlag[kWmPages], gWmTimes[kWmPages];
static uint32_t gWmCap = (256u << 20) / kWmPage, gWmBudget = (32u << 20) / kWmPage;
static uint32_t gWmDropB = 0, gWmDropN = 0;                                   // qua nhieu trang nong: bo het nac < B, them N trang o nac B (nac = 8 vong)
static BOOL gWarmOn = NO;
static volatile float gWmFps = 0;
typedef struct { uint32_t in, used, hot, back, pre; uint32_t group[WM_GROUPS]; BOOL bad; } WmStat;   // don vi: trang 16 KB

// Quet mot vong. pauseUs: nghi giua hai lat de khong lam nghen luong khac.
static WmStat WmScan(BOOL warm, useconds_t pauseUs) {
    WmStat r; memset(&r, 0, sizeof r);
    static char vec[kWmSlice];
    static uint32_t hist[(WM_TTL * 3 >> 3) + 2];
    memset(hist, 0, sizeof hist);
    uint32_t end = (uint32_t)(__atomic_load_n(&gSwMapped, __ATOMIC_ACQUIRE) / kWmPage), group = WM_BIG, budget = gWmBudget;
    uint32_t dropB = gWmDropB, dropN = gWmDropN; gWmDropB = gWmDropN = 0;
    for (uint32_t s = 0; s < end; s += kWmSlice) {
        uint32_t n = MIN(kWmSlice, end - s);
        if (mincore((void *)(gSwBase + (size_t)s * kWmPage), (size_t)n * kWmPage, vec) != 0) { r.bad = YES; return r; }
        for (uint32_t k = 0; k < n; k++) {
            uint32_t p = s + k, i = p / (kSwPage / kWmPage);
            uint8_t st = gSwState[i];
            if (st == SW_FREE) { gWmHot[p] = 0; gWmFlag[p] = 0; gWmTimes[p] = 0; continue; }
            if (st == SW_SMALL) group = MIN(gSwPg[i].cls, kSwClasses - 1);
            else if (st == SW_HEAD) group = gSwPg[i].run >= (64u << 20) / kSwPage ? WM_LEVEL : WM_BIG;
            r.used++;
            BOOL in = (vec[k] & MINCORE_INCORE) != 0;
            if (gWmHot[p]) {
                uint32_t b = gWmHot[p] >> 3;
                if (b < dropB) gWmHot[p] = 0;
                else if (b == dropB && dropN) { dropN--; gWmHot[p] = 0; }
                else gWmHot[p]--;
            }
            if (in) {
                r.in++;
                if ((gWmFlag[p] & (WM_SEEN | WM_OUT)) == (WM_SEEN | WM_OUT)) {  // game vua phai doc lai trang nay
                    r.back++; r.group[group]++;
                    if (gWmTimes[p] < 3) gWmTimes[p]++;
                    gWmHot[p] = (uint16_t)(WM_TTL * gWmTimes[p]);
                }
                gWmFlag[p] = WM_SEEN;
            } else gWmFlag[p] |= WM_OUT;                                       // chua tung vao RAM thi khong co WM_SEEN
            if (!gWmHot[p]) continue;
            r.hot++; hist[gWmHot[p] >> 3]++;
            if (!warm || (!in && !budget)) continue;
            (void)*(volatile uint8_t *)(gSwBase + (size_t)p * kWmPage);
            if (!in) { budget--; r.pre++; gWmFlag[p] = WM_SEEN; }
        }
        if (pauseUs) usleep(pauseUs);
    }
    if (r.hot > gWmCap) {
        uint32_t over = r.hot - gWmCap, b = 0, sum = 0;
        while (sum + hist[b] < over) sum += hist[b++];                         // tong hist = r.hot > over nen luon dung lai
        gWmDropB = b; gWmDropN = over - sum;
    }
    return r;
}

// ---------- CPU va bo nho cua ca may ----------
typedef struct { double at, own, busy, sys; uint64_t comp, decomp, in, out; double freeMB, compMB; } WmHost;
static WmHost WmHostNow(void) {
    static mach_port_t host; if (!host) host = mach_host_self();
    WmHost h; memset(&h, 0, sizeof h);
    h.at = (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9;
    struct rusage u; getrusage(RUSAGE_SELF, &u);
    h.own = (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e6;
    host_cpu_load_info_data_t c; mach_msg_type_number_t n = HOST_CPU_LOAD_INFO_COUNT;
    if (host_statistics(host, HOST_CPU_LOAD_INFO, (host_info_t)&c, &n) == KERN_SUCCESS) {
        h.sys = c.cpu_ticks[CPU_STATE_SYSTEM] / 100.0;
        h.busy = h.sys + (c.cpu_ticks[CPU_STATE_USER] + (double)c.cpu_ticks[CPU_STATE_NICE]) / 100.0;
    }
    vm_statistics64_data_t v; n = HOST_VM_INFO64_COUNT;
    if (host_statistics64(host, HOST_VM_INFO64, (host_info64_t)&v, &n) == KERN_SUCCESS) {
        h.comp = v.compressions; h.decomp = v.decompressions; h.in = v.pageins; h.out = v.pageouts;
        h.freeMB = (double)v.free_count * vm_kernel_page_size / 1048576.0; h.compMB = (double)v.compressor_page_count * vm_kernel_page_size / 1048576.0;
    }
    return h;
}
static NSString *WmHostText(const WmHost *a, const WmHost *b) {
    double d = MAX(b->at - a->at, 0.001), m = (double)vm_kernel_page_size / 1048576.0 / d;
    return [NSString stringWithFormat:@"ca may dung %.2f nhan (nhan iOS %.2f), game %.2f; nen RAM %.0f MB/s, giai nen %.0f, doc %.0f, ghi %.0f; trong %.0f MB, da nen %.0f MB",
            (b->busy - a->busy) / d, (b->sys - a->sys) / d, (b->own - a->own) / d, (double)(b->comp - a->comp) * m, (double)(b->decomp - a->decomp) * m,
            (double)(b->in - a->in) * m, (double)(b->out - a->out) * m, b->freeMB, b->compMB];
}
static NSString *WmGroups(const uint32_t *g) {                                // 3 nhom bi doc lai nhieu nhat
    NSMutableString *s = [NSMutableString string];
    uint8_t used[WM_GROUPS] = {0};
    for (int t = 0; t < 3; t++) {
        int best = -1;
        for (int i = 0; i < WM_GROUPS; i++) if (!used[i] && g[i] && (best < 0 || g[i] > g[best])) best = i;
        if (best < 0) break;
        used[best] = 1;
        NSString *name = best == WM_LEVEL ? @"vung level" : best == WM_BIG ? @">32 KB" : [NSString stringWithFormat:@"khoi %u B", SwClassSize((uint32_t)best)];
        [s appendFormat:@"%@%@ %.0f", t ? @", " : @"", name, g[best] / 64.0];
    }
    return s.length ? s : @"-";
}
static void *WmLoop(void *arg) {
    (void)arg;
    pthread_setname_np("DOS2 giu nong");
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
    WmHost h1 = WmHostNow(), h10 = h1;
    uint32_t back = 0, pre = 0, group[WM_GROUPS] = {0}; int slowLines = 0;
    uint64_t cpu = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
    WmStat r; memset(&r, 0, sizeof r);
    for (uint32_t loop = 1;; loop++) @autoreleasepool {
        double t = (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9;
        uint32_t slices = (uint32_t)(gSwMapped / kWmPage / kWmSlice) + 1;
        if (loop & 1) r = WmScan(gWarmOn, 700000 / slices);
        else { r.back = r.pre = 0; memset(r.group, 0, sizeof r.group); }      // giay nay chi do CPU
        if (r.bad) { LogLine(@"GIUNONG: mincore loi %d, dung", errno); return NULL; }
        back += r.back; pre += r.pre;
        for (int i = 0; i < WM_GROUPS; i++) group[i] += r.group[i];
        double left = t + 1.0 - (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9;
        if (left > 0) usleep((useconds_t)(MIN(left, 1.0) * 1e6));
        WmHost h = WmHostNow();
        float fps = gWmFps;
        if (fps > 0 && fps < 22 && slowLines < 600) {
            slowLines++;
            LogLine(@"MAY: %.0f FPS, %@; game doc lai %.0f MB, nap truoc %.0f MB", fps, WmHostText(&h1, &h), r.back / 64.0, r.pre / 64.0);
        }
        h1 = h;
        if (loop % 10 == 0) {
            uint64_t c = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
            LogLine(@"GIUNONG 10s: file tam dung %.0f MB, trong RAM %.0f, giu nong %.0f; game doc lai %.0f MB (%@), nap truoc %.0f MB; ton %.1f ms CPU/giay",
                    r.used / 64.0, r.in / 64.0, r.hot / 64.0, back / 64.0, WmGroups(group), pre / 64.0, (double)(c - cpu) / 1e7);
            LogLine(@"MAY 10s: %@", WmHostText(&h10, &h));
            back = pre = 0; memset(group, 0, sizeof group); cpu = c; h10 = h;
        }
        if (loop == 120 || loop == 300) {                                     // mincore co noi dung khong
            double a, b; SwapResident(&a, &b);
            LogLine(@"GIUNONG: doi chieu, iOS bao %.0f MB trong RAM, quet thay %.0f MB", a, r.in / 64.0);
        }
    }
    return NULL;
}
static void WarmTick(double fps, BOOL valid) { gWmFps = valid ? (float)fps : 0; }
// warm = NO: chi do, khong giu
static void StartWarm(BOOL warm) {
    if (!gSwapOn || vm_page_size != kWmPage) { LogLine(@"GIUNONG: khong dung (file tam=%d, trang %lu)", gSwapOn, (unsigned long)vm_page_size); return; }
    gWarmOn = warm;
    pthread_t t;
    if (pthread_create(&t, NULL, WmLoop, NULL) != 0) { gWarmOn = NO; LogLine(@"GIUNONG: khong tao duoc luong"); return; }
    pthread_detach(t);
}
