#pragma once
// v3.22: (1) mo lai trang Video trong menu Options cua game, (2) nut an khung thoai.
//
// Dich nguoc 3.6.72:
//  - Menu Options kieu tay cam (loai 0x57) khong ve nut Video, nhung bam nut so 1 thi game van mo trang do hoa (0x1016f4274 -> loai 0x5b, optionsSettings_c.swf).
//    Nen chi can them mot nut mang so 1 luc game dung menu.
//  - Trang do giu ban nhap cua struct cau hinh: cau hinh +N nam o doi tuong +0x208+N. Bam Accept goi o +0x170 (0x101919bb0): chep ban nhap vao cau hinh va ap dung.
//  - Danh sach do phan giai: trang xin o lop man hinh (0x101dd1598, +0x40), lop nay chi chep ban da liet ke luc khoi dong (dung 1 muc). Muon co du cac muc % thi luc dung trang phai cho engine liet ke lai.
//  - Do phan giai va texture: cho game doi ngay la dung lai toan bo bo dem / nap lai texture khi RAM con it, nen chi luu lai cho lan mo sau.
//  - Moi khung giao dien deu ve qua ig::FlashPlayer o +0xe8 (0x1007ec910). Bo qua lan ve cua khung thoai thi khung van chay, van nhan nut, chi khong hien.
#import "DOS2Engine.h"

#define kVA_FlashVt     0x101dcc430ULL   // ig::FlashPlayer
#define kVA_FlashCall4  0x1007eb240ULL   // +0x80: goi ham flash voi 4 tham so
#define kVA_FlashDraw   0x1007ec910ULL   // +0xe8
#define kVA_OptVt       0x101e4c0f8ULL   // UIOptionsMenu
#define kVA_OptBuild    0x1016f2140ULL   // +0x78: dung cac nut
#define kVA_VidVt       0x101e5ae88ULL   // UIVideoMenu
#define kVA_VidBuild    0x101906398ULL   // +0x78: dung cac dong
#define kVA_VidCommit   0x101919bb0ULL   // +0x170: Accept
#define kVA_MonVt       0x101dd1598ULL   // lop giu danh sach man hinh
#define kVA_MonGet      0x1008efda4ULL   // +0x40: chep danh sach cho nguoi hoi; ham liet ke that la kVA_ModesBegin
#define kVA_DlgVt       0x101e45a90ULL   // UIDialog_c
#define kVA_DlgShow     0x1012d4d08ULL   // +0x50
#define kVA_DlgHide     0x10160dec0ULL   // +0x58; +0x18c int = so lan dang mo
#define kVA_DlgDtor1    0x10160d904ULL   // +0x10
#define kVA_DlgDtor0    0x10160d984ULL   // +0x18

static void (*gToast)(NSString *);       // hien mot dong chu tren man hinh, gan o DOS2Pad.h

// Doi mot o trong bang ham ao; khong khop voi ban da biet thi khong dung vao
static BOOL SlotSwap(uint64_t slotVA, uint64_t fnVA, uint32_t first, void *neu, void **old) {
    uint64_t *slot = (uint64_t *)(slotVA + gSlide), fn = fnVA + gSlide;
    if (!gEngineOK || CodeAt(fnVA) != first || *slot != fn) return NO;
    *old = (void *)fn;
    __atomic_store_n(slot, (uint64_t)neu, __ATOMIC_RELEASE);
    return YES;
}

// ---------- nut Video trong menu Options ----------
typedef struct { const wchar_t *p; uint32_t len, cap; } GameWStr;                  // chuoi dai cua game: bit cao cua cap = nam ngoai, game chi chep ra chu khong giu
typedef struct { int32_t type, _a; uint8_t s[16]; GameWStr w; uint8_t b; uint8_t _b[7]; uint64_t u; double d; } FlashArg;   // 4 = so, 6 = chuoi
_Static_assert(sizeof(FlashArg) == 0x40 && offsetof(FlashArg, w) == 0x18 && offsetof(FlashArg, b) == 0x28 && offsetof(FlashArg, d) == 0x38, "FlashArg");
static void *(*gCall4)(void *, uint32_t, const FlashArg *, const FlashArg *, const FlashArg *, const FlashArg *);
static void (*gOptBuild)(void *);
static void *volatile gOptFlash = NULL;  // khac NULL = game dang dung menu Options

