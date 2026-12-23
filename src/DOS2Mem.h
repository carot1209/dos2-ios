#pragma once
// v3.13: tim xem thu gi trong game chiem RAM (bat/tat bang muc "mem_trace").
//
//  - Thay malloc/free/new/mmap... CHI trong bang goi ham cua file chay game (khong dung toi thu vien he thong).
//    Khoi >= 64 KB ghi het; khoi nho lay mau cu moi 64 KB ghi mot lan, nen it ton CPU va tong van dung gan dung.
//    Moi mau giu day goi ham (dia chi trong file chay, chua cong slide) de tra nguoc ra phan nao cua engine.
//  - Texture/buffer/heap Metal: hook ham tao va dealloc cua dung lop dang chay.
//  - Luong rieng xem RAM moi 0,5 giay; ghi "RAM:" khi thay doi nhieu va "RAMCT" (chi tiet) moi khi tang them 150 MB
//    hoac sap het. Ghi ngay luc do, vi iOS tat game khi het RAM ma khong bao truoc.
#import "DOS2Engine.h"
#import "DOS2Heap.h"
#import "DOS2Swap.h"
#include "fishhook.h"
#include <dlfcn.h>
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <os/lock.h>
#include <os/proc.h>
#include <pthread.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#define kMemStep   65536                 // khoang lay mau (byte)
#define kMemBuckets 16384                // x 8 o moi ngan
#define kMemSites  8192
#define kMemDepth  10
enum { MK_MALLOC, MK_MMAP, MK_TEX, MK_BUF, MK_HEAP, MK_TEXHEAP, MK_SWAP, MK_COUNT };
static BOOL gMemOn = NO;                 // co do hay khong (cac ham thay the con dung cho DOS2Swap.h)
static const char *const kMemKind[MK_COUNT] = { "malloc", "mmap", "texture", "buffer", "heap", "tex-trong-heap", "file-tam" };

typedef struct { uintptr_t p; uint32_t w, site; } MemSlot;
typedef struct { uint64_t hash; int64_t live; uint32_t n, aux; uint8_t kind, depth; uint32_t pc[kMemDepth]; } MemSite;
static MemSlot gMemSlot[kMemBuckets][8] __attribute__((aligned(128)));
static MemSite gMemSite[kMemSites];
static int gMemSiteN = 0;
static uint32_t gMemDrop = 0;            // so mau khong con cho ghi
static int64_t gMemKindLive[MK_COUNT];
static os_unfair_lock gMemLock = OS_UNFAIR_LOCK_INIT;
static uintptr_t gMemTextLo, gMemTextHi;
static __thread int64_t tMemLeft;
static __thread uint32_t tMemRnd;
static __thread uintptr_t tMemStackTop;
static __thread int tMemInMetal;

