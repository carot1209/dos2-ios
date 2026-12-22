#pragma once
// v3.16: tim xem CPU ton vao dau khi tut FPS (chi do, khong doi cach game chay).
//
// Mot luong rieng, cu ~18 ms mot lan, dung tung luong chinh cua engine trong vai chuc micro giay de doc ngan xep roi
// cho chay tiep. Mau cua giay nao tut FPS (va 1/10 so giay binh thuong, de so sanh) duoc ghi ra Documents/dos2prof.bin;
// phan tich tren PC bang tools/doc_prof.py. Moi giay con ghi so lenh / so chu ky CPU cua ca tien trinh: so lenh moi khung
// la khoi luong viec that, khong phu thuoc xung; chu ky / thoi gian CPU la xung that, nen tach duoc phan do may nong.
//
// Khi mot luong dang bi dung thi KHONG duoc malloc, khoa, ghi log... (luong do co the dang giu khoa) - chi goi mach va doc nho.
#import "DOS2Cpu.h"
#include <mach/mach_time.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <os/lock.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { kPfThreads = 5, kPfFrames = 48, kPfSamples = 1200, kPfNames = 4096, kPfMaxFile = 48 << 20 };
static const char *const kPfName[kPfThreads] = { "main", "GameThread", "ServerWorker thread", "WT_W_0", "WT_W_1" };

typedef struct { uint32_t ms; uint8_t thr, run, n, pad; uint64_t pc[kPfFrames]; } PfSample;
typedef struct { uint64_t tid; thread_t port; uintptr_t top, low; uint8_t pri; } PfThread;
typedef struct __attribute__((packed)) { char magic[4]; uint32_t ver; uint64_t base, size; } PfHead;
typedef struct __attribute__((packed)) { uint8_t type, a; uint16_t len; } PfRec;              // theo sau la len byte
typedef struct __attribute__((packed)) {                                                      // ban ghi 'S': mot giay
    double at; float fps, gpuBusy; uint8_t heat, kept, cap, pad;
    uint64_t instr, cycles, cpuNs, runnableNs, pageins; uint8_t pri[kPfThreads]; uint8_t pad2[3];
} PfSec;

static int gPfFd = -1;
static size_t gPfBytes = 0;
static uint64_t gPfMainTid = 0, gPfBase = 0, gPfSize = 0;
static PfThread gPfT[kPfThreads];
static PfSample *gPf;                            // vung dem cua giay hien tai, chi luong lay mau dung
static int gPfN = 0;
static struct { uint64_t pc; } gPfNm[kPfNames];  // dia chi ngoai file chay -> so thu tu ten
static int gPfNmN = 0;
static struct { os_unfair_lock l; uint32_t seq; float fps, gpu; uint8_t heat, cap; } gPfTick = { OS_UNFAIR_LOCK_INIT };
static int (*gPfRusage)(int, int, void *) = NULL;
static uint32_t gPfSuspFail = 0;
static volatile uint64_t gPfHeld = 0, gPfHeldMax = 0, gPfTaken = 0, gPfOwnCpu = 0;   // gia cua viec do: thoi gian luong bi dung, CPU cua luong do (ns)

static double PfNow(void) { return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9; }

static void PfWrite(uint8_t type, uint8_t a, const void *d, size_t len) {
    if (gPfFd < 0 || gPfBytes > kPfMaxFile || len > 0xffff) return;
    uint8_t buf[1024];
    PfRec r = { type, a, (uint16_t)len };
    if (len + sizeof r > sizeof buf) return;
    memcpy(buf, &r, sizeof r); memcpy(buf + sizeof r, d, len);
    if (write(gPfFd, buf, len + sizeof r) == (ssize_t)(len + sizeof r)) gPfBytes += len + sizeof r;
    else { close(gPfFd); gPfFd = -1; }           // day bo nho may: thoi, khong thu lai
}

