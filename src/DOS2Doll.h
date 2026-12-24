#pragma once
// v3.26: DO loi nhan vat nhay trong trang bi (muc "doll_probe"). Chi doc va ghi log, khong sua gi.
//
// Quay man hinh 24/12/2026: moi khung hinh nhan vat lech hoac xuong duoi, hoac sang ngang, khong bao gio ca hai, co nguoi khong doi.
// Khong phai do hop bao (doi hop bao thi khoang cach camera cung doi, nguoi phai to nho theo). Doc ma chua ra thu bi doi, nen chep
// cac khoi so lieu moi khung khi trang mo va bao o nao thay doi, tu gia tri nao toi gia tri nao.
#include <mach/mach.h>
#include <wchar.h>

#define kVA_EqTickSlot  0x101e48da8ULL
#define kVA_EqTick      0x101673078ULL   // UIControllerPanelEquipment: moi khung (doi tuong, giay da qua)
#define kVA_EqDrawSlot  0x101e48c38ULL
#define kVA_EqDraw      0x101675bc8ULL   // ve o tu ve cua flash (doi tuong, vung ve); vung ve +0 = ten (wchar_t *)
#define kVA_FindVisual  0x1004125b4ULL
#define kVA_FrameMgrPP  0x101d986a0ULL

enum { DB_DOLL, DB_VIS, DB_CAM, DB_FRAME, DB_REGION, DB_N, DB_MAX = 0x200 };
typedef struct { const char *name; uint32_t len; } DollDef;
static const DollDef kDollDef[DB_N] = {{"bup be", 0xb0}, {"hinh", 0x160}, {"camera", 0x180}, {"khung ve", 0x200}, {"o giao dien", 0xa0}};
typedef struct {
    uint64_t addr;
    BOOL have;
    unsigned moved, n;                                                        // so lan doi dia chi, so mau
    uint8_t prev[DB_MAX];
    uint16_t cnt[DB_MAX / 4];
    float lo[DB_MAX / 4], hi[DB_MAX / 4];
} DollBlock;
static DollBlock gDollB[DB_N];
static unsigned gDollTicks = 0, gDollReports = 0;
static os_unfair_lock gDollLock = OS_UNFAIR_LOCK_INIT;
static void (*gEqTick)(void *, float);
static void (*gEqDraw)(void *, void *);

static BOOL DollRead(uint64_t a, void *out, size_t n) {
    vm_size_t got = 0;
    return a > 0x1000 && vm_read_overwrite(mach_task_self(), (vm_address_t)a, n, (vm_address_t)out, &got) == KERN_SUCCESS && got == n;
}
static uint64_t DollPtr(uint64_t a) { uint64_t v = 0; return DollRead(a, &v, 8) ? v : 0; }

