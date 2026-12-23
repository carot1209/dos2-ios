#pragma once
// v3.11: noi thang vao cau hinh do hoa cua engine (chi dung cho ban 3.6.72, build 4530).
//
// Vi sao can file nay: ham nap cau hinh cua engine (0x1004cf95c) doc graphicSettings.lsx xong roi
// GHI DE: do phan giai (theo UIScreenMode), FrameCapFPS va 9 muc chat luong (theo bac RAM).
// Vi vay sua file .lsx nhu v3.8 - v3.10 khong co tac dung voi cac muc do.
//
// Cach lam:
//  - tools/va_ipa.py doi 11 lenh ghi de thanh NOP trong file chay cua game.
//  - Ngay truoc cho ghi de, engine goi -[NSProcessInfo physicalMemory]; ta hook ham do de ghi gia tri nguoi dung chon.
//  - Do phan giai: hook -[UIScreenMode size] khi engine hoi (ve, giao dien va cam ung deu tinh theo so nay).
//  - Khoa FPS: engine doc lai o nho kCapPlay moi khung hinh, nen ghi thang vao do; khong ngu trong nextDrawable nua.
#import <Foundation/Foundation.h>
#import <CoreGraphics/CGGeometry.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>

static void LogLine(NSString *fmt, ...) NS_FORMAT_FUNCTION(1, 2);

// Dia chi trong file chay 3.6.72 (chua cong slide)
#define kVA_Load        0x1004cf95cULL   // dau ham nap cau hinh do hoa
#define kVA_CallRam     0x1004cf9e4ULL   // bl lay_so_MB_RAM (ngay truoc doan ghi de)
#define kVA_StoreSSAO   0x1004cfa78ULL   // mot trong cac lenh bi doi thanh NOP
#define kVA_RetRam      0x1008f0720ULL   // dia chi tro ve sau [NSProcessInfo physicalMemory]
#define kVA_ModesBegin  0x1008f00bcULL   // ham liet ke UIScreenMode
#define kVA_ModesEnd    0x1008f06ecULL
#define kVA_Settings    0x101ec59b0ULL   // con tro toi struct cau hinh do hoa
#define kVA_InputCfg    0x101ec58a8ULL   // con tro toi cau hinh; +0x50 int = vung chet can, thang 32767 (0x100b88f3c)
#define kVA_CamVt       0x101e4de60ULL   // vtable camera luc choi (__DATA,__const, ghi duoc); o +0x30 = cap nhat moi khung
#define kVA_CamUpdate   0x10174164cULL   // ham do; cam +0x420 float = toc do xoay toi da (do/giay, goc 90), chi doc o 0x10174227c
#define kVA_InputMode   0x101ecf458ULL   // int: che do nhap dang dung (0 chuot/phim, 1 tay cam, 2 cam ung); byte +4: con cho tu doi che do (0x100c002e4)
#define kCapPlay        0x6c             // uint16: muc khoa FPS khi choi

static intptr_t gSlide = 0;
static BOOL gEngineOK = NO, gPatched = NO;
static int gFpsWant = 30, gCapNow = 0;
static BOOL gThermalCap = YES;
static IMP orig_physmem, orig_modesize, orig_modes;

static uint32_t CodeAt(uint64_t va) { return *(const uint32_t *)(va + gSlide); }
static uint8_t *EngineSettings(void) { return gEngineOK ? *(uint8_t *volatile *)(kVA_Settings + gSlide) : NULL; }

static void DetectEngine(void) {
    const struct mach_header *mh = _dyld_get_image_header(0);
    if (!mh || mh->filetype != MH_EXECUTE) { LogLine(@"ENGINE: image 0 khong phai file chay, bo qua phan do hoa"); return; }
    NSDictionary *info = [NSBundle mainBundle].infoDictionary;
    if (![info[@"CFBundleShortVersionString"] isEqual:@"3.6.72"] || ![info[@"CFBundleVersion"] isEqual:@"4530"]) {
        LogLine(@"ENGINE: khong phai ban 3.6.72 (4530), bo qua phan do hoa"); return;
    }
    gSlide = _dyld_get_image_vmaddr_slide(0);
    gEngineOK = CodeAt(kVA_Load) == 0xd100c3ff && CodeAt(kVA_CallRam) == 0x94108345;
    gPatched = gEngineOK && CodeAt(kVA_StoreSSAO) == 0xd503201f;
    LogLine(@"ENGINE: nhan dien=%d, da va ghi de=%d", gEngineOK, gPatched);
    if (gEngineOK && !gPatched) LogLine(@"CANH BAO: file chay chua duoc va bang va_ipa.py -> cac muc chat luong se bi engine ghi de");
}

