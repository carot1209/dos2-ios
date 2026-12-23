// Chay tren macOS: trang Video trong game va nut an khung thoai. Dung mot vung nho gia lam file chay cua game, dat dung dia chi va gia tri nhu ban 3.6.72.
#import <Foundation/Foundation.h>
#include <sys/mman.h>
#include <wchar.h>
static void LogLine(NSString *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    NSString *s = [[NSString alloc] initWithFormat:fmt arguments:ap];
    va_end(ap);
    printf("  log: %s\n", s.UTF8String);
}
#include "DOS2Video.h"
static int gBad = 0;
#define CHECK(c, ...) do { BOOL ok_ = (c); printf("%s ", ok_ ? "DAT " : "HONG"); printf(__VA_ARGS__); puts(""); if (!ok_) gBad++; } while (0)
#define UD [NSUserDefaults standardUserDefaults]
static uint8_t *At(uint64_t va) { return (uint8_t *)(va + gSlide); }

// ---- ham gia cua game ----
static double ids[16]; static int nIds; static wchar_t names[16][32]; static uint8_t ons[16];
static void *fCall4(void *f, uint32_t idx, const FlashArg *a, const FlashArg *b, const FlashArg *c, const FlashArg *d) {
    (void)f; if (idx != 1) return NULL;
    ids[nIds] = a->d; ons[nIds] = d->b;
    BOOL out = ((const int8_t *)&b->w)[15] < 0;                                   // doc chuoi dung cach cua game
    wcsncpy(names[nIds], out ? b->w.p : (const wchar_t *)&b->w, 31);
    if (c->type != 6) ids[nIds] = -1;
    nIds++; return NULL;
}
static void AddBtn(void *f, double id, const wchar_t *n) {
    FlashArg a = {.type = 4, .d = id}, b = {.type = 6}, c = {.type = 6}, d = {.type = 3, .b = 1};
    b.w = (GameWStr){n, (uint32_t)wcslen(n), 16 | 0x80000000u};
    h_call4(f, 1, &a, &b, &c, &d);
}
static void fOptBuild(void *o) { void *f = *(void **)((uint8_t *)o + 0x18); AddBtn(f, 2, L"Audio"); AddBtn(f, 3, L"Controls"); AddBtn(f, 6, L"Back"); AddBtn(f, 2, L"Khac"); }
static uint8_t *S;                                                                 // cau hinh cua engine
static int seenCap; static uint8_t applied[0x70];
// Lop man hinh va trang Video cua game, chep dung cach lam viec that: danh sach chi liet ke mot lan luc khoi dong; trang chon dong cuoi neu khong dong nao khop ca do phan giai lan tan so.
typedef struct { int mon, w, h, num, den; } Mode;
static uint8_t cache[0x18], cacheMon[0x78]; static Mode cacheMode = {0, 1440, 664, 120, 1};
static int nEnum, nGet; static BOOL enumFails;
static void ArrSet(uint8_t *a, void *p, unsigned n) { *(void **)(a + 8) = p; *(uint64_t *)(a + 0x10) = (uint64_t)n << 24 | n; }
static void fMonEnum(uint8_t *out) {
    static uint8_t mon[0x78]; static Mode m[8]; nEnum++;
    if (enumFails) return;
    NSArray *l = gModeWant ? VideoModes(gScreenMode) : nil;
    unsigned n = l ? (unsigned)l.count : 1;
    for (unsigned i = 0; i < n; i++) m[i] = l ? (Mode){0, (int)[l[i] size].width, (int)[l[i] size].height, 120, 1} : cacheMode;
    memset(mon, 0, sizeof mon); ArrSet(mon, m, n); ArrSet(out, mon, 1);
}
static void fMonGet(void *d, uint8_t *out) { (void)d; nGet++; memcpy(out + 8, cache + 8, 16); }
static int row, rows; static uint8_t *monObj[8];
static void fVidBuild(uint8_t *o) {
    seenCap = S[0x69] ? *(uint16_t *)(S + 0x6a) : 0;
    memcpy(o + kDraft + 8, S + 8, 0x68); memcpy(o + kOrig + 8, S + 8, 0x68);
    ArrSet(o + kMons, NULL, 0);
    (*(void (**)(void *, uint8_t *))At(kVA_MonVt + 0x40))(monObj, o + kMons);
    uint8_t *mon = *(uint8_t **)(o + kMons + 8); const Mode *m = *(Mode **)(mon + 8);
    rows = (int)ArrLen(mon); row = rows - 1;
    for (int i = 0; i < rows; i++) if (!memcmp(&m[i].w, o + kOrig + 0xc, 16)) row = i;
    memcpy(o + kDraft + 0xc, &m[row].w, 16);
}
static BOOL display;                                                               // game co di vao duong doi man hinh khong
static void fVidCommit(uint8_t *o) { display = memcmp(o + kDraft + 8, S + 8, 0x18) || o[kDraft + 0x20] != S[0x20] || o[kDraft + 0x28] != S[0x28]; memcpy(applied, o + kDraft, 0x70); memcpy(S + 8, o + kDraft + 8, 0x68); }
static NSString *toast; static void fToast(NSString *s) { toast = s; }
static int drawn, shows, hides;
static void fDraw(void *f, void *a, void *b, void *c) { (void)f; (void)a; (void)b; (void)c; drawn++; }
static void fShow(uint8_t *o) { shows++; (*(int *)(o + 0x18c))++; }
static void fHide(uint8_t *o) { hides++; (*(int *)(o + 0x18c))--; }
static void *fDtor(uint8_t *o) { return o; }

