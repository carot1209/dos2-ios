// Chay tren macOS: sua cach mo phim. Goi gia va lop quan ly goi gia, dat dung dia chi va gia tri nhu ban 3.6.72.
#import <Foundation/Foundation.h>
#include <sys/mman.h>
static NSString *gLast;
static void LogLine(NSString *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    gLast = [[NSString alloc] initWithFormat:fmt arguments:ap];
    va_end(ap);
    printf("  log: %s\n", gLast.UTF8String);
}
#include "DOS2Movie.h"
static int gBad = 0;
#define CHECK(c, ...) do { BOOL ok_ = (c); printf("%s ", ok_ ? "DAT " : "HONG"); printf(__VA_ARGS__); puts(""); if (!ok_) gBad++; } while (0)
static uint8_t *At(uint64_t va) { return (uint8_t *)(va + gSlide); }

// ---- goi va ham gia cua game ----
#define VID "/private/var/x.app/Data/Localization/English/Video/"
static uint8_t paks[4][0x60];                                                      // 0 khong co phim, 1 goi dung lai, 2 goi goc co co, 3 goi nen lien khoi
static const char *has[4] = {"-", "CS_Intro.bk2", "Splash_Logo_Larian.bk2", "Khoi.bk2"};
static uint32_t fHas(void *map, const char *path) { return strstr(path, has[*(int *)map]) != NULL; }
static uint8_t seen[4]; static int calls; static uint32_t gotPlay, gotHold;
// Nhu ham that: file khong nen trong goi khong co co 0x2 thi Bink khong mo duoc
static uint32_t fOpen(void *self, const uint8_t *path, uint32_t play, uint32_t hold) {
    (void)self; calls++; gotPlay = play; gotHold = hold;
    for (int i = 0; i < 4; i++) seen[i] = paks[i][0x1e];
    uint8_t *p = PakOf(GameStr(path)); BOOL ok = p && (p[0x1e] & 2) && !(p[0x1e] & 4);
    strcpy((char *)At(kVA_BinkErr), ok ? "" : "Error opening file.");
    return ok;
}
static uint32_t Open(const char *name, uint32_t play, uint32_t hold) {
    static char full[200]; snprintf(full, sizeof full, VID "%s", name);
    uint8_t s[16] = {0}; *(const char **)s = full; *(uint32_t *)(s + 8) = (uint32_t)strlen(full); s[15] = 0x80;    // chuoi dai cua game nam ngoai
    return (*(uint32_t (**)(void *, const uint8_t *, uint32_t, uint32_t))At(kVA_MovVt + 0x90))(NULL, s, play, hold);
}
static void Put(uint64_t slot, uint64_t fn, uint32_t code) { *(uint64_t *)At(slot) = fn + gSlide; *(uint32_t *)At(fn) = code; }

int main(void) { @autoreleasepool {
    void *m = mmap(NULL, 0x2000000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    gSlide = (intptr_t)m - 0x100000000L;
    Put(kVA_MovVt + 0x90, kVA_MovOpen, 0xd10383ff); *(uint32_t *)At(kVA_PakHas) = 0xd102c3ff; *(uint32_t *)At(kVA_PakOpen) = 0xd10343ff;
    InstallMovie(); CHECK(!gMovOpen && *(uint64_t *)At(kVA_MovVt + 0x90) == kVA_MovOpen + gSlide, "file chay la: khong dung vao gi");
    gEngineOK = YES; *(uint32_t *)At(kVA_PakHas) = 0; InstallMovie();
    CHECK(!gMovOpen && *(uint64_t *)At(kVA_MovVt + 0x90) == kVA_MovOpen + gSlide, "ham tim goi khac: khong dung vao gi");
    *(uint32_t *)At(kVA_PakHas) = 0xd102c3ff; InstallMovie();
    CHECK(*(void **)At(kVA_MovVt + 0x90) == (void *)h_movOpen, "gan ham mo phim");
    gMovOpen = fOpen; gPakHas = fHas;

    CHECK(!Open("CS_Intro.bk2", 1, 0) && calls == 1 && [gLast containsString:@"goi=0 loi=Error opening file."], "lop quan ly goi chua co: van goi ham cua game, ghi ly do");
    static uint8_t mgr[0x40], *list[5]; static uint8_t *hold; static int ids[4] = {0, 1, 2, 3};
    for (int i = 0; i < 4; i++) { list[i] = paks[i]; *(void **)(paks[i] + 0x30) = &ids[i]; paks[i][0x1f] = 7; }
    paks[2][0x1e] = 2; paks[3][0x1e] = 6; list[4] = NULL;
    *(uint8_t ***)(mgr + 0x20) = list; *(uint64_t *)(mgr + 0x28) = 5ull << 24 | 8; hold = mgr; *(uint8_t ***)At(kVA_PakMgr) = &hold;

    CHECK(Open("CS_Intro.bk2", 1, 0) && gotPlay == 1 && gotHold == 0 && [gLast containsString:@"CS_Intro.bk2 mo=1 (bat co goi)"], "phim trong goi dung lai: mo duoc");
    CHECK(seen[1] == 2 && seen[0] == 0 && seen[2] == 2 && seen[3] == 6, "chi goi chua phim duoc bat co luc mo");
    CHECK(paks[1][0x1e] == 0 && paks[1][0x1f] == 7, "mo xong thi tra co ve nhu cu, khong dung toi muc uu tien");
    CHECK(Open("Splash_Logo_Larian.bk2", 1, 1) && gotHold == 1 && paks[2][0x1e] == 2 && ![gLast containsString:@"bat co"], "phim trong goi goc: khong doi gi");
    CHECK(!Open("Khoi.bk2", 1, 0) && paks[3][0x1e] == 6, "goi nen lien khoi: khong dung toi co");
    CHECK(!Open("KhongCo.bk2", 0, 0) && seen[0] == 0 && seen[1] == 0 && [gLast containsString:@"goi=0"], "phim khong co trong goi nao: khong bat co, ghi ly do");
    uint8_t ngan[16] = "a/CS_X.bk2"; ngan[15] = 10; h_movOpen(NULL, ngan, 1, 0); CHECK([gLast containsString:@"CS_X.bk2 mo=0"], "chuoi ngan nam ngay trong doi tuong: doc dung");
    CHECK(calls == 6, "moi lan mo goi ham cua game dung mot lan (%d)", calls);
    puts(gBad ? "CO LOI" : "TAT CA DAT"); return gBad != 0;
} }