// ---------- Cac muc do hoa ----------
// Trong Cai dat: 0 = mac dinh, cong tac 1 = bat / 2 = tat, muc n>0 = gia tri n-1.
// preset: gia tri khi bat "Cau hinh iPhone 11 Pro Max" (-1 = giu mac dinh). Muc nguoi dung chon rieng luon thang preset.
typedef struct { const char *key, *name; int off, size, max; int def[3]; int preset; } GfxField;   // def: RAM <3801 MB, 3801-6000, >=6001
static const GfxField kGfx[] = {
    {"gfx_shadows",      "ShadowsEnabled",           0x4d, 1, 1, {1, 1, 1}, -1},
    {"gfx_pointshadows", "PointLightShadowsEnabled", 0x4e, 1, 1, {1, 1, 1},  0},
    {"gfx_ssao",         "SSAOEnabled",              0x65, 1, 1, {1, 1, 1},  0},
    {"gfx_dof",          "DOFEnabled",               0x61, 1, 1, {1, 1, 1},  0},
    {"gfx_bloom",        "BloomEnabled",             0x60, 1, 1, {1, 1, 1}, -1},
    {"gfx_godrays",      "GodRaysEnabled",           0x62, 1, 1, {1, 1, 1},  0},
    {"gfx_lensflare",    "LensFlareEnabled",         0x63, 1, 1, {1, 1, 1}, -1},
    {"gfx_motionblur",   "MotionBlurEnabled",        0x64, 1, 1, {1, 1, 1},  0},
    {"gfx_cloth",        "ClothGPUAcceleration",     0x29, 1, 1, {1, 1, 1}, -1},
    // Voi 3 muc sau, so cang LON thi hinh cang xau va cang nhe may
    {"gfx_shadowq",      "ShadowQuality",            0x50, 4, 2, {2, 1, 1},  2},
    {"gfx_texture",      "TextureDetail",            0x34, 4, 3, {3, 1, 0}, -1},
    {"gfx_lighting",     "LightingDetail",           0x48, 4, 2, {2, 0, 0},  2},
    {"gfx_model",        "ModelDetail",              0x40, 4, 2, {1, 1, 1}, -1},
    {"gfx_aa",           "AntiAliasing",             0x5c, 4, 2, {2, 2, 2}, -1},
    {"gfx_filter",       "TextureFiltering",         0x38, 4, 6, {5, 5, 5}, -1},
};
#define kGfxCount (sizeof(kGfx) / sizeof(kGfx[0]))
#define kPresetScale 60

static int GfxValue(const GfxField *f, NSUserDefaults *ud, BOOL preset, int tier) {
    long v = [ud integerForKey:@(f->key)];
    if (f->size == 1) { if (v == 1) return 1; if (v == 2) return 0; }
    else if (v > 0) return (int)MIN(v - 1, (long)f->max);
    return (preset && f->preset >= 0) ? f->preset : f->def[tier];
}
static int GfxRead(const uint8_t *s, const GfxField *f) { return f->size == 1 ? s[f->off] : *(const int32_t *)(s + f->off); }

