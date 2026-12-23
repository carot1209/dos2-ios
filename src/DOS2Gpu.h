#pragma once
// v3.12: do GPU + RAM, bat tat hieu ung ngay khi dang choi, va tu do chi phi tung hieu ung.
//
// Moi buoc ve cua engine co ham so cong tac trong cau hinh voi trang thai hien tai roi tao/huy bo dem cua no
// (vong lap tai 0x1008fd778, chay tren luong ve). Vi vay chi can ghi cong tac vao struct cau hinh.
#import "DOS2Engine.h"
#include <dlfcn.h>
#include <mach/mach.h>
#include <os/lock.h>
#include <os/proc.h>
#include <sys/resource.h>

// ---------- Thoi gian GPU ----------
static os_unfair_lock gGpuLock = OS_UNFAIR_LOCK_INIT;
static double gGpuBusy = 0, gGpuLastEnd = 0;     // giay GPU ban (khong dem trung khi hai lenh chay chong nhau)
static uint64_t gFrameTotal = 0;                 // chi dung tren luong chinh
static IMP orig_commit;
static uint32_t gCbN = 0; static int32_t gCbIn = 0, gCbInMax = 0;   // so lenh da gui, dang cho GPU, nhieu nhat (v3.17)

static void h_commit(id self, SEL _cmd) {
    __atomic_add_fetch(&gCbN, 1, __ATOMIC_RELAXED);
    int32_t in = __atomic_add_fetch(&gCbIn, 1, __ATOMIC_RELAXED), top = __atomic_load_n(&gCbInMax, __ATOMIC_RELAXED);
    while (in > top && !__atomic_compare_exchange_n(&gCbInMax, &top, in, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
    ((void (*)(id, SEL, id))objc_msgSend)(self, sel_registerName("addCompletedHandler:"), ^(id cb) {
        __atomic_sub_fetch(&gCbIn, 1, __ATOMIC_RELAXED);
        double a = ((double (*)(id, SEL))objc_msgSend)(cb, sel_registerName("GPUStartTime"));
        double b = ((double (*)(id, SEL))objc_msgSend)(cb, sel_registerName("GPUEndTime"));
        if (!(a > 0 && b > a)) return;
        os_unfair_lock_lock(&gGpuLock);
        double from = MAX(a, gGpuLastEnd);
        if (b > from) { gGpuBusy += b - from; gGpuLastEnd = b; }
        os_unfair_lock_unlock(&gGpuLock);
    });
    ((void (*)(id, SEL))orig_commit)(self, _cmd);
}
static void InstallGpuTimer(void) {
    id (*mk)(void) = (id (*)(void))dlsym(RTLD_DEFAULT, "MTLCreateSystemDefaultDevice");
    id dev = mk ? mk() : nil;
    id q = dev ? ((id (*)(id, SEL))objc_msgSend)(dev, sel_registerName("newCommandQueue")) : nil;
    id cb = q ? ((id (*)(id, SEL))objc_msgSend)(q, sel_registerName("commandBuffer")) : nil;
    Method m = cb ? class_getInstanceMethod(object_getClass(cb), sel_registerName("commit")) : NULL;
    if (!m || ![cb respondsToSelector:sel_registerName("GPUStartTime")]) { LogLine(@"GPU: khong gan duoc bo do"); return; }
    orig_commit = method_getImplementation(m);   // gan truoc khi doi, luong khac co the goi ngay
    method_setImplementation(m, (IMP)h_commit);
    LogLine(@"GPU: da gan bo do (%s)", object_getClassName(cb));
}

// ---------- Lay mau ----------
typedef struct { double at, gpu, cpu; uint64_t frames; } LoadMark;
typedef struct { double fps, gpuMs, gpuPct, cpuPct, ramMB, freeMB; } LoadVal;
static LoadMark TakeMark(void) {
    LoadMark m = { CACurrentMediaTime(), 0, 0, gFrameTotal };
    os_unfair_lock_lock(&gGpuLock); m.gpu = gGpuBusy; os_unfair_lock_unlock(&gGpuLock);
    struct rusage ru; getrusage(RUSAGE_SELF, &ru);
    m.cpu = (double)ru.ru_utime.tv_sec + ru.ru_stime.tv_sec + ((double)ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1e6;
    return m;
}
static LoadVal LoadSince(const LoadMark *a) {
    LoadMark b = TakeMark();
    double dt = b.at - a->at, n = (double)(b.frames - a->frames);
    LoadVal v = {0};
    if (dt <= 0) return v;
    v.fps = n / dt;
    v.gpuMs = n > 0 ? (b.gpu - a->gpu) * 1000.0 / n : 0;
    v.gpuPct = (b.gpu - a->gpu) * 100.0 / dt;
    v.cpuPct = (b.cpu - a->cpu) * 100.0 / dt;
    task_vm_info_data_t vm; mach_msg_type_number_t c = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm, &c) == KERN_SUCCESS) v.ramMB = vm.phys_footprint / 1048576.0;
    v.freeMB = os_proc_available_memory() / 1048576.0;
    return v;
}
static void LoadTick10(void) {
    static LoadMark last;
    if (last.at > 0) {
        LoadVal v = LoadSince(&last);
        LogLine(@"TAI 10s: GPU %.1f ms/khung (ban %.0f%%), RAM %.0f MB (con %.0f MB)", v.gpuMs, v.gpuPct, v.ramMB, v.freeMB);
    }
    last = TakeMark();
}

// ---------- Bat tat ngay khi dang choi ----------
// Chi 8 cong tac nay: engine tu cap nhat. Texture, bong do 0-1-2, khu rang cua, do phan giai van can mo lai game.
static const int kLiveOff[] = { 0x65, 0x62, 0x61, 0x64, 0x63, 0x60, 0x4e, 0x4d };
#define kLiveCount ((int)(sizeof(kLiveOff) / sizeof(kLiveOff[0])))
static volatile BOOL gPrefsDirty = NO, gBenchAsked = NO;
static int gBench = -1;                          // -1 = khong do, con lai = buoc dang do

static const GfxField *FieldAt(int off) {
    for (size_t i = 0; i < kGfxCount; i++) if (kGfx[i].off == off) return &kGfx[i];
    return NULL;
}
static void ReadLiveConfig(void) {
    static BOOL was = NO;
    BOOL on = [[NSUserDefaults standardUserDefaults] boolForKey:@"gfx_bench"];
    if (on && !was) gBenchAsked = YES;
    was = on;
    gPrefsDirty = YES;
}
static void ApplyLive(uint8_t *s) {
    NSUserDefaults *ud = [NSUserDefaults standardUserDefaults];
    BOOL preset = [ud boolForKey:@"gfx_preset"];
    for (int i = 0; i < kLiveCount; i++) {
        const GfxField *f = FieldAt(kLiveOff[i]);
        int v = GfxValue(f, ud, preset, 1);      // cac cong tac nay co mac dinh giong nhau o moi bac RAM
        if (s[f->off] == v) continue;
        LogLine(@"GFX: doi ngay %s=%d", f->name, v);
        s[f->off] = (uint8_t)v;
    }
}

// ---------- Tu do chi phi tung hieu ung ----------
// Do xen ke: goc, hieu ung 1 dao trang thai, goc, hieu ung 2, goc... Moi buoc 6 giay, bo 2 giay dau.
#define kBenchSteps (2 * kLiveCount + 1)
#define kBenchSec 6
#define kBenchSkip 2
static void BenchTick(uint8_t *s, BOOL valid) {
    static int sec;
    static uint8_t base[kLiveCount];
    static LoadMark mark;
    static LoadVal val[kBenchSteps];
    if (gBench < 0) {
        if (!gBenchAsked || gTicks < 25) return;
        gBenchAsked = NO; gBench = 0; sec = 0;
        for (int i = 0; i < kLiveCount; i++) base[i] = s[kLiveOff[i]];
        LogLine(@"DO: bat dau, %d buoc x %d giay. Dung yen mot cho.", kBenchSteps, kBenchSec);
        return;
    }
    if (!valid) { sec = 0; return; }             // vua quay lai game / bi treo: do lai buoc nay
    sec++;
    if (sec == kBenchSkip) mark = TakeMark();
    if (sec < kBenchSec) return;
    val[gBench] = LoadSince(&mark);
    sec = 0; gBench++;
    for (int i = 0; i < kLiveCount; i++) {
        uint8_t v = (gBench < kBenchSteps && gBench == 2 * i + 1) ? !base[i] : base[i];
        if (s[kLiveOff[i]] != v) s[kLiveOff[i]] = v;
    }
    if (gBench < kBenchSteps) return;
    gBench = -1;
    LogLine(@"DO: muc goc: %.1f FPS, GPU %.1f ms/khung (ban %.0f%%), CPU %.0f%%, RAM %.0f MB (con %.0f MB)",
            val[0].fps, val[0].gpuMs, val[0].gpuPct, val[0].cpuPct, val[0].ramMB, val[0].freeMB);
    for (int i = 0; i < kLiveCount; i++) {
        LoadVal a = val[2 * i], b = val[2 * i + 2], x = val[2 * i + 1];
        double sign = base[i] ? -1 : 1;          // luon ghi chi phi cua viec BAT
        LogLine(@"DO: %-24s (dang %s) khi bat: GPU %+.1f ms, CPU %+.0f%%, RAM %+.0f MB | luc thu %.1f FPS, goc lech %.1f ms",
                FieldAt(kLiveOff[i])->name, base[i] ? "BAT" : "TAT",
                sign * (x.gpuMs - (a.gpuMs + b.gpuMs) / 2), sign * (x.cpuPct - (a.cpuPct + b.cpuPct) / 2),
                sign * (x.ramMB - (a.ramMB + b.ramMB) / 2), x.fps, fabs(a.gpuMs - b.gpuMs));
    }
    LogLine(@"DO: xong, da tra ve cai dat cu");
    [[NSUserDefaults standardUserDefaults] setBool:NO forKey:@"gfx_bench"];
}
// Goi moi giay tren luong chinh
static void LiveTick(BOOL valid) {
    uint8_t *s = EngineSettings();
    if (!s || *(uint16_t *)(s + kCapPlay) == 0) return;              // engine chua nap cau hinh
    if (gBench < 0 && gPrefsDirty) { gPrefsDirty = NO; if (gTicks > 20) ApplyLive(s); }
    BenchTick(s, valid);
}
