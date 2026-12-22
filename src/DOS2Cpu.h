#pragma once
// v3.12: do CPU tung luong va giam nhip luong "server" (AI, luat choi, NPC) cua engine. Chi dung cho ban 3.6.72.
//
// Engine chay phan luat choi tren luong rieng "ServerWorker thread", co bo giu nhip rieng: tuy chon ServerFrameCap
// trong cau hinh cua game, mac dinh 30 nhip/giay (gan tai 0x101c51d3c). Chu ky (micro giay) nam o ServerWorker+0x80
// va duoc doc lai moi nhip, nen ghi thang vao do: doi duoc ngay khi dang choi, khong sua file cau hinh cua game.
#import "DOS2Engine.h"
#include <mach/mach.h>
#include <pthread.h>
#include <sys/resource.h>

#define kVA_App         0x101eba338ULL   // con tro toi doi tuong App
#define kVA_ServerVt    0x101df5948ULL   // vtable cua ServerWorker
#define kAppServer      0x228            // App -> ServerWorker
#define kServerPeriod   0x80             // int64: chu ky mot nhip (micro giay), 0 = khong gioi han

// ---------- Nhip luong server ----------
static int gServerWant = 0;              // 0 = giu mac dinh cua game

static void ReadServerConfig(void) {
    long v = [[NSUserDefaults standardUserDefaults] integerForKey:@"gfx_server_fps"];
    gServerWant = v <= 0 ? 0 : (int)MAX(15L, MIN(30L, v));
}
// Doc qua kernel: dia chi sai thi tra loi, khong lam vang game
static BOOL SafeRead64(uint64_t addr, uint64_t *out) {
    vm_size_t got = 0;
    return addr && vm_read_overwrite(mach_task_self(), (vm_address_t)addr, 8, (vm_address_t)out, &got) == KERN_SUCCESS && got == 8;
}
// Goi moi giay tren luong chinh
static void UpdateServerCap(void) {
    static uint64_t seen = 0;
    static int64_t orig = 0;
    uint64_t app = 0, w = 0, vt = 0;
    if (!EngineSettings()) return;
    if (!SafeRead64(kVA_App + gSlide, &app) || !SafeRead64(app + kAppServer, &w) || !SafeRead64(w, &vt)) return;
    if (vt != kVA_ServerVt + (uint64_t)gSlide) return;               // chua tao xong hoac khong dung doi tuong
    volatile int64_t *p = (volatile int64_t *)(w + kServerPeriod);
    if (w != seen) {
        seen = w; orig = *p;
        LogLine(@"SERVER: chu ky goc %lld us (%s)", (long long)orig, orig > 0 ? "co gioi han nhip" : "KHONG gioi han nhip");
    }
    int64_t want = gServerWant > 0 ? 1000000 / gServerWant : orig;
    if (*p != want) {
        *p = want;
        LogLine(@"SERVER: doi chu ky thanh %lld us (chon %d nhip/giay, 0 = mac dinh)", (long long)want, gServerWant);
    }
}

// ---------- CPU tung luong ----------
#define kMaxThreads 160
typedef struct { uint64_t tid, ns; } CpuSlot;
typedef struct { CpuSlot t[kMaxThreads]; int n; uint64_t total; double at; } CpuSnap;
typedef struct { uint64_t tid; double pct; char name[24]; } CpuTop;

// So voi lan do truoc (luu trong s), tra ve chuoi "tong=.. | ten=.." voi cac luong ton CPU nhat. 100% = mot nhan chay het cong suat.
static NSString *CpuReport(CpuSnap *s, int top) {
    static uint64_t mainTid = 0;
    if (!mainTid) pthread_threadid_np(NULL, &mainTid);               // ham nay chi duoc goi tren luong chinh
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    uint64_t total = ((uint64_t)ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000000000ULL
                   + ((uint64_t)ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) * 1000ULL;
    double now = CACurrentMediaTime(), dt = now - s->at;
    BOOL ok = s->at > 0 && dt > 0.1;
    static CpuSnap cur;                                              // lon, khong de tren stack
    cur.n = 0; cur.total = total; cur.at = now;
    CpuTop best[8] = {{0}};
    if (top > 8) top = 8;
    thread_act_array_t list = NULL;
    mach_msg_type_number_t cnt = 0;
    if (task_threads(mach_task_self(), &list, &cnt) != KERN_SUCCESS) return nil;
    for (mach_msg_type_number_t i = 0; i < cnt; i++) {
        thread_identifier_info_data_t id;
        thread_extended_info_data_t ex;
        mach_msg_type_number_t n1 = THREAD_IDENTIFIER_INFO_COUNT, n2 = THREAD_EXTENDED_INFO_COUNT;
        BOOL got = cur.n < kMaxThreads
            && thread_info(list[i], THREAD_IDENTIFIER_INFO, (thread_info_t)&id, &n1) == KERN_SUCCESS
            && thread_info(list[i], THREAD_EXTENDED_INFO, (thread_info_t)&ex, &n2) == KERN_SUCCESS;
        mach_port_deallocate(mach_task_self(), list[i]);
        if (!got) continue;
        uint64_t ns = ex.pth_user_time + ex.pth_system_time, prev = 0;
        cur.t[cur.n++] = (CpuSlot){id.thread_id, ns};
        if (!ok) continue;
        for (int k = 0; k < s->n; k++) if (s->t[k].tid == id.thread_id) { prev = s->t[k].ns; break; }
        double pct = ns > prev ? (double)(ns - prev) / dt / 1e7 : 0;
        for (int k = 0; k < top; k++) {
            if (pct <= best[k].pct) continue;
            for (int j = top - 1; j > k; j--) best[j] = best[j - 1];
            best[k].tid = id.thread_id; best[k].pct = pct;
            snprintf(best[k].name, sizeof best[k].name, "%.23s", id.thread_id == mainTid ? "main" : ex.pth_name);
            break;
        }
    }
    vm_deallocate(mach_task_self(), (vm_address_t)list, cnt * sizeof(thread_act_t));
    NSString *r = nil;
    if (ok) {
        NSMutableString *m = [NSMutableString stringWithFormat:@"tong=%.0f%% (%u luong)", (double)(total - s->total) / dt / 1e7, cnt];
        for (int k = 0; k < top && best[k].pct >= 1; k++) {
            if (best[k].name[0]) [m appendFormat:@" | %s=%.0f%%", best[k].name, best[k].pct];
            else [m appendFormat:@" | #%llu=%.0f%%", (unsigned long long)best[k].tid, best[k].pct];
        }
        r = m;
    }
    *s = cur;
    return r;
}
// Goi moi giay. Giay nao tut duoi 70% muc khoa thi ghi rieng, de biet luc khung la do CPU hay do cho doc du lieu.
static void CpuTick(double fps, BOOL valid) {
    static CpuSnap one;
    static int lines = 0;
    NSString *r = CpuReport(&one, 5);
    if (r && valid && gCapNow > 0 && fps < gCapNow * 0.7 && lines < 100) {
        lines++;
        LogLine(@"KHUNG: %.0f FPS trong 1 giay, CPU %@", fps, r);
    }
}
static void CpuTick10(void) {
    static CpuSnap ten;
    NSString *r = CpuReport(&ten, 8);
    if (r) LogLine(@"CPU 10s: %@", r);
}