static BOOL GammaOK(float g) { return g > 0.2f && g < 5; }
static void WriteGfx(uint8_t *s, unsigned long long ramMB) {
    NSUserDefaults *ud = [NSUserDefaults standardUserDefaults];
    BOOL preset = [ud boolForKey:@"gfx_preset"];
    int tier = ramMB >= 6001 ? 2 : (ramMB >= 3801 ? 1 : 0);
    NSMutableString *d = [NSMutableString string];
    for (size_t i = 0; i < kGfxCount; i++) {
        int v = GfxValue(&kGfx[i], ud, preset, tier);
        if (kGfx[i].size == 1) s[kGfx[i].off] = (uint8_t)v; else *(int32_t *)(s + kGfx[i].off) = v;
        [d appendFormat:@" %s=%d", kGfx[i].name, v];
    }
    float g = [ud floatForKey:@"gfx_gamma"];                         // v3.22: chi co khi nguoi dung keo Gamma trong trang Video
    if (GammaOK(g)) { *(float *)(s + 0x2c) = g; [d appendFormat:@" Gamma=%.2f", g]; }
    LogLine(@"GFX: RAM %llu MB, preset=%d, da ghi:%@", ramMB, preset, d);
}
// Doc lai sau khi game chay de biet engine co giu gia tri khong
static void LogGfxReadback(void) {
    uint8_t *s = EngineSettings();
    if (!s) return;
    NSMutableString *d = [NSMutableString string];
    for (size_t i = 0; i < kGfxCount; i++) [d appendFormat:@" %s=%d", kGfx[i].name, GfxRead(s, &kGfx[i])];
    LogLine(@"GFX doc lai: %dx%d khoaFPS=%u%@", *(int32_t *)(s + 0xc), *(int32_t *)(s + 0x10), *(uint16_t *)(s + kCapPlay), d);
}

static unsigned long long h_physmem(id self, SEL _cmd) {
    uint64_t ret = (uint64_t)__builtin_return_address(0) - (uint64_t)gSlide;
    unsigned long long r = ((unsigned long long (*)(id, SEL))orig_physmem)(self, _cmd);
    if (ret == kVA_RetRam) {
        uint8_t *s = EngineSettings();
        if (s) WriteGfx(s, r / 1000000ULL);
    }
    return r;
}

// ---------- Do phan giai ----------
static int ResPercent(void) {
    NSUserDefaults *ud = [NSUserDefaults standardUserDefaults];
    long p = [ud integerForKey:@"gfx_scale"];
    if (p <= 0) p = [ud boolForKey:@"gfx_preset"] ? kPresetScale : 100;
    return (int)MAX(33L, MIN(100L, p));
}
static CGSize ModeFor(CGSize z, int pct) {                           // luon tra ve chieu dai truoc
    double lo = MAX(z.width, z.height), sh = MIN(z.width, z.height);
    if (lo <= 0 || sh <= 0) return z;
    double base = MIN(lo, 1920.0);
    if (pct >= 100) return CGSizeMake(base, ceil(base * sh / lo));   // giong engine tu ep ve 1920 chieu ngang
    long W = (long)(base * pct / 100.0) & ~1L, H = (long)(W * sh / lo + 0.5) & ~1L;
    return CGSizeMake(W, H);
}
static CGSize h_modesize(id self, SEL _cmd) {
    uint64_t ret = (uint64_t)__builtin_return_address(0) - (uint64_t)gSlide;
    CGSize z = ((CGSize (*)(id, SEL))orig_modesize)(self, _cmd);
    if (ret < kVA_ModesBegin || ret >= kVA_ModesEnd) return z;       // chi doi khi engine hoi, UIKit van nhan so that
    int pct = ResPercent();
    if (pct >= 100 || z.width <= 0 || z.height <= 0) return z;
    CGSize m = ModeFor(z, pct);
    static dispatch_once_t once;
    dispatch_once(&once, ^{ LogLine(@"GFX: do phan giai %d%% -> %.0fx%.0f (man hinh %.0fx%.0f)", pct, m.width, m.height, z.width, z.height); });
    return z.width >= z.height ? m : CGSizeMake(m.height, m.width);
}
// v3.22: trang Video trong game hoi danh sach do phan giai -> dua dung cac muc % nhu trong app Cai dat
static const int kPct[] = {33, 40, 50, 60, 67, 75, 100};
#define kPctCount ((int)(sizeof(kPct) / sizeof(kPct[0])))
static volatile BOOL gModeWant = NO;                                 // chi bat luc game dang dung trang do
static CGSize gScreenMode;                                           // co that cua man hinh, diem anh
@interface D2Mode : NSObject { @public CGSize z; }
- (CGSize)size;
@end
@implementation D2Mode
- (CGSize)size { return z; }
@end
static NSArray *VideoModes(CGSize screen) {
    static NSArray *list;                                            // giu mai: game duyet ma khong giu ho
    gScreenMode = screen;
    if (list) return list;
    NSMutableArray *a = [NSMutableArray array];
    for (int i = 0; i < kPctCount; i++) { D2Mode *m = [D2Mode new]; m->z = ModeFor(screen, kPct[i]); [a addObject:m]; }
    return list = [a copy];
}
static NSArray *h_modes(id self, SEL _cmd) {
    uint64_t ret = (uint64_t)__builtin_return_address(0) - (uint64_t)gSlide;
    NSArray *a = ((NSArray *(*)(id, SEL))orig_modes)(self, _cmd);
    if (!gModeWant || ret < kVA_ModesBegin || ret >= kVA_ModesEnd) return a;
    CGSize top = CGSizeZero;
    for (id m in a) { CGSize z = ((CGSize (*)(id, SEL))orig_modesize)(m, @selector(size)); if (z.width * z.height > top.width * top.height) top = z; }
    return top.width > 0 ? VideoModes(top) : a;
}