static inline MemSlot *MemBucket(uintptr_t p) {
    return gMemSlot[((uint64_t)(p >> 4) * 0x9E3779B97F4A7C15ULL) >> 50];      // 14 bit cao
}
static uint32_t MemSiteFor(int kind, uint32_t aux, const uint32_t *pc, int depth) {
    uint64_t h = 1469598103934665603ULL ^ ((uint64_t)aux << 8 | (uint64_t)kind);
    for (int i = 0; i < depth; i++) h = (h ^ pc[i]) * 1099511628211ULL;
    if (!h) h = 1;
    uint32_t i = (uint32_t)(h >> 32) % (kMemSites - 1) + 1, r = 0;            // o 0 = "khac" (het cho)
    os_unfair_lock_lock(&gMemLock);
    for (int k = 0; k < 64; k++, i = i % (kMemSites - 1) + 1) {
        MemSite *s = &gMemSite[i];
        if (s->hash == h) { r = i; break; }
        if (s->hash) continue;
        s->hash = h; s->kind = (uint8_t)kind; s->aux = aux; s->depth = (uint8_t)depth;
        for (int j = 0; j < depth; j++) s->pc[j] = pc[j];
        gMemSiteN++; r = i;
        break;
    }
    os_unfair_lock_unlock(&gMemLock);
    return r;
}
// Di nguoc day goi ham qua x29. Chi doc trong pham vi stack cua luong nay.
static __attribute__((noinline)) void MemAdd(void *ptr, size_t w, int kind, uint32_t aux) {
    if (!ptr) return;
    if (!tMemStackTop) tMemStackTop = (uintptr_t)pthread_get_stackaddr_np(pthread_self());
    uint32_t pc[kMemDepth];
    int d = 0;
    uintptr_t fp = (uintptr_t)__builtin_frame_address(0);
    for (int guard = 0; guard < 48 && d < kMemDepth; guard++) {
        if ((fp & 7) || fp + 16 > tMemStackTop) break;
        uintptr_t next = ((uintptr_t *)fp)[0], ra = ((uintptr_t *)fp)[1] & 0xFFFFFFFFFULL;
        if (ra >= gMemTextLo && ra < gMemTextHi) pc[d++] = (uint32_t)(ra - gMemTextLo);
        if (next <= fp) break;
        fp = next;
    }
    uint32_t w32 = w > 0xFFFFFFFFUL ? 0xFFFFFFFFU : (uint32_t)w, site = MemSiteFor(kind, aux, pc, d);
    MemSlot *b = MemBucket((uintptr_t)ptr);
    for (int i = 0; i < 8; i++) {
        uintptr_t zero = 0;
        if (!__atomic_compare_exchange_n(&b[i].p, &zero, (uintptr_t)1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) continue;
        b[i].w = w32; b[i].site = site;
        __atomic_add_fetch(&gMemSite[site].live, (int64_t)w32, __ATOMIC_RELAXED);
        __atomic_add_fetch(&gMemSite[site].n, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&gMemKindLive[kind], (int64_t)w32, __ATOMIC_RELAXED);
        __atomic_store_n(&b[i].p, (uintptr_t)ptr, __ATOMIC_RELEASE);
        return;
    }
    __atomic_add_fetch(&gMemDrop, 1, __ATOMIC_RELAXED);
}
// Phai goi TRUOC khi tra bo nho that, neu khong luong khac co the nhan lai dung dia chi do
static inline void MemDel(void *ptr, int kind) {
    if (!ptr || !gMemOn) return;
    MemSlot *b = MemBucket((uintptr_t)ptr);
    for (int i = 0; i < 8; i++) {
        if (__atomic_load_n(&b[i].p, __ATOMIC_ACQUIRE) != (uintptr_t)ptr) continue;
        int64_t w = b[i].w; uint32_t site = b[i].site;
        __atomic_sub_fetch(&gMemSite[site].live, w, __ATOMIC_RELAXED);
        __atomic_sub_fetch(&gMemSite[site].n, 1, __ATOMIC_RELAXED);
        __atomic_sub_fetch(&gMemKindLive[kind], w, __ATOMIC_RELAXED);
        __atomic_store_n(&b[i].p, (uintptr_t)0, __ATOMIC_RELEASE);
        return;
    }
}
static inline __attribute__((always_inline)) void MemNoteAs(void *p, size_t n, int kind) {
    if (!gMemOn) return;
    if (n >= kMemStep) { MemAdd(p, n, kind, 0); return; }
    if ((tMemLeft -= (int64_t)(n < 16 ? 16 : n)) > 0) return;
    tMemRnd = tMemRnd * 1664525u + 1013904223u;                               // lech ngau nhien 50-150%, tranh trung nhip
    tMemLeft += kMemStep / 2 + (tMemRnd >> 16);                               // cong don phan du, neu khong tong bi thap
    MemAdd(p, kMemStep, kind, 0);
}
static inline __attribute__((always_inline)) void MemNote(void *p, size_t n) { MemNoteAs(p, n, MK_MALLOC); }

// ---------- Ham cap phat ----------
static void *(*o_malloc)(size_t), *(*o_calloc)(size_t, size_t), *(*o_realloc)(void *, size_t);
static void (*o_free)(void *), (*o_del)(void *), (*o_dela)(void *);
static int (*o_memalign)(void **, size_t, size_t);
static void *(*o_new)(size_t), *(*o_newa)(size_t), *(*o_newan)(size_t, const void *);
static void *(*o_mmap)(void *, size_t, int, int, int, off_t);
static int (*o_munmap)(void *, size_t);
static kern_return_t (*o_vmalloc)(vm_map_t, vm_address_t *, vm_size_t, int);
static kern_return_t (*o_vmdealloc)(vm_map_t, vm_address_t, vm_size_t);

static size_t (*o_msize)(const void *);
static void *m_malloc(size_t n) {
    if (SwapWants((uintptr_t)__builtin_return_address(0), n)) {
        void *q = SwapAlloc(n);
        if (q) { MemNoteAs(q, n, MK_SWAP); return q; }
    }
    void *p = o_malloc(n); MemNote(p, n); return p;
}
static size_t m_msize(const void *p) { return SwapOwns(p) ? SwapSize(p) : o_msize(p); }
#define SWAP_FREE(p) do { if (SwapOwns(p)) { MemDel(p, MK_SWAP); SwapFree(p); return; } } while (0)
static void *m_calloc(size_t a, size_t n) { void *p = o_calloc(a, n); if (p) MemNote(p, a * n); return p; }
static void *m_realloc(void *q, size_t n) {
    if (q && SwapOwns(q)) {
        MemDel(q, MK_SWAP);
        void *r = SwapRealloc(q, n);
        if (r) MemNoteAs(r, n, SwapOwns(r) ? MK_SWAP : MK_MALLOC);
        return r;
    }
    MemDel(q, MK_MALLOC); void *p = o_realloc(q, n); if (p) MemNote(p, n); return p; }
static void m_free(void *p) { SWAP_FREE(p); MemDel(p, MK_MALLOC); o_free(p); }
static int m_memalign(void **out, size_t al, size_t n) { int r = o_memalign(out, al, n); if (r == 0) MemNote(*out, n); return r; }
static void *m_new(size_t n) { void *p = o_new(n); MemNote(p, n); return p; }
static void *m_newa(size_t n) { void *p = o_newa(n); MemNote(p, n); return p; }
static void *m_newan(size_t n, const void *t) { void *p = o_newan(n, t); if (p) MemNote(p, n); return p; }
static void m_del(void *p) { SWAP_FREE(p); MemDel(p, MK_MALLOC); o_del(p); }
static void m_dela(void *p) { SWAP_FREE(p); MemDel(p, MK_MALLOC); o_dela(p); }
static void *m_mmap(void *a, size_t n, int pr, int fl, int fd, off_t off) {
    void *p = o_mmap(a, n, pr, fl, fd, off);
    if (p != MAP_FAILED && gMemOn) MemAdd(p, n, MK_MMAP, fd >= 0 && !(fl & MAP_ANON));  // aux 1 = anh xa file (khong tinh vao RAM)
    return p;
}
static int m_munmap(void *p, size_t n) { MemDel(p, MK_MMAP); return o_munmap(p, n); }
static kern_return_t m_vmalloc(vm_map_t t, vm_address_t *a, vm_size_t n, int fl) {
    kern_return_t r = o_vmalloc(t, a, n, fl);
    if (r == KERN_SUCCESS && gMemOn) MemAdd((void *)*a, n, MK_MMAP, 0);
    return r;
}
static kern_return_t m_vmdealloc(vm_map_t t, vm_address_t a, vm_size_t n) { MemDel((void *)a, MK_MMAP); return o_vmdealloc(t, a, n); }

// Lay ham goc bang dlsym (khong lay tu bang goi ham cua game: o do co the con la dia chi "chua noi")
static BOOL InstallAllocHooks(void) {
    struct { const char *name; void *hook; void **orig; } h[] = {
        {"malloc", (void *)m_malloc, (void **)&o_malloc}, {"calloc", (void *)m_calloc, (void **)&o_calloc},
        {"realloc", (void *)m_realloc, (void **)&o_realloc}, {"free", (void *)m_free, (void **)&o_free},
        {"posix_memalign", (void *)m_memalign, (void **)&o_memalign},
        {"_Znwm", (void *)m_new, (void **)&o_new}, {"_Znam", (void *)m_newa, (void **)&o_newa},
        {"_ZnamRKSt9nothrow_t", (void *)m_newan, (void **)&o_newan},
        {"_ZdlPv", (void *)m_del, (void **)&o_del}, {"_ZdaPv", (void *)m_dela, (void **)&o_dela},
        {"mmap", (void *)m_mmap, (void **)&o_mmap}, {"munmap", (void *)m_munmap, (void **)&o_munmap},
        {"malloc_size", (void *)m_msize, (void **)&o_msize},
        {"vm_allocate", (void *)m_vmalloc, (void **)&o_vmalloc}, {"vm_deallocate", (void *)m_vmdealloc, (void **)&o_vmdealloc},
    };
    enum { N = sizeof h / sizeof h[0] };
    static void *ignored[N];
    struct rebinding rb[N];
    for (int i = 0; i < N; i++) {
        *h[i].orig = dlsym(RTLD_DEFAULT, h[i].name);
        if (!*h[i].orig) { LogLine(@"RAM: khong thay ham %s, bo qua phan do cap phat", h[i].name); return NO; }
        rb[i].name = h[i].name; rb[i].replacement = h[i].hook; rb[i].replaced = &ignored[i];
    }
    return rebind_symbols_image((void *)_dyld_get_image_header(0), gSlide, rb, N) == 0;
}

// ---------- Metal ----------
// Dung void* cho gia tri tra ve: ham "new..." tra doi tuong da giu san, khong de ARC dong vao.
static id gMemDev;
static IMP o_mtex, o_mbuf, o_mbufb, o_mheap, o_htex, o_dtex, o_dbuf, o_dheap;
static size_t MtlSize(void *o) { return o ? ((size_t (*)(void *, SEL))(void *)objc_msgSend)(o, sel_registerName("allocatedSize")) : 0; }
static uint32_t TexAux(void *desc) {                                          // dinh dang | canh lon nhat
    SEL f = sel_registerName("pixelFormat"), a = sel_registerName("width"), b = sel_registerName("height");
    size_t (*g)(void *, SEL) = (size_t (*)(void *, SEL))(void *)objc_msgSend;
    size_t w = g(desc, a), h = g(desc, b), m = w > h ? w : h;
    return (uint32_t)(g(desc, f) & 0xFFF) << 16 | (uint32_t)(m > 0xFFFF ? 0xFFFF : m);
}
static void MemDealloc(void *o, SEL s, IMP orig, int kind) { MemDel(o, kind); ((void (*)(void *, SEL))orig)(o, s); }
static void d_tex(void *o, SEL s) {                                           // texture trong heap va texture rieng cung mot lop
    MemSlot *b = MemBucket((uintptr_t)o);
    int kind = MK_TEX;
    for (int i = 0; i < 8; i++) if (__atomic_load_n(&b[i].p, __ATOMIC_ACQUIRE) == (uintptr_t)o) kind = gMemSite[b[i].site].kind;
    MemDealloc(o, s, o_dtex, kind);
}
static void d_buf(void *o, SEL s) { MemDealloc(o, s, o_dbuf, MK_BUF); }
static void HookDealloc(void *o, IMP hook, IMP *orig) {                       // goi duoi khoa gMetalLock
    if (*orig) return;
    Class c = object_getClass((__bridge id)o);
    SEL s = sel_registerName("dealloc");
    Method m = class_getInstanceMethod(c, s);
    if (!m) return;
    *orig = method_getImplementation(m);
    if (!class_addMethod(c, s, hook, method_getTypeEncoding(m))) method_setImplementation(m, hook);
}
static os_unfair_lock gMetalLock = OS_UNFAIR_LOCK_INIT;
static void *gHeapList[64];                                                    // cac heap dang song, de doc muc dung that
static void d_heap(void *o, SEL s) {
    os_unfair_lock_lock(&gMetalLock);
    for (int i = 0; i < 64; i++) if (gHeapList[i] == o) gHeapList[i] = NULL;
    os_unfair_lock_unlock(&gMetalLock);
    MemDealloc(o, s, o_dheap, MK_HEAP);
}
static void *MetalDone(void *o, int kind, uint32_t aux, IMP dhook, IMP *dorig) {
    if (!o || tMemInMetal) return o;
    os_unfair_lock_lock(&gMetalLock); HookDealloc(o, dhook, dorig); os_unfair_lock_unlock(&gMetalLock);
    MemAdd(o, MtlSize(o), kind, aux);
    return o;
}
#define METAL_CALL(expr) ({ tMemInMetal++; void *r_ = (expr); tMemInMetal--; r_; })
static void *h_mtex(void *d, SEL s, void *desc) {
    return MetalDone(METAL_CALL(((void *(*)(void *, SEL, void *))o_mtex)(d, s, desc)), MK_TEX, TexAux(desc), (IMP)d_tex, &o_dtex);
}
static void *h_htex(void *d, SEL s, void *desc) {
    return MetalDone(METAL_CALL(((void *(*)(void *, SEL, void *))o_htex)(d, s, desc)), MK_TEXHEAP, TexAux(desc), (IMP)d_tex, &o_dtex);
}
static void *h_mbuf(void *d, SEL s, size_t n, size_t opt) {
    return MetalDone(METAL_CALL(((void *(*)(void *, SEL, size_t, size_t))o_mbuf)(d, s, n, opt)), MK_BUF, 0, (IMP)d_buf, &o_dbuf);
}
static void *h_mbufb(void *d, SEL s, const void *p, size_t n, size_t opt) {
    return MetalDone(METAL_CALL(((void *(*)(void *, SEL, const void *, size_t, size_t))o_mbufb)(d, s, p, n, opt)), MK_BUF, 0, (IMP)d_buf, &o_dbuf);
}
static void *h_mheap(void *d, SEL s, void *desc) {
    void *o = METAL_CALL(((void *(*)(void *, SEL, void *))o_mheap)(d, s, desc));
    if (!o || tMemInMetal || object_getClass((__bridge id)o) == [DOS2HeapPool class] || object_getClass((__bridge id)o) == [DOS2PlaceHeap class]) return o;   // cac khoi ben trong tu di qua day
    os_unfair_lock_lock(&gMetalLock);
    HookDealloc(o, (IMP)d_heap, &o_dheap);
    for (int i = 0; i < 64; i++) if (!gHeapList[i]) { gHeapList[i] = o; break; }
    if (!o_htex) {
        Method m = class_getInstanceMethod(object_getClass((__bridge id)o), sel_registerName("newTextureWithDescriptor:"));
        if (m) { o_htex = method_getImplementation(m); method_setImplementation(m, (IMP)h_htex); }
    }
    os_unfair_lock_unlock(&gMetalLock);
    MemAdd(o, ((size_t (*)(void *, SEL))(void *)objc_msgSend)(o, sel_registerName("size")), MK_HEAP, 0);
    return o;
}
static void HookDevice(Class c, const char *sel, IMP hook, IMP *orig) {
    Method m = class_getInstanceMethod(c, sel_registerName(sel));
    if (!m) { LogLine(@"RAM: khong thay %s", sel); return; }
    *orig = method_getImplementation(m);                                      // gan truoc khi doi
    method_setImplementation(m, hook);
}
static void InstallMetalHooks(void) {
    id (*mk)(void) = (id (*)(void))dlsym(RTLD_DEFAULT, "MTLCreateSystemDefaultDevice");
    gMemDev = mk ? mk() : nil;
    if (!gMemDev) { LogLine(@"RAM: khong co thiet bi Metal"); return; }
    Class c = object_getClass(gMemDev);
    HookDevice(c, "newTextureWithDescriptor:", (IMP)h_mtex, &o_mtex);
    HookDevice(c, "newBufferWithLength:options:", (IMP)h_mbuf, &o_mbuf);
    HookDevice(c, "newBufferWithBytes:length:options:", (IMP)h_mbufb, &o_mbufb);
    HookDevice(c, "newHeapWithDescriptor:", (IMP)h_mheap, &o_mheap);
}

// ---------- Ghi ket qua ----------
#define MB(x) ((double)(x) / 1048576.0)
static double MemFootprint(void) {
    task_vm_info_data_t vm; mach_msg_type_number_t c = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm, &c) == KERN_SUCCESS ? MB(vm.phys_footprint) : 0;
}
static double MemMetal(void) {
    return gMemDev ? MB(((size_t (*)(id, SEL))objc_msgSend)(gMemDev, sel_registerName("currentAllocatedSize"))) : 0;
}
// RAM that theo nhan vung nho cua he dieu hanh (1-12 = malloc, 30 = stack, 88/100 = do hoa...). Tinh trang da ghi + da nen.
static NSString *MemRegions(void) {
    static uint64_t dirty[256]; static uint32_t count[256];
    NSMutableString *big = [NSMutableString string];
    memset(dirty, 0, sizeof dirty); memset(count, 0, sizeof count);
    vm_address_t a = 0; vm_size_t sz = 0; natural_t depth = 0;
    for (int guard = 0; guard < 60000; guard++) {
        vm_region_submap_info_data_64_t in; mach_msg_type_number_t c = VM_REGION_SUBMAP_INFO_COUNT_64;
        if (vm_region_recurse_64(mach_task_self(), &a, &sz, &depth, (vm_region_recurse_info_t)&in, &c) != KERN_SUCCESS) break;
        if (!in.is_submap && !SwapOwns((void *)a)) {
            unsigned t = in.user_tag & 255;
            uint64_t w = ((uint64_t)in.pages_dirtied + in.pages_swapped_out) * vm_kernel_page_size;
            dirty[t] += w;
            if (sz >= 12u << 20 && t <= 12) [big appendFormat:@" %.0f/%.0f", MB(w), MB(sz)];
            count[t]++;
        }
        a += sz; depth = 0;
    }
    NSMutableString *m = [NSMutableString string];
    for (int k = 0; k < 12; k++) {
        int best = 0;
        for (int t = 1; t < 256; t++) if (dirty[t] > dirty[best]) best = t;
        if (dirty[best] < 3u << 20) break;
        [m appendFormat:@" %d=%.0fMB/%u", best, MB(dirty[best]), count[best]];
        dirty[best] = 0;
    }
    [m appendFormat:@" | khoi malloc lon (da cham/kich thuoc MB):%@", big];
    return m;
}
// Muc dung that cua tung heap Metal
static NSString *MemHeaps(void) {
    NSMutableString *m = [NSMutableString string];
    size_t (*g)(void *, SEL) = (size_t (*)(void *, SEL))(void *)objc_msgSend;
    SEL us = sel_registerName("usedSize"), sz = sel_registerName("size");
    double v[64][2]; int n = 0;
    os_unfair_lock_lock(&gMetalLock);
    for (int i = 0; i < 64; i++) if (gHeapList[i]) { v[n][0] = MB(g(gHeapList[i], us)); v[n++][1] = MB(g(gHeapList[i], sz)); }
    os_unfair_lock_unlock(&gMetalLock);
    for (int i = 0; i < n; i++) [m appendFormat:@" %.1f/%.0f", v[i][0], v[i][1]];
    return m;
}
// Gop theo ham: moi dia chi goi duoc cong tong cua MOI diem goi di qua no, nen cac khoan nho cung hien ra
static void MemByFunc(int no) {
    enum { N = 32768 };
    static uint32_t pc[N]; static int64_t sum[N];
    memset(pc, 0, sizeof pc); memset(sum, 0, sizeof sum);
    for (int i = 1; i < kMemSites; i++) {
        MemSite *s = &gMemSite[i];
        int64_t v = __atomic_load_n(&s->live, __ATOMIC_RELAXED);
        if (v <= 0 || (s->kind != MK_MALLOC && s->kind != MK_SWAP)) continue;
        for (int j = 0; j < s->depth; j++) {
            BOOL dup = NO;                                                    // ham de quy chi tinh mot lan
            for (int k = 0; k < j; k++) if (s->pc[k] == s->pc[j]) dup = YES;
            if (dup) continue;
            uint32_t h = (s->pc[j] * 2654435761u) >> 17;
            for (int k = 0; k < 256; k++, h = (h + 1) & (N - 1)) {
                if (pc[h] && pc[h] != s->pc[j]) continue;
                pc[h] = s->pc[j]; sum[h] += v;
                break;
            }
        }
    }
    NSMutableString *m = [NSMutableString string];
    for (int k = 1; k <= 240; k++) {
        int best = -1; int64_t bv = 4 << 20;
        for (int i = 0; i < N; i++) if (sum[i] > bv) { bv = sum[i]; best = i; }
        if (best >= 0) { [m appendFormat:@" %x=%.0f", pc[best], MB(bv)]; sum[best] = 0; }
        if (m.length && (best < 0 || k % 20 == 0)) { LogLine(@"RAMCT %d>%@", no, m); [m setString:@""]; }
        if (best < 0) break;
    }
}
static void MemDump(double foot, double avail) {
    static int no = 0;
    if (++no > 24) return;
    LogLine(@"RAMCT %d: RAM %.0f MB (con %.0f), Metal %.0f MB, theo doi: malloc %.0f, mmap %.0f, texture %.0f, buffer %.0f, heap %.0f, tex-trong-heap %.0f MB; %d diem goi, bo %u mau",
            no, foot, avail, MemMetal(), MB(gMemKindLive[MK_MALLOC]), MB(gMemKindLive[MK_MMAP]), MB(gMemKindLive[MK_TEX]),
            MB(gMemKindLive[MK_BUF]), MB(gMemKindLive[MK_HEAP]), MB(gMemKindLive[MK_TEXHEAP]), gMemSiteN, gMemDrop);
    static uint8_t used[kMemSites];
    memset(used, 0, sizeof used);
    for (int k = 0; k < 60; k++) {
        int best = -1; int64_t bv = 3 << 20;                                  // bo qua diem duoi 3 MB
        for (int i = 0; i < kMemSites; i++) {
            int64_t v = gMemSite[i].live;
            if (!used[i] && v > bv) { bv = v; best = i; }
        }
        if (best < 0) break;
        used[best] = 1;
        MemSite *s = &gMemSite[best];
        char buf[kMemDepth * 12 + 1]; int o = 0; buf[0] = 0;
        for (int i = 0; i < s->depth; i++) o += snprintf(buf + o, sizeof buf - (size_t)o, " %x", s->pc[i]);
        if (s->kind == MK_TEX || s->kind == MK_TEXHEAP)
            LogLine(@"RAMCT %d| %.1f MB x%u %s fmt=%u canh=%u%s", no, MB(bv), s->n, kMemKind[s->kind], s->aux >> 16, s->aux & 0xFFFF, buf);
        else
            LogLine(@"RAMCT %d| %.1f MB x%u %s%s%s", no, MB(bv), s->n, best ? kMemKind[s->kind] : "khac", s->aux ? "(file)" : "", buf);
    }
    double sr = 0, sd = 0;
    if (gSwapOn) SwapResident(&sr, &sd);
    LogLine(@"RAMCT %d: file tam: game dung %.0f MB, da mo %zu MB, dang nam trong RAM %.0f MB, chua luu ra file %.0f MB%s", no, MB(gSwLive), gSwMapped >> 20, sr, sd, gSwFull ? ", HET CHO" : "");
    LogLine(@"RAMCT %d: heap Metal (dang dung/kich thuoc MB):%@", no, MemHeaps());
    LogPlaceHeapStat();
    MemByFunc(no);
    // Hai so nay cham hon va co the khoa bo cap phat mot luc, nen ghi sau cung
    LogLine(@"RAMCT %d: vung nho:%@", no, MemRegions());
    malloc_statistics_t st = {0};
    malloc_zone_statistics(NULL, &st);
    LogLine(@"RAMCT %d: malloc dang dung %.0f MB, giu cho %.0f MB, %u khoi", no, MB(st.size_in_use), MB(st.size_allocated), st.blocks_in_use);
}
static void *MemWatch(void *arg) {
    (void)arg;
    pthread_setname_np("DOS2 RAM");
    double shown = 0, dumped = 0, lowMark = 1e9;
    for (;;) {
        usleep(500000);
        @autoreleasepool {
            double f = MemFootprint(), av = MB(os_proc_available_memory());
            if (fabs(f - shown) >= 40) {
                shown = f;
                LogLine(@"RAM: %.0f MB (con %.0f) Metal %.0f malloc~%.0f mmap %.0f file-tam %.0f", f, av, MemMetal(), MB(gMemKindLive[MK_MALLOC]), MB(gMemKindLive[MK_MMAP]), MB(gSwLive));
            }
            if (f < dumped - 400) { dumped = f; lowMark = 1e9; }              // da tra RAM (ve menu): cho phep chup lai
            BOOL low = av < 200 && av < lowMark - 50;
            if (f > 300 && (f - dumped >= 150 || low)) {
                dumped = f;
                if (low) lowMark = av;
                MemDump(f, av);
            }
        }
    }
}
static void StartMemTrace(void) {
    if (!gEngineOK) { LogLine(@"RAM: khong phai ban 3.6.72, khong do"); return; }
    const struct mach_header_64 *mh = (const struct mach_header_64 *)_dyld_get_image_header(0);
    const struct load_command *lc = (const struct load_command *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++, lc = (const struct load_command *)((const char *)lc + lc->cmdsize)) {
        const struct segment_command_64 *sg = (const struct segment_command_64 *)lc;
        if (lc->cmd != LC_SEGMENT_64 || strcmp(sg->segname, "__TEXT")) continue;
        gMemTextLo = (uintptr_t)mh;
        gMemTextHi = (uintptr_t)mh + sg->vmsize;
    }
    if (!gMemTextHi) return;
    InstallMetalHooks();
    gMemOn = YES;
    BOOL ok = o_malloc ? YES : InstallAllocHooks();                          // DOS2Swap co the da gan roi
    pthread_t th;
    if (pthread_create(&th, NULL, MemWatch, NULL) == 0) pthread_detach(th);
    LogLine(@"RAM: bat dau do chi tiet (cap phat=%d, Metal=%d)", ok, o_mtex != NULL);
}

// Goi TRUOC StartMemTrace. gSwRetEngine/gSwRetLevel la dia chi ngay sau lenh "bl malloc" trong file chay.
static void InstallSwap(NSString *dir) {
    if (!gEngineOK) return;
    if (!gSwRetEngine) {
        if (CodeAt(0x10083e7c8) != 0xf90007e0 || CodeAt(0x1008a5638) != 0x14000002) { LogLine(@"SWAP: ma lenh khong khop, khong dung"); return; }
        gSwRetEngine = 0x10083e7c8 + (uintptr_t)gSlide;
        gSwRetLevel = 0x1008a5638 + (uintptr_t)gSlide;
    }
    if (!SwapInit(dir)) return;
    if (!InstallAllocHooks()) { LogLine(@"SWAP: khong gan duoc ham cap phat, khong dung"); return; }
    gSwapOn = YES;
    LogLine(@"SWAP: da bat, du lieu lon cua game nam o file tam");
}