static void DollSample(int k, uint64_t addr) {                                // goi khi dang giu gDollLock
    DollBlock *b = &gDollB[k];
    uint32_t len = kDollDef[k].len;
    uint8_t now[DB_MAX];
    if (!DollRead(addr, now, len)) return;
    b->n++;
    if (k != DB_REGION && b->have && b->addr != addr) { b->moved++; b->have = NO; }     // vung ve nam tren ngan xep, dia chi khong co y nghia
    b->addr = addr;
    for (uint32_t i = 0; i < len / 4; i++) {
        float v, w;
        memcpy(&v, now + i * 4, 4); memcpy(&w, b->prev + i * 4, 4);
        if (!b->have || !memcmp(&v, &w, 4)) continue;
        if (!b->cnt[i]) { b->lo[i] = fminf(v, w); b->hi[i] = fmaxf(v, w); }
        else { b->lo[i] = fminf(b->lo[i], v); b->hi[i] = fmaxf(b->hi[i], v); }
        b->cnt[i]++;
    }
    memcpy(b->prev, now, len);
    b->have = YES;
}
static NSString *DollReport(int k) {
    DollBlock *b = &gDollB[k];
    NSMutableString *s = [NSMutableString stringWithFormat:@"BUPBE %s: %u mau, doi dia chi %u lan", kDollDef[k].name, b->n, b->moved];
    int shown = 0, more = 0;
    for (uint32_t i = 0; i < kDollDef[k].len / 4; i++) {
        if (!b->cnt[i]) continue;
        if (shown++ >= 24) { more++; continue; }
        float a = fabsf(b->lo[i]), z = fabsf(b->hi[i]);
        BOOL num = a < 1e6f && z < 1e6f && (a > 1e-6f || z > 1e-6f);           // con lai la so nguyen hoac con tro, chi bao so lan
        if (num) [s appendFormat:@" | +%x x%u %.4g..%.4g", i * 4, b->cnt[i], b->lo[i], b->hi[i]];
        else [s appendFormat:@" | +%x x%u", i * 4, b->cnt[i]];
    }
    if (more) [s appendFormat:@" | con %d o nua", more];
    if (!shown) [s appendString:@" | khong o nao doi"];
    return s;
}
static uint64_t DollVisual(uint64_t doll) {
    uint64_t w = DollPtr(DollPtr(0x101ea4388ULL + gSlide) + 0x1c0), idx = DollPtr(0x101e71550ULL + gSlide);
    uint64_t none = DollPtr(0x101ed07b8ULL + gSlide), h = DollPtr(doll + 0x40);
    if (!w || h == none || idx > 0xffff) return 0;
    uint64_t sys = DollPtr(DollPtr(w + 0xc0) + idx * 0x30);
    return sys ? (uint64_t)((void *(*)(uint64_t, uint64_t))(kVA_FindVisual + gSlide))(sys, doll + 0x40) : 0;
}
static void h_eqTick(void *o, float dt) {
    gEqTick(o, dt);
    if (gDollReports >= 5) return;
    uint64_t doll = DollPtr((uint64_t)o + 0x2d0);
    if (!doll) return;
    uint64_t vis = DollVisual(doll), cam = DollPtr(doll + 0x20), mgr = DollPtr(DollPtr(kVA_FrameMgrPP + gSlide)), fr = 0;
    int32_t id = -1;
    if (DollRead(doll + 8, &id, 4) && id >= 0 && id < 256) fr = DollPtr(DollPtr(mgr + 0x28) + (uint64_t)id * 8);
    NSMutableArray *out = nil;
    os_unfair_lock_lock(&gDollLock);
    DollSample(DB_DOLL, doll); DollSample(DB_VIS, vis); DollSample(DB_CAM, cam); DollSample(DB_FRAME, fr);
    if (++gDollTicks >= 90) @autoreleasepool {                                // khoang 3 giay
        gDollTicks = 0; gDollReports++;
        out = [NSMutableArray array];
        for (int k = 0; k < DB_N; k++) [out addObject:DollReport(k)];
        memset(gDollB, 0, sizeof gDollB);
    }
    os_unfair_lock_unlock(&gDollLock);
    for (NSString *s in out) LogLine(@"%@", s);
}
static void h_eqDraw(void *o, void *region) {                                 // luong ve
    if (gDollReports < 5 && region) {
        wchar_t nm[5] = {0};
        if (DollRead(DollPtr((uint64_t)region), nm, 16) && !wcscmp(nm, L"doll")) {
            os_unfair_lock_lock(&gDollLock);
            DollSample(DB_REGION, (uint64_t)region);
            os_unfair_lock_unlock(&gDollLock);
        }
    }
    gEqDraw(o, region);
}
static void InstallDollProbe(void) {
    BOOL a = CodeAt(kVA_FindVisual) == 0xd100c3ff && SlotSwap(kVA_EqTickSlot, kVA_EqTick, 0xd10683ff, h_eqTick, (void **)&gEqTick);
    BOOL b = a && SlotSwap(kVA_EqDrawSlot, kVA_EqDraw, 0xa9bd57f6, h_eqDraw, (void **)&gEqDraw);
    LogLine(@"BUPBE: do trang bi=%d%d", a, b);
}