// ---------- Khoa FPS theo cau hinh va nhiet do ----------
static const char *ThermalName(NSProcessInfoThermalState t) {
    switch (t) {
        case NSProcessInfoThermalStateNominal:  return "Mat";
        case NSProcessInfoThermalStateFair:     return "Am";
        case NSProcessInfoThermalStateSerious:  return "Nong";
        case NSProcessInfoThermalStateCritical: return "Rat nong";
    }
    return "?";
}
static void ReadFpsConfig(void) {
    NSUserDefaults *ud = [NSUserDefaults standardUserDefaults];
    long f = [ud integerForKey:@"gfx_fps"];
    // Man hinh 60 Hz chi chia deu cho 60/30/20. Gia tri 24/25 con luu tu ban cu -> 20.
    gFpsWant = f <= 0 ? 30 : (f >= 60 ? 60 : (f >= 30 ? 30 : 20));
    gThermalCap = [ud boolForKey:@"gfx_thermal_cap"];
}
// Goi moi giay. Nong -> 20 FPS ngay; chi tang lai khi may da nguoi lien tuc 60 giay (tranh nhay qua lai).
static void UpdateFpsCap(NSProcessInfoThermalState t) {
    static int coolSec = 60;
    if (t >= NSProcessInfoThermalStateSerious) coolSec = 0; else if (coolSec < 60) coolSec++;
    int cap = (gThermalCap && coolSec < 60) ? MIN(gFpsWant, 20) : gFpsWant;
    uint8_t *s = EngineSettings();
    if (!s) return;
    uint16_t *p = (uint16_t *)(s + kCapPlay);
    if (*p == 0) return;                                             // engine chua nap cau hinh
    if (*p != cap) *p = (uint16_t)cap;
    if (cap != gCapNow) { gCapNow = cap; LogLine(@"FPS: khoa %d (chon %d, nhiet=%s)", cap, gFpsWant, ThermalName(t)); }
}

static void InstallEngineHooks(void) {
    DetectEngine();
    ReadFpsConfig();
    [[NSNotificationCenter defaultCenter] addObserverForName:NSUserDefaultsDidChangeNotification object:nil queue:nil
                                                  usingBlock:^(NSNotification *n) { (void)n; ReadFpsConfig(); }];
    if (!gEngineOK) return;
    // Lay lop that cua doi tuong: tren iOS moi processInfo co the la lop con
    Method m = class_getInstanceMethod(object_getClass([NSProcessInfo processInfo]), @selector(physicalMemory));
    if (m) orig_physmem = method_setImplementation(m, (IMP)h_physmem); else LogLine(@"ENGINE: khong thay physicalMemory");
    Class sm = objc_getClass("UIScreenMode");
    m = sm ? class_getInstanceMethod(sm, @selector(size)) : NULL;
    if (m) orig_modesize = method_setImplementation(m, (IMP)h_modesize); else LogLine(@"ENGINE: khong thay UIScreenMode size");
    Class sc = objc_getClass("UIScreen");
    Method ms = sc && m ? class_getInstanceMethod(sc, sel_registerName("availableModes")) : NULL;
    if (ms) orig_modes = method_setImplementation(ms, (IMP)h_modes);
}