static void *h_call4(void *f, uint32_t idx, const FlashArg *a, const FlashArg *b, const FlashArg *c, const FlashArg *d) {
    if (f == gOptFlash && f && idx == 1 && a->type == 4 && a->d == 2) {            // ngay truoc nut Audio (so 2)
        gOptFlash = NULL;
        static const wchar_t kName[] = L"Video";
        FlashArg id = *a, name = {0}, tip = {0}, on = *d;
        id.d = 1;
        name.type = tip.type = 6;
        name.w = (GameWStr){kName, 5, 6 | 0x80000000u};
        gCall4(f, idx, &id, &name, &tip, &on);
        LogLine(@"VIDEO: da them nut Video vao menu Options");
    }
    return gCall4(f, idx, a, b, c, d);
}
static void h_optBuild(uint8_t *o) {
    if (*(int *)(o + 0xf0) == 0x57) gOptFlash = *(void **)(o + 0x18);
    gOptBuild(o);
    gOptFlash = NULL;
}

// ---------- trang Video ----------
#define kDraft 0x208                     // cau hinh +N = doi tuong +0x208+N
#define kOrig  0x168                     // ban sao cau hinh luc mo trang, cung cach tinh
#define kMons  0x2c0                     // mang man hinh; moi man hinh (0x78 byte) mo dau bang mang do phan giai (0x14 byte: man hinh, rong, cao, tan so tu, mau)
static void (*gVidBuild)(uint8_t *), (*gVidCommit)(uint8_t *);
static uint8_t gVidWas[0x70];            // ban nhap luc vua mo trang: khac cho nao la nguoi dung vua doi cho do
static BOOL gVidOpen = NO;