// Tim lai 5 luong can do (moi giay). Gioi han ngan xep chi hoi mot lan cho moi luong.
static void PfFindThreads(void) {
    PfThread neu[kPfThreads] = {{0}};
    thread_act_array_t list = NULL; mach_msg_type_number_t cnt = 0;
    if (task_threads(mach_task_self(), &list, &cnt) != KERN_SUCCESS) return;
    for (mach_msg_type_number_t i = 0; i < cnt; i++) {
        thread_identifier_info_data_t id; thread_extended_info_data_t ex;
        mach_msg_type_number_t n1 = THREAD_IDENTIFIER_INFO_COUNT, n2 = THREAD_EXTENDED_INFO_COUNT;
        int k = kPfThreads;
        if (thread_info(list[i], THREAD_IDENTIFIER_INFO, (thread_info_t)&id, &n1) == KERN_SUCCESS
            && thread_info(list[i], THREAD_EXTENDED_INFO, (thread_info_t)&ex, &n2) == KERN_SUCCESS) {
            if (id.thread_id == gPfMainTid) k = 0;
            else for (k = 1; k < kPfThreads && strncmp(ex.pth_name, kPfName[k], sizeof ex.pth_name); k++) { }
        }
        if (k < kPfThreads && !neu[k].port) {
            neu[k] = (PfThread){ id.thread_id, list[i], 0, 0, (uint8_t)ex.pth_curpri };
            if (gPfT[k].tid == id.thread_id) { neu[k].top = gPfT[k].top; neu[k].low = gPfT[k].low; }
            else {
                pthread_t p = pthread_from_mach_thread_np(list[i]);
                if (p) { neu[k].top = (uintptr_t)pthread_get_stackaddr_np(p); neu[k].low = neu[k].top - pthread_get_stacksize_np(p); }
            }
        } else mach_port_deallocate(mach_task_self(), list[i]);
    }
    vm_deallocate(mach_task_self(), (vm_address_t)list, cnt * sizeof(thread_act_t));
    for (int k = 0; k < kPfThreads; k++) if (gPfT[k].port) mach_port_deallocate(mach_task_self(), gPfT[k].port);
    memcpy(gPfT, neu, sizeof gPfT);
}

#define PF_STRIP(x) ((uint64_t)(x) & 0xFFFFFFFFFULL)                    // bo chu ky con tro cua thu vien he thong
static void PfSampleOne(int k, uint32_t ms) {
    PfThread *t = &gPfT[k];
    if (!t->port || !t->top || gPfN >= kPfSamples) return;
    thread_basic_info_data_t bi; mach_msg_type_number_t bn = THREAD_BASIC_INFO_COUNT;
    if (thread_info(t->port, THREAD_BASIC_INFO, (thread_info_t)&bi, &bn) != KERN_SUCCESS) return;
    PfSample *s = &gPf[gPfN];
    s->ms = ms; s->thr = (uint8_t)k; s->run = bi.run_state == TH_STATE_RUNNING; s->pad = 0;
    int n = 0;
    uint64_t held = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    if (thread_suspend(t->port) != KERN_SUCCESS) { gPfSuspFail++; return; }
    // ---- tu day toi thread_resume: chi goi mach va doc nho ----
    arm_thread_state64_t st; mach_msg_type_number_t sn = ARM_THREAD_STATE64_COUNT;
    if (thread_get_state(t->port, ARM_THREAD_STATE64, (thread_state_t)&st, &sn) == KERN_SUCCESS) {
        uintptr_t sp = (uintptr_t)arm_thread_state64_get_sp(st), fp = (uintptr_t)arm_thread_state64_get_fp(st);
        s->pc[n++] = PF_STRIP(arm_thread_state64_get_pc(st));
        s->pc[n++] = PF_STRIP(arm_thread_state64_get_lr(st));           // ham la co the chua luu vao ngan xep
        if (sp >= t->low && sp < t->top) {
            while (n < kPfFrames && !(fp & 7) && fp >= sp && fp + 16 <= t->top) {
                uintptr_t next = ((uintptr_t *)fp)[0];
                s->pc[n++] = PF_STRIP(((uintptr_t *)fp)[1]);
                if (next <= fp) break;
                fp = next;
            }
        }
    }
    thread_resume(t->port);
    // ---- het doan cam ----
    held = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - held;
    gPfHeld += held; gPfTaken++; if (held > gPfHeldMax) gPfHeldMax = held;
    s->n = (uint8_t)n;
    if (n) gPfN++;
}

