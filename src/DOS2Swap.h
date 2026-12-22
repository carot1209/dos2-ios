#pragma once
// v3.15: dua du lieu lon cua engine sang bo nho co file phia sau (bat/tat bang muc "mem_swap").
//
// iOS tat game khi phys_footprint cham muc ~2348 MB. Trang nho anh xa tu file (MAP_SHARED) khong nam trong so do: khi thieu RAM
// he dieu hanh ghi no ra file roi lay lai, giong file swap tren PC. O day co mot bo cap phat nho nam tron trong vung nhu vay.
//
//  - Chi nhan: ham cap chung cua engine (0x10083e7a4, tru khoi >= 8 MB vi do la pool am thanh can chay dung gio)
//    va hai vung ServerLevel / ClientLevel (0x1008a5634). Moi noi khac van dung malloc cua he thong.
//  - Khoi <= 32 KB: 40 co, moi co chia tu trang 64 KB. Lon hon: cap ca day trang 64 KB lien nhau.
//  - Dang ky them mot malloc zone, nen neu thu vien he thong goi free/realloc/malloc_size tren con tro nay thi van dung.
//  - Het cho, khong tao duoc file, hoac tu do thay van bi tinh vao RAM: quay ve malloc thuong.
#import "DOS2Engine.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <os/lock.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#define kSwPage   65536u
#define kSwSeg    (64u << 20)
#define kSwMax    (1536ull << 20)
#define kSwPages  ((uint32_t)(kSwMax / kSwPage))
#define kSwSmall  32768u
#define kSwClasses 40
#define kSwBigSkip (8u << 20)
#ifndef F_SETPROTECTIONCLASS
#define F_SETPROTECTIONCLASS 64
#endif

enum { SW_FREE = 0, SW_SMALL = 1, SW_HEAD = 2, SW_BODY = 3 };
typedef struct { uint32_t next, prev, run; uint16_t used, cap, bump, freeHead; uint8_t cls, listed; } SwPage;   // next/prev/freeHead: +1, 0 = het
static uint8_t gSwState[kSwPages];
static SwPage gSwPg[kSwPages];
static uint32_t gSwList[kSwClasses];
static os_unfair_lock gSwLock[kSwClasses];                                    // = OS_UNFAIR_LOCK_INIT (0)
static os_unfair_lock gSwPageLock = OS_UNFAIR_LOCK_INIT;
static uintptr_t gSwBase = 0;
static size_t gSwCap = 0, gSwMapped = 0;                                      // byte
static uint32_t gSwHint = 0;                                                  // moi trang truoc day deu dang dung
static int gSwFd = -1;
static void *(*sw_mmap)(void *, size_t, int, int, int, off_t);                // ham goc, khong qua phan do cua DOS2Mem.h
static BOOL gSwapOn = NO, gSwFull = NO;
static int64_t gSwLive = 0;                                                   // byte dang cap
static uintptr_t gSwRetEngine, gSwRetLevel;                                   // dia chi tro ve sau lenh goi malloc