static void SetPref(NSString *k, long v) { [[NSUserDefaults standardUserDefaults] setInteger:v forKey:k]; }
static long FpsFrom(BOOL on, int v) { return !on || v >= 45 ? 60 : v >= 25 ? 30 : 20; }     // man hinh 60 Hz chi chia deu cho 60/30/20
static int PctOfWidth(int w) {                                                      // do rong trong danh sach -> phan tram
    int best = 100, gap = 1 << 30;
    for (int i = 0; i < kPctCount; i++) { int g = abs((int)ModeFor(gScreenMode, kPct[i]).width - w); if (g < gap) { gap = g; best = kPct[i]; } }
    return best;
}
// Luu nhung muc vua doi. Tra ve YES neu co muc phai mo lai game moi thay.
static BOOL VidSave(const uint8_t *n, const uint8_t *was) {
    BOOL later = NO;
    NSMutableString *d = [NSMutableString string];
    for (size_t i = 0; i < kGfxCount; i++) {
        const GfxField *f = &kGfx[i];
        int v = GfxRead(n, f);
        if (v == GfxRead(was, f)) continue;
        if (f->size == 1) v = v ? 1 : 0; else v = MIN(MAX(v, 0), f->max);
        SetPref(@(f->key), f->size == 1 ? (v ? 1 : 2) : v + 1);
        [d appendFormat:@" %s=%d", f->name, v];
        if (f->off == 0x34) later = YES;
    }
    int w = *(const int *)(n + 0xc);
    if (w != *(const int *)(was + 0xc) && w > 0 && gScreenMode.width > 0) {
        int p = PctOfWidth(w);
        SetPref(@"gfx_scale", p); [d appendFormat:@" do phan giai=%d%%", p]; later = YES;
    }
    if (memcmp(n + 0x69, was + 0x69, 3)) {
        long f = FpsFrom(n[0x69], *(const uint16_t *)(n + 0x6a));
        SetPref(@"gfx_fps", f); [d appendFormat:@" FPS=%ld", f];
    }
    float g = *(const float *)(n + 0x2c);
    if (g != *(const float *)(was + 0x2c) && GammaOK(g)) { [[NSUserDefaults standardUserDefaults] setFloat:g forKey:@"gfx_gamma"]; [d appendFormat:@" Gamma=%.2f", g]; }
    [[NSUserDefaults standardUserDefaults] synchronize];
    LogLine(@"VIDEO: luu:%@", d.length ? d : @" khong doi gi");
    return later;
}
// Tra ve nhu dang chay nhung muc khong cho game doi ngay
static void VidHold(uint8_t *n, const uint8_t *s) {
    memcpy(n + 0x8, s + 0x8, 0x18);      // kieu cua so, do phan giai, tan so quet, man hinh
    n[0x20] = s[0x20]; n[0x28] = s[0x28];                                          // dong bo khung hinh: iOS luon bat
    memcpy(n + 0x34, s + 0x34, 4);       // texture
    memcpy(n + 0x69, s + 0x69, 5);       // khoa FPS: UpdateFpsCap lo
}
static void (*gMonGet)(void *, uint8_t *), (*gMonEnum)(uint8_t *);
static uint8_t *gVidPage = NULL;         // trang dang dung do
static BOOL gHzKept = NO;
static uint64_t gHz;
static unsigned ArrLen(const uint8_t *a) { return (unsigned)(*(const uint64_t *)(a + 0x10) >> 24) & 0xffffff; }     // mang cua engine: +8 con tro, +0x10 bit 24-47 = so phan tu
static void h_monGet(void *d, uint8_t *out) {
    uint8_t *o = gVidPage;
    if (!o || out != o + kMons || ArrLen(out) || !gMonEnum) { gMonGet(d, out); return; }
    gModeWant = YES; gMonEnum(out); gModeWant = NO;                                // engine liet ke thang vao mang cua trang, h_modes dua du cac muc %
    uint8_t *mon = ArrLen(out) ? *(uint8_t **)(out + 8) : NULL;
    if (!mon || !ArrLen(mon)) { gMonGet(d, out); return; }
    // Trang tim muc dang chay bang ca tan so quet: cau hinh tren iOS de 0/0, danh sach ghi 120/1. Khong khop thi no tu chon dong cuoi (100%).
    memcpy(&gHz, o + kOrig + 0x14, 8); gHzKept = YES;
    memcpy(o + kOrig + 0x14, *(uint8_t **)(mon + 8) + 0xc, 8);
}
static void h_vidBuild(uint8_t *o) {
    uint8_t *s = EngineSettings();
    if (!s) { gVidBuild(o); return; }
    uint8_t keep[3]; memcpy(keep, s + 0x69, 3);
    uint16_t cap = (uint16_t)gFpsWant;
    s[0x69] = 1; memcpy(s + 0x6a, &cap, 2);                                        // cho dong Frame Cap hien dung muc khoa dang dung
    gVidPage = o; gHzKept = NO;
    gVidBuild(o);
    gVidPage = NULL;
    if (gHzKept) memcpy(o + kOrig + 0x14, &gHz, 8);
    memcpy(s + 0x69, keep, 3);
    uint8_t *mon = *(uint8_t **)(o + kMons + 8);
    unsigned mons = ArrLen(o + kMons), modes = mon && mons ? ArrLen(mon) : 0;
    if (mon && mons) { int *top = (int *)(mon + 0x64); if (top[0] <= 0) { top[0] = 1920; top[1] = 1440; } }   // iOS bo trong o nay, lam game canh bao moi lan chon do phan giai
    int pick[2]; memcpy(pick, o + kDraft + 0xc, 8);
    memcpy(o + kDraft + 0xc, s + 0xc, 8);                                          // neu trang danh dau nham thi bam Accept cung khong luu do phan giai nguoi dung chua chon
    memcpy(gVidWas, o + kDraft, sizeof gVidWas);
    gVidOpen = YES;
    LogLine(@"VIDEO: mo trang, %u man hinh, %u do phan giai, dang chon %dx%d (dang chay %dx%d)", mons, modes, pick[0], pick[1], *(int *)(s + 0xc), *(int *)(s + 0x10));
}
static void h_vidCommit(uint8_t *o) {
    uint8_t *s = EngineSettings(), *n = o + kDraft;
    if (!s || !gVidOpen) { gVidCommit(o); return; }
    BOOL later = VidSave(n, gVidWas);
    memcpy(gVidWas, n, sizeof gVidWas);
    VidHold(n, s);
    gVidCommit(o);
    VidHold(n, gVidWas);                                                           // trang con mo thi van giu dung lua chon tren man hinh
    LogLine(@"VIDEO: game da ap dung");
    if (later && gToast) gToast(@"Đã lưu. Độ phân giải và texture sẽ đổi ở lần mở game sau.");
}

// ---------- an khung thoai ----------
static void (*gFlashDraw)(void *, void *, void *, void *);
static void (*gDlgShow)(uint8_t *), (*gDlgHide)(uint8_t *), *(*gDlgDtor[2])(uint8_t *);
static void *gDlgFlash = NULL;           // khung thoai dang mo
static double gDlgSeen = 0;              // lan cuoi game dinh ve no
static BOOL gDlgOff = NO;                // nguoi dung dang an