// Dia chi trong file chay -> do lech; ngoai file chay -> 0x80000000 | so thu tu, kem mot ban ghi ten
static uint32_t PfNameOf(uint64_t pc) {
    Dl_info di;
    uint64_t fn = pc;
    BOOL ok = pc > 0x1000 && dladdr((void *)(uintptr_t)pc, &di) && di.dli_fname;
    if (ok) fn = di.dli_saddr ? (uint64_t)(uintptr_t)di.dli_saddr : (uint64_t)(uintptr_t)di.dli_fbase;
    int i = 0;
    while (i < gPfNmN && gPfNm[i].pc != fn) i++;
    if (i < gPfNmN) return 0x80000000u | (uint32_t)i;
    if (gPfNmN >= kPfNames) return 0xffffffffu;
    gPfNm[gPfNmN++].pc = fn;
    char b[260]; uint32_t id = (uint32_t)i;
    const char *im = ok ? strrchr(di.dli_fname, '/') : NULL;
    memcpy(b, &id, 4);
    int l = snprintf(b + 4, 250, "%s`%s", ok ? (im ? im + 1 : di.dli_fname) : "?", ok && di.dli_sname ? di.dli_sname : "?");
    PfWrite('N', 0, b, 4 + (size_t)MIN(l, 249));
    return 0x80000000u | id;
}
static uint32_t PfCode(uint64_t pc) {
    if (pc - gPfBase < gPfSize) return (uint32_t)(pc - gPfBase);
    static struct { uint64_t pc; uint32_t id; } memo[8192];              // dladdr cham, ma dia chi thi lap lai rat nhieu
    uint32_t h = (uint32_t)((pc >> 2) * 2654435761u) >> 19;
    if (memo[h].pc != pc) { memo[h].id = PfNameOf(pc); memo[h].pc = pc; }
    return memo[h].id;
}
typedef struct { uint64_t instr, cycles, cpuNs, runnableNs, pageins; } PfCount;
static PfCount PfCounters(void) {
    PfCount c = {0};
    struct rusage_info_v4 r; memset(&r, 0, sizeof r);
    if (gPfRusage && gPfRusage(getpid(), RUSAGE_INFO_V4, &r) == 0) {
        static mach_timebase_info_data_t tb; if (!tb.denom) mach_timebase_info(&tb);
        c.instr = r.ri_instructions; c.cycles = r.ri_cycles; c.pageins = r.ri_pageins; c.runnableNs = r.ri_runnable_time * tb.numer / tb.denom;
    }
    struct rusage ru; getrusage(RUSAGE_SELF, &ru);
    c.cpuNs = ((uint64_t)ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000000000ULL + ((uint64_t)ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) * 1000ULL;
    return c;
}
static void PfFlush(uint32_t seq, float fps, float gpu, uint8_t heat, uint8_t cap) {
    BOOL slow = cap && fps < cap * 0.87f, keep = slow || seq % 10 == 0;
    PfCount c = PfCounters();
    PfSec s = { PfNow(), fps, gpu, heat, keep, cap, 0, c.instr, c.cycles, c.cpuNs, c.runnableNs, c.pageins, {0}, {0} };
    for (int k = 0; k < kPfThreads; k++) s.pri[k] = gPfT[k].pri;
    PfWrite('S', 0, &s, sizeof s);
    for (int i = 0; keep && i < gPfN && gPfBytes < kPfMaxFile; i++) {
        PfSample *p = &gPf[i];
        struct __attribute__((packed)) { uint32_t ms; uint8_t run, n; uint16_t pad; uint32_t f[kPfFrames]; } o = { p->ms, p->run, p->n, 0, {0} };
        for (int j = 0; j < p->n; j++) o.f[j] = PfCode(p->pc[j]);
        PfWrite('T', p->thr, &o, 8 + 4 * (size_t)p->n);
    }
    gPfN = 0;
}
static void *PfLoop(void *arg) {
    (void)arg;
    pthread_setname_np("dos2prof");
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);       // de khong bi chen ngang khi dang dung luong khac
    uint32_t seen = 0, rnd = 12345;
    double t0 = PfNow();
    while (gPfFd >= 0 && gPfBytes < kPfMaxFile) {
        rnd = rnd * 1664525u + 1013904223u;
        usleep(13000 + (rnd >> 12) % 10000);                            // lech ngau nhien, tranh trung nhip voi khung hinh
        os_unfair_lock_lock(&gPfTick.l);
        uint32_t seq = gPfTick.seq; float fps = gPfTick.fps, gpu = gPfTick.gpu; uint8_t heat = gPfTick.heat, cap = gPfTick.cap;
        os_unfair_lock_unlock(&gPfTick.l);
        if (seq != seen) {
            if (seen) PfFlush(seq, fps, gpu, heat, cap); else gPfN = 0;
            seen = seq;
            PfFindThreads();
            gPfOwnCpu = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
        }
        if (!seen) continue;
        uint32_t ms = (uint32_t)((PfNow() - t0) * 1000);
        for (int k = 0; k < kPfThreads; k++) PfSampleOne(k, ms);
    }
    LogLine(@"PROF: dung ghi, file %.1f MB", (double)gPfBytes / 1048576.0);
    return NULL;
}