static inline BOOL SwapOwns(const void *p) { return (uintptr_t)p - gSwBase < gSwCap; }
static inline uint32_t SwClass(size_t n) {
    if (n <= 128) return n ? (uint32_t)((n + 15) / 16 - 1) : 0;
    uint32_t k = 63 - (uint32_t)__builtin_clzll(n - 1);
    return 8 + (k - 7) * 4 + (uint32_t)((n - 1) >> (k - 2)) - 4;
}
static inline uint32_t SwClassSize(uint32_t c) {
    if (c < 8) return (c + 1) * 16;
    return (5 + (c & 3)) << ((c - 8) / 4 + 5);
}
// Noi them vung nho, giu truoc cho trong tren dia de sau nay ghi ra khong bi loi. Goi duoi gSwPageLock.
static BOOL SwGrow(size_t need) {
    size_t n = need < kSwSeg ? kSwSeg : (need + kSwSeg - 1) / kSwSeg * kSwSeg;
    if (gSwFull || gSwMapped + n > gSwCap) return NO;
    fstore_t fs = { F_ALLOCATEALL, F_PEOFPOSMODE, 0, (off_t)n, 0 };
    if (fcntl(gSwFd, F_PREALLOCATE, &fs) != 0 || ftruncate(gSwFd, (off_t)(gSwMapped + n)) != 0) { gSwFull = YES; return NO; }
    void *want = (void *)(gSwBase + gSwMapped);
    if (sw_mmap(want, n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, gSwFd, (off_t)gSwMapped) != want) { gSwFull = YES; return NO; }
    __atomic_store_n(&gSwMapped, gSwMapped + n, __ATOMIC_RELEASE);
    return YES;
}
static uint32_t SwTakePages(uint32_t n, uint8_t kind) {                       // tra ve so trang + 1, 0 = het cho
    os_unfair_lock_lock(&gSwPageLock);
    uint32_t got = 0;
    for (int again = 0; again < 2 && !got; again++) {
        uint32_t end = (uint32_t)(gSwMapped / kSwPage), i = gSwHint, tail = 0;
        while (i < end) {
            if (gSwState[i] != SW_FREE) { i += gSwState[i] == SW_HEAD ? gSwPg[i].run : 1; continue; }
            uint32_t j = i;
            while (j < end && j - i < n && gSwState[j] == SW_FREE) j++;
            if (j - i == n) { got = i + 1; break; }
            if (j == end) tail = j - i;
            i = j;
        }
        if (!got && (again || !SwGrow((size_t)(n - tail) * kSwPage))) break;
    }
    if (got) {
        uint32_t i = got - 1;
        gSwPg[i].run = n;
        gSwState[i] = kind;
        for (uint32_t k = 1; k < n; k++) gSwState[i + k] = SW_BODY;
        while (gSwHint < kSwPages && gSwState[gSwHint] != SW_FREE) gSwHint++;
    }
    os_unfair_lock_unlock(&gSwPageLock);
    return got;
}
static void SwGivePages(uint32_t i) {
    os_unfair_lock_lock(&gSwPageLock);
    memset(&gSwState[i], SW_FREE, gSwPg[i].run);
    if (i < gSwHint) gSwHint = i;
    os_unfair_lock_unlock(&gSwPageLock);
}
static inline void SwLink(uint32_t c, uint32_t i) {
    SwPage *g = &gSwPg[i];
    g->prev = 0; g->next = gSwList[c]; g->listed = 1;
    if (g->next) gSwPg[g->next - 1].prev = i + 1;
    gSwList[c] = i + 1;
}
static inline void SwUnlink(uint32_t c, uint32_t i) {
    SwPage *g = &gSwPg[i];
    if (g->prev) gSwPg[g->prev - 1].next = g->next; else gSwList[c] = g->next;
    if (g->next) gSwPg[g->next - 1].prev = g->prev;
    g->listed = 0;
}
static void *SwapAlloc(size_t n) {
    if (n > kSwSmall) {
        if (n > kSwMax) return NULL;
        uint32_t k = (uint32_t)((n + kSwPage - 1) / kSwPage), i = SwTakePages(k, SW_HEAD);
        if (!i) return NULL;
        __atomic_add_fetch(&gSwLive, (int64_t)k * kSwPage, __ATOMIC_RELAXED);
        return (void *)(gSwBase + (size_t)(i - 1) * kSwPage);
    }
    uint32_t c = SwClass(n), sz = SwClassSize(c);
    os_unfair_lock_lock(&gSwLock[c]);
    uint32_t i = gSwList[c];
    if (!i) {
        if (!(i = SwTakePages(1, SW_SMALL))) { os_unfair_lock_unlock(&gSwLock[c]); return NULL; }
        SwPage *g = &gSwPg[i - 1];
        g->used = g->bump = g->freeHead = 0; g->cap = (uint16_t)(kSwPage / sz); g->cls = (uint8_t)c;
        SwLink(c, i - 1);
    }
    SwPage *g = &gSwPg[i - 1];
    uint8_t *base = (uint8_t *)gSwBase + (size_t)(i - 1) * kSwPage, *p;
    if (g->freeHead) { p = base + (size_t)(g->freeHead - 1) * sz; g->freeHead = *(uint16_t *)p; }
    else p = base + (size_t)g->bump++ * sz;
    if (++g->used == g->cap) SwUnlink(c, i - 1);
    os_unfair_lock_unlock(&gSwLock[c]);
    __atomic_add_fetch(&gSwLive, sz, __ATOMIC_RELAXED);
    return p;
}
static size_t SwapSize(const void *p) {                                       // 0 = khong phai dau mot khoi
    size_t off = (uintptr_t)p - gSwBase;
    if (off >= gSwCap) return 0;
    uint32_t i = (uint32_t)(off / kSwPage), in = (uint32_t)(off % kSwPage);
    if (gSwState[i] == SW_HEAD) return in ? 0 : (size_t)gSwPg[i].run * kSwPage;
    if (gSwState[i] != SW_SMALL) return 0;
    uint32_t sz = SwClassSize(gSwPg[i].cls);
    return in % sz ? 0 : sz;
}
static void SwapFree(void *p) {
    size_t sz = SwapSize(p);
    if (!sz) { LogLine(@"SWAP: tra con tro la %p, bo qua", p); return; }
    uint32_t i = (uint32_t)(((uintptr_t)p - gSwBase) / kSwPage);
    __atomic_sub_fetch(&gSwLive, (int64_t)sz, __ATOMIC_RELAXED);
    if (gSwState[i] == SW_HEAD) { SwGivePages(i); return; }
    SwPage *g = &gSwPg[i];
    uint32_t c = g->cls;
    os_unfair_lock_lock(&gSwLock[c]);
    *(uint16_t *)p = g->freeHead;
    g->freeHead = (uint16_t)(((uintptr_t)p - gSwBase) % kSwPage / sz + 1);
    if (!g->listed) SwLink(c, i);
    if (--g->used == 0 && (g->next || g->prev)) { SwUnlink(c, i); SwGivePages(i); }     // giu lai mot trang trong moi co
    os_unfair_lock_unlock(&gSwLock[c]);
}
static void *SwapRealloc(void *p, size_t n) {
    size_t old = SwapSize(p);
    if (n <= old && n >= old / 2) return p;
    void *q = SwapAlloc(n ? n : 1);
    if (!q) q = malloc(n ? n : 1);
    if (!q) return NULL;
    memcpy(q, p, old < n ? old : n);
    SwapFree(p);
    return q;
}
// ---------- Zone cho thu vien he thong ----------
static size_t zs_size(malloc_zone_t *z, const void *p) { (void)z; return SwapSize(p); }
static void *zs_malloc(malloc_zone_t *z, size_t n) { (void)z; return SwapAlloc(n); }
static void *zs_calloc(malloc_zone_t *z, size_t a, size_t n) { (void)z; void *p = SwapAlloc(a * n); if (p) memset(p, 0, a * n); return p; }
static void *zs_valloc(malloc_zone_t *z, size_t n) { (void)z; return SwapAlloc(n > kSwSmall ? n : kSwSmall + 1); }
static void zs_free(malloc_zone_t *z, void *p) { (void)z; if (p) SwapFree(p); }
static void *zs_realloc(malloc_zone_t *z, void *p, size_t n) { (void)z; return p ? SwapRealloc(p, n) : SwapAlloc(n); }
static void zs_destroy(malloc_zone_t *z) { (void)z; }
static kern_return_t zi_enum(task_t t, void *c, unsigned m, vm_address_t a, memory_reader_t r, vm_range_recorder_t v) {
    (void)t; (void)c; (void)m; (void)a; (void)r; (void)v; return KERN_SUCCESS;
}
static size_t zi_good(malloc_zone_t *z, size_t n) { (void)z; return n > kSwSmall ? (n + kSwPage - 1) / kSwPage * kSwPage : SwClassSize(SwClass(n)); }
static boolean_t zi_check(malloc_zone_t *z) { (void)z; return 1; }
static void zi_print(malloc_zone_t *z, boolean_t v) { (void)z; (void)v; }
static void zi_log(malloc_zone_t *z, void *p) { (void)z; (void)p; }
static void zi_lock(malloc_zone_t *z) { (void)z; }
static void zi_stat(malloc_zone_t *z, malloc_statistics_t *s) { (void)z; memset(s, 0, sizeof *s); }          // khong tinh vao "malloc dang dung"
static boolean_t zi_locked(malloc_zone_t *z) { (void)z; return 0; }
static malloc_introspection_t gSwIntro;
static malloc_zone_t gSwZone;

