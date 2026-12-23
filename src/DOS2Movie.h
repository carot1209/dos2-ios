#pragma once
// v3.23: phim (.bk2) trong goi du lieu dung lai phat duoc.
//  - Goi goc co co 0x2 trong phan dau: file khong nen duoc doc thang tu file .pak, nen ham mo phim (0x10079ff6c) dua cho Bink "duong dan .pak + vi tri".
//  - Goi DOS2iOS* khong co co do: file duoc anh xa vao RAM, ten van la duong dan ao. Bink tu open() duong dan ao, khong co tren dia, nen game bo qua phim ma khong bao gi.
//  - Chi bat co cho dung goi chua phim va chi trong luc mo phim, de cach doc texture va am thanh giu nguyen nhu cu.
#import "DOS2Video.h"

#define kVA_MovVt    0x101dc7538ULL      // BinkManager
#define kVA_MovOpen  0x10079ff6cULL      // +0x90: mo phim
#define kVA_PakMgr   0x101d98678ULL      // o tro toi bien giu lop quan ly goi: +0x20 mang goi; moi goi: +0x1e co (1 byte), +0x30 bang ten file
#define kVA_PakOpen  0x1008add9cULL      // mo mot file trong goi, noi doc co
#define kVA_PakHas   0x100833c70ULL      // goi co file nay khong
#define kVA_BinkErr  0x101eeb720ULL      // loi gan nhat cua Bink (chuoi)

static uint32_t (*gMovOpen)(void *, const uint8_t *, uint32_t, uint32_t), (*gPakHas)(void *, const char *);

static const char *GameStr(const uint8_t *s) { return ((const int8_t *)s)[15] < 0 ? *(const char *const *)s : (const char *)s; }
static uint8_t *PakOf(const char *path) {                                          // goi dau tien co file, dung thu tu game tim
    uint8_t **hold = *(uint8_t ***)(kVA_PakMgr + gSlide), *m = hold ? *hold : NULL;
    if (!m || !gPakHas) return NULL;
    uint8_t **list = *(uint8_t ***)(m + 0x20);
    for (unsigned i = 0, n = list ? ArrLen(m + 0x18) : 0; i < n; i++) {
        void *map = list[i] ? *(void **)(list[i] + 0x30) : NULL;
        if (map && gPakHas(map, path)) return list[i];
    }
    return NULL;
}
static uint32_t h_movOpen(void *self, const uint8_t *path, uint32_t play, uint32_t hold) {
    const char *full = GameStr(path), *name = full ? strrchr(full, '/') : NULL;
    uint8_t *p = full ? PakOf(full) : NULL;
    BOOL set = p && !(p[0x1e] & 6);                                                // 4 = goi nen lien khoi, khong doc thang duoc
    if (set) p[0x1e] |= 2;
    uint32_t ok = gMovOpen(self, path, play, hold);
    if (set) p[0x1e] &= ~2;
    LogLine(@"PHIM: %s mo=%u%@", name ? name + 1 : "?", ok, ok ? (set ? @" (bat co goi)" : @"") : [NSString stringWithFormat:@" goi=%d loi=%s", p != NULL, (const char *)(kVA_BinkErr + gSlide)]);
    return ok;
}
static void InstallMovie(void) {
    BOOL ok = gEngineOK && CodeAt(kVA_PakHas) == 0xd102c3ff && CodeAt(kVA_PakOpen) == 0xd10343ff;
    if (ok) gPakHas = (uint32_t (*)(void *, const char *))(kVA_PakHas + gSlide);
    ok = ok && SlotSwap(kVA_MovVt + 0x90, kVA_MovOpen, 0xd10383ff, h_movOpen, (void **)&gMovOpen);
    LogLine(@"PHIM: sua cach mo phim=%d", ok);
}

// v3.24 (Dot 1 - muc 1.7): thu A/B co 0x2 doc thang file cho cac goi khong nen lien khoi chua co co nay (toan bo la goi DOS2iOS*).
// Tuong thich voi h_movOpen o tren: khi co 0x2 da bat san, h_movOpen khong dong vao co nua.
static BOOL gPakDirect = NO;
static unsigned gPakDirectDone = 0, gPakDirectSeen = 0;
static unsigned PakDirectApply(void) {
    if (!gEngineOK) return 0;
    uint8_t **hold = *(uint8_t ***)(kVA_PakMgr + gSlide), *m = hold ? *hold : NULL;
    if (!m) return 0;
    uint8_t **list = *(uint8_t ***)(m + 0x20);
    unsigned n = list ? ArrLen(m + 0x18) : 0, changed = 0;
    for (unsigned i = 0; i < n; i++) {
        uint8_t *p = list[i];
        if (p && !(p[0x1e] & 6)) { p[0x1e] |= 2; changed++; }
    }
    gPakDirectDone += changed;
    if (changed || n != gPakDirectSeen) {
        gPakDirectSeen = n;
        if (changed) LogLine(@"PAK: da bat co doc thang 0x2 cho +%u goi (tong %u/%u)", changed, gPakDirectDone, n);
    }
    return changed;
}
