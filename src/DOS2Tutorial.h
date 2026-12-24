#pragma once
// Sua loi vang co san trong game goc o hop huong dan (tutorial). Bao cao vang 24/12/2026 09:47, SIGSEGV tren GameThread tai 0x1019c91b8.
//
// Doi tuong giu mang thong diep o +0x158 (moi phan tu 0x50 byte; +0x160: bit 0-22 suc chua, bit 24-47 so luong) va mot con tro
// "thong diep dang hien" o +0x180 tro thang vao phan tu 0. Khi mang day hoac co lai, 0x1018bd480 xin khoi moi va free khoi cu,
// nhung khong noi nao doi +0x180 theo. Lan ve lai sau do (swf goi "setAnchor") doc vao khoi da tra -> vang.
// Cach sua: ngay truoc hai ham doc con tro nay, neu no khong con tro vao dau mang thi chinh lai cho dung.
// Con tro con dung thi khong lam gi, nen day la sua loi thuan tuy va khong di qua cong tac "Chay nhu v3.23".
#include <stdint.h>

#define kVA_TutVt      0x101e584c0ULL
#define kVA_TutPlayer  0x1018b6898ULL   // +0x78: doi nguoi choi / ngon ngu, goi 0x1018b6de4
#define kVA_TutTick    0x1018b6ebcULL   // +0x88: cap nhat moi khung (doi tuong, giay da qua)

static void *(*gTutPlayer)(void *, void *, void *, void *);
static void (*gTutTick)(void *, float);
static unsigned gTutFixed = 0;

static int TutSync(uint8_t *o) {                          // 0 = khong can sua, 1 = tro lai ve dau mang, 2 = khong con gi de tro
    uint8_t **cur = (uint8_t **)(o + 0x180), *first = *(uint8_t **)(o + 0x158);
    if (!*cur || *cur == first) return 0;
    uint32_t n = (uint32_t)(*(uint64_t *)(o + 0x160) >> 24) & 0xffffff;
    BOOL ok = first && n && first[1];                     // +1 khac 0 = phan tu 0 da nap xong, tuc la thong diep dang hien
    *cur = ok ? first : NULL;
    return ok ? 1 : 2;
}
static void TutCheck(void *o) {
    int r = TutSync(o);
    if (r && ++gTutFixed <= 20) LogLine(@"HUONGDAN: con tro thong diep da cu, da chinh lai (%d)", r);
}
static void *h_tutPlayer(void *o, void *a, void *b, void *c) { TutCheck(o); return gTutPlayer(o, a, b, c); }
static void h_tutTick(void *o, float dt) { TutCheck(o); gTutTick(o, dt); }

static void InstallTutorialFix(void) {
    BOOL a = SlotSwap(kVA_TutVt + 0x88, kVA_TutTick, 0xd102c3ff, h_tutTick, (void **)&gTutTick);
    BOOL b = a && SlotSwap(kVA_TutVt + 0x78, kVA_TutPlayer, 0xd10383ff, h_tutPlayer, (void **)&gTutPlayer);
    LogLine(@"HUONGDAN: sua loi vang hop huong dan=%d%d", a, b);
}