static void h_flashDraw(void *f, void *a, void *b, void *c) {                       // luong ve, moi khung giao dien moi khung hinh
    if (f && f == __atomic_load_n(&gDlgFlash, __ATOMIC_RELAXED)) {
        double now = CACurrentMediaTime();
        __atomic_store(&gDlgSeen, &now, __ATOMIC_RELAXED);
        if (__atomic_load_n(&gDlgOff, __ATOMIC_RELAXED)) return;
    }
    gFlashDraw(f, a, b, c);
}
static void h_dlgShow(uint8_t *o) {
    gDlgShow(o);
    void *f = *(void **)(o + 0x18);
    if (__atomic_exchange_n(&gDlgFlash, f, __ATOMIC_RELAXED) != f) __atomic_store_n(&gDlgOff, NO, __ATOMIC_RELAXED);
}
static void DlgForget(uint8_t *o) {
    void *f = *(void **)(o + 0x18);
    if (!f || !__atomic_compare_exchange_n(&gDlgFlash, &f, NULL, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    __atomic_store_n(&gDlgOff, NO, __ATOMIC_RELAXED);
}
static void h_dlgHide(uint8_t *o) { if (*(int *)(o + 0x18c) <= 1) DlgForget(o); gDlgHide(o); }
static void *h_dlgDtor1(uint8_t *o) { DlgForget(o); return gDlgDtor[0](o); }       // khung bi xoa: dia chi co the duoc cap lai cho khung khac
static void *h_dlgDtor0(uint8_t *o) { DlgForget(o); return gDlgDtor[1](o); }
static BOOL DlgOnScreen(void) {
    double t; __atomic_load(&gDlgSeen, &t, __ATOMIC_RELAXED);
    return __atomic_load_n(&gDlgFlash, __ATOMIC_RELAXED) && CACurrentMediaTime() - t < 0.4;
}

static void InstallVideo(void) {
    BOOL a = SlotSwap(kVA_FlashVt + 0x80, kVA_FlashCall4, 0xa9bb67fa, h_call4, (void **)&gCall4);
    BOOL b = SlotSwap(kVA_VidVt + 0x78, kVA_VidBuild, 0xd10443ff, h_vidBuild, (void **)&gVidBuild);
    BOOL c = SlotSwap(kVA_VidVt + 0x170, kVA_VidCommit, 0xd10443ff, h_vidCommit, (void **)&gVidCommit);
    BOOL d = a && b && c && SlotSwap(kVA_OptVt + 0x78, kVA_OptBuild, 0xd10783ff, h_optBuild, (void **)&gOptBuild);   // cuoi cung: thieu phan nao thi khong hien nut
    BOOL e = d && CodeAt(kVA_ModesBegin) == 0x6db923e9 && SlotSwap(kVA_MonVt + 0x40, kVA_MonGet, 0xa9ba6ffc, h_monGet, (void **)&gMonGet);
    if (e) gMonEnum = (void (*)(uint8_t *))(kVA_ModesBegin + gSlide);
    LogLine(@"VIDEO: trang do hoa trong game=%d (%d%d%d), danh sach do phan giai=%d", d, a, b, c, e);
}
static BOOL InstallDialogHide(void) {
    BOOL a = SlotSwap(kVA_FlashVt + 0xe8, kVA_FlashDraw, 0xd10183ff, h_flashDraw, (void **)&gFlashDraw);
    BOOL b = a && SlotSwap(kVA_DlgVt + 0x58, kVA_DlgHide, 0xa9be4ff4, h_dlgHide, (void **)&gDlgHide);
    b = b && SlotSwap(kVA_DlgVt + 0x10, kVA_DlgDtor1, 0xa9be4ff4, h_dlgDtor1, (void **)&gDlgDtor[0])
          && SlotSwap(kVA_DlgVt + 0x18, kVA_DlgDtor0, 0xa9be4ff4, h_dlgDtor0, (void **)&gDlgDtor[1]);
    BOOL c = b && SlotSwap(kVA_DlgVt + 0x50, kVA_DlgShow, 0xd10143ff, h_dlgShow, (void **)&gDlgShow);
    LogLine(@"KHUNGTHOAI: nut an khung thoai=%d (%d%d)", c, a, b);
    return c;
}