static void Put(uint64_t slot, uint64_t fn, uint32_t code) { *(uint64_t *)At(slot) = fn + gSlide; *(uint32_t *)At(fn) = code; }

int main(void) { @autoreleasepool {
    NSArray *keys = @[@"gfx_scale", @"gfx_texture", @"gfx_ssao", @"gfx_bloom", @"gfx_fps", @"gfx_gamma", @"gfx_aa", @"gfx_preset", @"gfx_shadowq"];
    for (NSString *k in keys) [UD removeObjectForKey:k];
    void *m = mmap(NULL, 0x2000000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    gSlide = (intptr_t)m - 0x100000000L;
    Put(kVA_FlashVt + 0x80, kVA_FlashCall4, 0xa9bb67fa); Put(kVA_FlashVt + 0xe8, kVA_FlashDraw, 0xd10183ff);
    Put(kVA_OptVt + 0x78, kVA_OptBuild, 0xd10783ff); Put(kVA_VidVt + 0x78, kVA_VidBuild, 0xd10443ff); Put(kVA_VidVt + 0x170, kVA_VidCommit, 0xd10443ff);
    Put(kVA_MonVt + 0x40, kVA_MonGet, 0xa9ba6ffc); *(uint32_t *)At(kVA_ModesBegin) = 0x6db923e9; ArrSet(cacheMon, &cacheMode, 1); ArrSet(cache, cacheMon, 1);
    Put(kVA_DlgVt + 0x50, kVA_DlgShow, 0xd10143ff); Put(kVA_DlgVt + 0x58, kVA_DlgHide, 0xa9be4ff4); Put(kVA_DlgVt + 0x10, kVA_DlgDtor1, 0xa9be4ff4); Put(kVA_DlgVt + 0x18, kVA_DlgDtor0, 0xa9be4ff4);

    InstallVideo(); CHECK(!gOptBuild && *(uint64_t *)At(kVA_OptVt + 0x78) == kVA_OptBuild + gSlide, "file chay la (engine khong nhan ra): khong dung vao gi");
    gEngineOK = YES;
    *(uint32_t *)At(kVA_VidCommit) = 0; InstallVideo();
    CHECK(!gOptBuild && *(uint64_t *)At(kVA_OptVt + 0x78) == kVA_OptBuild + gSlide, "thieu mot ham: khong hien nut Video");
    *(uint32_t *)At(kVA_VidCommit) = 0xd10443ff; Put(kVA_FlashVt + 0x80, kVA_FlashCall4, 0xa9bb67fa); Put(kVA_VidVt + 0x78, kVA_VidBuild, 0xd10443ff);
    InstallVideo(); CHECK(*(void **)At(kVA_OptVt + 0x78) == (void *)h_optBuild && *(void **)At(kVA_VidVt + 0x170) == (void *)h_vidCommit, "gan du bon ham");
    CHECK(*(void **)At(kVA_MonVt + 0x40) == (void *)h_monGet && (uint8_t *)gMonEnum == At(kVA_ModesBegin), "gan ham danh sach do phan giai");
    CHECK(InstallDialogHide() && *(void **)At(kVA_DlgVt + 0x50) == (void *)h_dlgShow, "gan nut an khung thoai");
    gCall4 = fCall4; gOptBuild = fOptBuild; gVidBuild = fVidBuild; gVidCommit = fVidCommit; gToast = fToast; gMonGet = fMonGet; gMonEnum = fMonEnum;
    gFlashDraw = fDraw; gDlgShow = fShow; gDlgHide = fHide; gDlgDtor[0] = gDlgDtor[1] = fDtor;

    // ---- nut Video ----
    static uint8_t opt[0x300]; int flash, other; *(void **)(opt + 0x18) = &flash; *(int *)(opt + 0xf0) = 0x57;
    h_optBuild(opt);
    CHECK(nIds == 5 && ids[0] == 1 && !wcscmp(names[0], L"Video") && ons[0] == 1, "nut Video (so 1) dung dau, bam duoc");
    CHECK(ids[1] == 2 && !wcscmp(names[1], L"Audio") && ids[2] == 3 && ids[3] == 6 && ids[4] == 2, "cac nut cu con nguyen, khong them hai lan");
    nIds = 0; *(int *)(opt + 0xf0) = 0x56; h_optBuild(opt); CHECK(nIds == 4 && ids[0] == 2, "menu kieu cam ung khong doi");
    nIds = 0; AddBtn(&other, 2, L"x"); CHECK(nIds == 1, "ngoai luc dung menu thi khong chen gi");

    // ---- trang Video ----
    static uint8_t st[0x200], v[0x300]; S = st; *(uint8_t **)At(kVA_Settings) = st;
    CGSize scr = CGSizeMake(1242, 2688);
    NSArray *ms = VideoModes(scr); CHECK(ms.count == 7 && [ms.lastObject size].width == 1920 && [ms[5] size].width == 1440 && [ms[5] size].height == 664, "danh sach 7 muc, 75%% = 1440x664");
    int up = 1; for (int i = 1; i < 7; i++) up &= [ms[i] size].width > [ms[i - 1] size].width; CHECK(up, "danh sach tang dan");
    BOOL back = YES; for (int i = 0; i < kPctCount; i++) back &= PctOfWidth((int)[ms[i] size].width) == kPct[i]; CHECK(back, "tu do rong suy nguoc dung phan tram");
    *(int *)(st + 0xc) = 1440; *(int *)(st + 0x10) = 664; *(int *)(st + 0x14) = 0; *(int *)(st + 0x18) = 0; st[0x20] = 1; st[0x69] = 1; *(uint16_t *)(st + 0x6a) = 60; *(uint16_t *)(st + kCapPlay) = 30;
    *(int *)(st + 0x34) = 1; st[0x65] = 1; st[0x60] = 0; *(int *)(st + 0x5c) = 2; *(float *)(st + 0x2c) = 1; *(int *)(st + 0x50) = 2;
    gScreenMode = scr; gFpsWant = 30; h_vidBuild(v);
    uint8_t *mon = *(uint8_t **)(v + kMons + 8);
    CHECK(seenCap == 30 && !gModeWant && !gVidPage && *(uint16_t *)(st + 0x6a) == 60, "trang hien khoa 30 FPS, xong thi tra cau hinh ve nhu cu");
    CHECK(rows == 7 && row == 5 && nEnum == 1 && nGet == 0, "trang co du 7 do phan giai, danh dau dung muc 75%% dang chay (rows=%d row=%d)", rows, row);
    CHECK(*(uint64_t *)(v + kOrig + 0x14) == 0 && *(int *)(v + kDraft + 0xc) == 1440 && *(int *)(v + kDraft + 0x10) == 664, "ban sao cau hinh tra ve nhu cu, ban nhap dung 1440x664");
    CHECK(*(int *)(mon + 0x64) == 1920 && *(int *)(mon + 0x68) == 1440, "khong bi canh bao khi chon do phan giai");
    h_vidCommit(v); int none = 1; for (NSString *k in keys) none &= [UD objectForKey:k] == nil; CHECK(none && !toast && !display, "bam Accept ma khong doi gi: khong ghi gi, khong bao gi");
    static uint8_t arr[0x18]; h_monGet(monObj, arr); CHECK(nGet == 1 && nEnum == 1 && ArrLen(*(uint8_t **)(arr + 8)) == 1, "ngoai trang Video: game van nhan danh sach cua no");
    enumFails = YES; h_vidBuild(v); CHECK(nGet == 2 && rows == 1, "liet ke hong: quay ve danh sach san co");
    enumFails = NO; *(int *)(st + 0xc) = 1000; *(int *)(st + 0x10) = 462; h_vidBuild(v);
    CHECK(row == 6 && *(int *)(v + kDraft + 0xc) == 1000 && *(int *)(v + kDraft + 0x10) == 462, "dang chay muc khong co trong danh sach: trang danh dau dong cuoi nhung ban nhap van giu muc dang chay");
    h_vidCommit(v); none = 1; for (NSString *k in keys) none &= [UD objectForKey:k] == nil; CHECK(none && !toast && !display, "bam Accept khi do cung khong tu luu 100%%");
    *(int *)(st + 0xc) = 1440; *(int *)(st + 0x10) = 664; h_vidBuild(v); mon = *(uint8_t **)(v + kMons + 8); CHECK(row == 5, "mo lai trang: danh dau dung muc dang chay");
    // doi: bloom bat, SSAO tat, AA 1, bong do 1, texture 0, 100%, khoa 60, gamma, tat dong bo khung hinh
    uint8_t *n = v + kDraft; n[0x60] = 1; n[0x65] = 0; *(int *)(n + 0x5c) = 1; *(int *)(n + 0x50) = 1; *(int *)(n + 0x34) = 0; *(int *)(n + 0xc) = 1920; *(int *)(n + 0x10) = 888; *(uint16_t *)(n + 0x6a) = 120; *(float *)(n + 0x2c) = 1.4f; n[0x20] = 0; n[0x8] = 1;
    h_vidCommit(v);
    CHECK([UD integerForKey:@"gfx_bloom"] == 1 && [UD integerForKey:@"gfx_ssao"] == 2 && [UD integerForKey:@"gfx_aa"] == 2 && [UD integerForKey:@"gfx_shadowq"] == 2 && [UD integerForKey:@"gfx_texture"] == 1, "luu hieu ung va muc chat luong dung kieu cua app Cai dat");
    CHECK([UD integerForKey:@"gfx_scale"] == 100 && [UD integerForKey:@"gfx_fps"] == 60 && fabsf([UD floatForKey:@"gfx_gamma"] - 1.4f) < 0.001f, "luu do phan giai, FPS, gamma");
    CHECK(!display && *(int *)(st + 0xc) == 1440 && *(int *)(st + 0x34) == 1 && st[0x20] == 1 && *(uint16_t *)(st + kCapPlay) == 30, "do phan giai, texture, dong bo khung hinh giu nguyen luc dang choi");
    CHECK(st[0x60] == 1 && st[0x65] == 0 && *(int *)(st + 0x5c) == 1, "hieu ung va khu rang cua doi ngay");
    CHECK(toast.length > 0 && *(int *)(n + 0xc) == 1920 && *(int *)(n + 0x34) == 0, "co bao phai mo lai game; tren trang van la lua chon moi");
    [UD setInteger:1 forKey:@"gfx_bloom"]; memset(st + 0x20, 0, 0x4a); WriteGfx(st, 4000);
    CHECK(st[0x60] == 1 && st[0x65] == 0 && *(int *)(st + 0x34) == 0 && *(int *)(st + 0x5c) == 1 && fabsf(*(float *)(st + 0x2c) - 1.4f) < 0.001f, "lan mo sau game nhan dung cac muc da luu");
    CHECK(FpsFrom(YES, 30) == 30 && FpsFrom(YES, 20) == 20 && FpsFrom(YES, 10) == 20 && FpsFrom(NO, 30) == 60 && FpsFrom(YES, 40) == 30, "doi khoa FPS ve 60/30/20");

    // ---- khung thoai ----
    static uint8_t d[0x200]; int fd; *(void **)(d + 0x18) = &fd;
    h_flashDraw(&other, 0, 0, 0); CHECK(drawn == 1 && !DlgOnScreen(), "chua co thoai: ve binh thuong, khong hien nut");
    h_dlgShow(d); CHECK(!DlgOnScreen(), "moi mo, chua ve: chua hien nut");
    h_flashDraw(&fd, 0, 0, 0); CHECK(drawn == 2 && DlgOnScreen(), "dang thoai: khung duoc ve, hien nut");
    gDlgOff = YES; h_flashDraw(&fd, 0, 0, 0); h_flashDraw(&other, 0, 0, 0); CHECK(drawn == 3 && DlgOnScreen(), "bam an: chi khung thoai bien mat, nut van con de bam lai");
    gDlgOff = NO; h_flashDraw(&fd, 0, 0, 0); CHECK(drawn == 4, "bam lai: khung hien lai");
    gDlgOff = YES; h_dlgShow(d); h_dlgHide(d); CHECK(gDlgOff && DlgOnScreen(), "thoai mo long nhau: dong lop trong van con an");
    h_dlgHide(d); CHECK(!gDlgOff && !DlgOnScreen(), "het thoai: tu tro ve hien");
    h_dlgShow(d); h_flashDraw(&fd, 0, 0, 0); usleep(500000); CHECK(!DlgOnScreen(), "khung khong con duoc ve (mo menu khac): nut an di");
    gDlgOff = YES; h_dlgDtor0(d); h_flashDraw(&fd, 0, 0, 0); CHECK(!gDlgOff && drawn == 6 && !DlgOnScreen(), "khung bi xoa: khung khac dung lai dia chi do khong bi an nham");
    CHECK(shows == 3 && hides == 2, "game van nhan du lenh mo va dong");
    for (NSString *k in keys) [UD removeObjectForKey:k];
    puts(gBad ? "CO LOI" : "TAT CA DAT"); return gBad != 0;
} }