// Goi moi giay tren luong chinh. gpuBusy: tong so giay GPU ban tu dau.
static void ProfTick(double fps, BOOL valid, double gpuBusy, int heat) {
    if (gPfFd < 0) return;
    os_unfair_lock_lock(&gPfTick.l);
    gPfTick.seq++; gPfTick.fps = valid ? (float)fps : -1; gPfTick.gpu = (float)gpuBusy;
    gPfTick.heat = (uint8_t)heat; gPfTick.cap = (uint8_t)(valid ? MIN(gCapNow, 255) : 0);
    os_unfair_lock_unlock(&gPfTick.l);
}
// Xung CPU qua mot chuoi phep cong noi tiep nhau (moi phep dung 1 chu ky), ~1 ms. Tinh theo thoi gian CPU nen bi chen ngang khong sao.
__attribute__((noinline)) static double SpinGHz(void) {
    uint64_t n = 300000, x = 1, t = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
    __asm__ volatile("1: add %1, %1, #1\n add %1, %1, #1\n add %1, %1, #1\n add %1, %1, #1\n"
                     "add %1, %1, #1\n add %1, %1, #1\n add %1, %1, #1\n add %1, %1, #1\n subs %0, %0, #1\n b.ne 1b" : "+r"(n), "+r"(x) : : "cc");
    t = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) - t;
    return t ? 300000.0 * 8 / (double)t : 0;
}
// Goi moi 10 giay tren luong chinh
static void ProfTick10(uint64_t framesTotal) {
    static PfCount last; static uint64_t lastF; static BOOL have;
    if (gPfFd < 0) return;
    PfCount c = PfCounters();
    if (have && framesTotal > lastF && c.cpuNs > last.cpuNs) {
        double f = (double)(framesTotal - lastF), cy = (double)(c.cycles - last.cycles), in = (double)(c.instr - last.instr), ns = (double)(c.cpuNs - last.cpuNs);
        LogLine(@"XUNG 10s: CPU chay %.2f GHz, %.1f trieu lenh/khung, %.1f ms CPU/khung, %.2f lenh/chu ky, vong thu %.2f GHz, doc trang %llu; bo do: %llu mau, dung luong %.0f us/mau (lau nhat %.1f ms), CPU %.2f s, file %.1f MB",
                cy / ns, in / f / 1e6, ns / f / 1e6, cy > 0 ? in / cy : 0, SpinGHz(), (unsigned long long)(c.pageins - last.pageins),
                (unsigned long long)gPfTaken, gPfTaken ? (double)gPfHeld / (double)gPfTaken / 1e3 : 0, (double)gPfHeldMax / 1e6, (double)gPfOwnCpu / 1e9, (double)gPfBytes / 1048576.0);
    }
    last = c; lastF = framesTotal; have = YES;
}
// Phai goi tren luong chinh
static void StartProf(NSString *dir) {
    pthread_threadid_np(NULL, &gPfMainTid);
    const struct mach_header_64 *mh = (const struct mach_header_64 *)_dyld_get_image_header(0);
    unsigned long sz = 0;
    if (mh) { gPfBase = (uint64_t)(uintptr_t)mh; getsegmentdata(mh, "__TEXT", &sz); gPfSize = sz; }
    gPfRusage = (int (*)(int, int, void *))dlsym(RTLD_DEFAULT, "proc_pid_rusage");
    gPf = calloc(kPfSamples, sizeof *gPf);
    if (!gPf || !gPfSize) { LogLine(@"PROF: khong khoi dong duoc"); return; }
    NSString *p = [dir stringByAppendingPathComponent:@"dos2prof.bin"], *old = [dir stringByAppendingPathComponent:@"dos2prof_truoc.bin"];
    struct stat st;                                                     // giu lai phien truoc, de mo lai game khong mat so lieu
    if (stat(p.fileSystemRepresentation, &st) == 0 && st.st_size > 200000) rename(p.fileSystemRepresentation, old.fileSystemRepresentation);
    gPfFd = open(p.fileSystemRepresentation, O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0644);
    if (gPfFd < 0) { LogLine(@"PROF: khong tao duoc file (loi %d)", errno); return; }
    PfHead h = { {'D', '2', 'P', 'F'}, 1, gPfBase, gPfSize };
    if (write(gPfFd, &h, sizeof h) != (ssize_t)sizeof h) { close(gPfFd); gPfFd = -1; return; }
    gPfBytes = sizeof h;
    pthread_t t; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &a, PfLoop, NULL)) { close(gPfFd); gPfFd = -1; LogLine(@"PROF: khong tao duoc luong"); return; }
    PfCount c = PfCounters();
    LogLine(@"PROF: dang do CPU, bo dem lenh %s", c.instr ? "co" : "KHONG co");
}