static double SwFootprint(void) {
    task_vm_info_data_t vm; mach_msg_type_number_t c = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm, &c) == KERN_SUCCESS ? (double)vm.phys_footprint / 1048576.0 : 0;
}
// Phan cua vung file dang nam trong RAM that / da ghi nhung chua luu ra file (MB)
static void SwapResident(double *res, double *dirty) {
    uint64_t r = 0, d = 0;
    vm_address_t a = gSwBase; vm_size_t sz = 0; natural_t depth = 0;
    while (gSwBase && a < gSwBase + gSwMapped) {
        vm_region_submap_info_data_64_t in; mach_msg_type_number_t c = VM_REGION_SUBMAP_INFO_COUNT_64;
        if (vm_region_recurse_64(mach_task_self(), &a, &sz, &depth, (vm_region_recurse_info_t)&in, &c) != KERN_SUCCESS || a >= gSwBase + gSwMapped) break;
        r += in.pages_resident; d += in.pages_dirtied;
        a += sz;
    }
    *res = (double)r * (double)vm_kernel_page_size / 1048576.0; *dirty = (double)d * (double)vm_kernel_page_size / 1048576.0;
}
static BOOL SwapInit(NSString *dir) {
    const char *path = [dir stringByAppendingPathComponent:@"dos2ram.bin"].fileSystemRepresentation;
    sw_mmap = dlsym(RTLD_DEFAULT, "mmap");
    if (!sw_mmap) return NO;
    unlink(path);
    gSwFd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (gSwFd < 0) { LogLine(@"SWAP: khong tao duoc file tam (loi %d), dung bo nho thuong", errno); return NO; }
    fcntl(gSwFd, F_SETPROTECTIONCLASS, 4);                                    // doc/ghi duoc ca khi khoa may
    unlink(path);                                                             // game thoat la iOS tu xoa, ke ca khi vang
    for (size_t want = kSwMax; want >= (512u << 20) && !gSwCap; want -= 256u << 20) {
        void *p = sw_mmap(NULL, want + kSwPage, PROT_NONE, MAP_ANON | MAP_PRIVATE | MAP_NORESERVE, -1, 0);
        if (p == MAP_FAILED) continue;
        gSwBase = ((uintptr_t)p + kSwPage - 1) & ~(uintptr_t)(kSwPage - 1);
        gSwCap = want;
    }
    os_unfair_lock_lock(&gSwPageLock);
    BOOL ok = gSwCap && SwGrow(kSwSeg);
    os_unfair_lock_unlock(&gSwPageLock);
    if (!ok) { LogLine(@"SWAP: khong du cho trong tren may (loi %d), dung bo nho thuong", errno); return NO; }
    // Tu do ngay tren may nay: ghi 32 MB roi xem iOS co tinh vao RAM cua game khong
    double before = SwFootprint();
    memset((void *)gSwBase, 0xA5, 32u << 20);
    double add = SwFootprint() - before;
    LogLine(@"SWAP: ghi thu 32 MB, RAM bi tinh them %.1f MB, danh san toi da %zu MB", add, gSwCap >> 20);
    if (add > 8) { LogLine(@"SWAP: vung file van bi tinh vao RAM, khong dung"); return NO; }
    gSwIntro = (malloc_introspection_t){ .enumerator = zi_enum, .good_size = zi_good, .check = zi_check, .print = zi_print, .log = zi_log,
        .force_lock = zi_lock, .force_unlock = zi_lock, .statistics = zi_stat, .zone_locked = zi_locked };
    gSwZone = (malloc_zone_t){ .size = zs_size, .malloc = zs_malloc, .calloc = zs_calloc, .valloc = zs_valloc, .free = zs_free,
        .realloc = zs_realloc, .destroy = zs_destroy, .zone_name = "DOS2Swap", .introspect = &gSwIntro, .version = 4 };
    malloc_zone_register(&gSwZone);
    return YES;
}
static inline BOOL SwapWants(uintptr_t ra, size_t n) {
    if (!gSwapOn) return NO;
    return (ra == gSwRetEngine && n < kSwBigSkip) || (ra == gSwRetLevel && (n == 0x4400000 || n == 0x6900000));
}
