// Chay tren macOS cua GitHub Actions: thu v3.26.
//  - Do phong LAN: goi quang ba cua game phai duoc gui thang toi tung may trong mang, dung noi dung, khong doi ket qua tra ve cho game.
//  - Chon may chu natpunch con song.
//  - Bo do trang bi: ghi dung o nao doi, tu may toi may.
#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#include <mach-o/dyld.h>
#include <pthread.h>
#include <wchar.h>
static NSMutableString *gOut;
static void LogLine(NSString *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    NSString *s = [[NSString alloc] initWithFormat:fmt arguments:ap];
    va_end(ap);
    @synchronized (gOut) { [gOut appendFormat:@"%@\n", s]; }
    printf("  log: %s\n", s.UTF8String); fflush(stdout);
}
#pragma clang diagnostic ignored "-Wunused-function"
static intptr_t gSlide;
static uint32_t CodeAt(uint64_t va) { return *(uint32_t *)(va + gSlide); }
static BOOL SlotSwap(uint64_t s, uint64_t f, uint32_t i, void *n, void **o) { (void)s; (void)f; (void)i; (void)n; (void)o; return NO; }
#include "DOS2Net.h"
#include "DOS2Doll.h"

static int gBad = 0;
#define CHECK(c, ...) do { BOOL ok_ = (c); printf("%s ", ok_ ? "DAT " : "HONG"); printf(__VA_ARGS__); puts(""); fflush(stdout); if (!ok_) gBad++; } while (0)
static BOOL Has(NSString *s) { @synchronized (gOut) { return [gOut containsString:s]; } }

// sendto gia: ghi lai noi gui
static uint32_t tTo[4096]; static uint16_t tPort[4096]; static uint8_t tByte[4096]; static int tN = 0;
static ssize_t t_sendto(int fd, const void *p, size_t n, int fl, const struct sockaddr *a, socklen_t l) {
    (void)fd; (void)fl; (void)l;
    const struct sockaddr_in *s = (const void *)a;
    int i = __atomic_fetch_add(&tN, 1, __ATOMIC_RELAXED);
    if (i < 4096) { tTo[i] = ntohl(s->sin_addr.s_addr); tPort[i] = ntohs(s->sin_port); tByte[i] = ((const uint8_t *)p)[n - 1]; }
    if (s->sin_addr.s_addr == INADDR_BROADCAST) { errno = EHOSTUNREACH; return -1; }
    return (ssize_t)n;
}
static struct sockaddr_in SA(const char *ip, uint16_t port) {
    struct sockaddr_in a = {0};
    a.sin_len = sizeof a; a.sin_family = AF_INET; a.sin_port = htons(port); inet_pton(AF_INET, ip, &a.sin_addr);
    return a;
}
// may chu natpunch gia: goi dau tra loi sai loai, sau do tra 0x1c
static void *t_server(void *arg) {
    int fd = (int)(intptr_t)arg, k = 0;
    for (;;) {
        uint8_t b[600]; struct sockaddr_in f; socklen_t l = sizeof f;
        if (recvfrom(fd, b, sizeof b, 0, (struct sockaddr *)&f, &l) != 33 || b[0] != 1 || b[9] != 0 || b[10] != 0xff || b[24] != 0x78) continue;
        uint8_t r[35] = {k++ ? 0x1c : 0x19};
        sendto(fd, r, sizeof r, 0, (struct sockaddr *)&f, l);
    }
    return NULL;
}
static uint32_t tDead, tLive; static char *tList[3]; static struct hostent tHost;
static struct hostent *t_gethost(const char *n) { (void)n; tList[0] = (char *)&tDead; tList[1] = (char *)&tLive; tList[2] = NULL; tHost.h_addrtype = AF_INET; tHost.h_length = 4; tHost.h_addr_list = tList; return &tHost; }
static int tDraw = 0; static void t_draw(void *o, void *r) { (void)o; (void)r; tDraw++; }

int main(void) {
    @autoreleasepool {
        gOut = [NSMutableString string];
        gSlide = _dyld_get_image_vmaddr_slide(0);
        static uint32_t h[1024];

        int n = NetHosts(0xc0a83214, 0xffffff00, h, 1024), self = 0;
        for (int i = 0; i < n; i++) if (h[i] == 0xc0a83214) self++;
        CHECK(n == 253 && !self && h[0] == 0xc0a83201 && h[n - 1] == 0xc0a832fe, "192.168.50.20/24: 253 may, khong co minh (%d)", n);
        n = NetHosts(0xac140a01, 0xfffffff0, h, 1024);
        CHECK(n == 13 && h[0] == 0xac140a02 && h[12] == 0xac140a0e, "diem phat iPhone 172.20.10.1/28: 13 may (%d)", n);
        n = NetHosts(0x0a000505, 0xffff0000, h, 1024);
        CHECK(n == 253 && h[0] == 0x0a000501, "10.0.5.5/16: chi lay /24 quanh minh (%d)", n);
        CHECK(!NetHosts(0xa9fe0101, 0xffff0000, h, 1024) && !NetHosts(0x0a000001, 0xffffffff, h, 1024), "169.254 va /32: khong do");

        InstallNet();
        CHECK(Has(@"MANG: sua ket noi=1"), "gan duoc ba ham mang vao file chay");

        // natpunch
        int s = socket(AF_INET, SOCK_DGRAM, 0);
        struct sockaddr_in me = SA("127.0.0.1", 61111);
        CHECK(!bind(s, (struct sockaddr *)&me, sizeof me), "mo may chu gia o cong 61111");
        pthread_t th; pthread_create(&th, NULL, t_server, (void *)(intptr_t)s);
        inet_pton(AF_INET, "192.0.2.1", &tDead); inet_pton(AF_INET, "127.0.0.1", &tLive);
        uint32_t two[2] = {tDead, tLive};
        double t0 = CACurrentMediaTime();
        CHECK(NetFirstAlive(two, 1, 61111, 400) == -1 && CACurrentMediaTime() - t0 < 1.5, "dia chi chet: bo cuoc dung gio (%.0f ms)", (CACurrentMediaTime() - t0) * 1000);
        t0 = CACurrentMediaTime();
        CHECK(NetFirstAlive(two, 2, 61111, 1500) == 1, "chon dia chi song, goi dau sai loai bi bo qua (%.0f ms)", (CACurrentMediaTime() - t0) * 1000);
        o_gethost = t_gethost;
        struct hostent *r = gethostbyname("natpunch5.larian.com");               // di qua ham da gan
        CHECK(r == &tHost && *(uint32_t *)r->h_addr_list[0] == tLive && *(uint32_t *)r->h_addr_list[1] == tDead && !r->h_addr_list[2], "natpunch5: dia chi song len dau, khong mat dia chi nao");
        r = gethostbyname("example.com");
        CHECK(*(uint32_t *)r->h_addr_list[0] == tDead, "ten khac: giu nguyen");

        // quang ba
        o_sendto = t_sendto;
        NSMutableString *nm = [NSMutableString string];
        int hosts = NetScan(h, 1024, nm);
        printf("  mang cua may thu:%s, %d may\n", nm.UTF8String, hosts);
        struct sockaddr_in bc = SA("255.255.255.255", 23253), bc2 = SA("255.255.255.255", 23254), un = SA("10.1.2.3", 23253);
        uint8_t pkt[33] = {1}; pkt[32] = 0x5a;
        errno = 0;
        ssize_t v = sendto(s, pkt, 33, 0, (struct sockaddr *)&bc, sizeof bc);
        CHECK(v == -1 && errno == EHOSTUNREACH, "game van nhan dung ket qua va ma loi cua goi quang ba");
        sendto(s, pkt, 33, 0, (struct sockaddr *)&bc, sizeof bc);                // qua nhanh: khong do lai
        sendto(s, pkt, 33, 0, (struct sockaddr *)&bc2, sizeof bc2);              // cong khac: khong do
        v = sendto(s, pkt, 33, 0, (struct sockaddr *)&un, sizeof un);
        CHECK(v == 33, "goi thuong di binh thuong");
        dispatch_sync(gNetQ, ^{});
        int uni = 0, wrong = 0;
        for (int i = 0; i < tN && i < 4096; i++) {
            if (tTo[i] == 0xffffffff || tTo[i] == 0x0a010203) continue;
            uni++; if (tPort[i] != 23253 || tByte[i] != 0x5a) wrong++;
        }
        CHECK(uni == hosts * 2 && !wrong && tN == uni + 4, "gui thang toi tung may, 2 luot, dung cong va noi dung (%d goi)", uni);
        CHECK(Has(@"MANG: do phong LAN"), "co dong log do LAN");

        // bo do trang bi
        static float vis[0x200 / 4]; static uint8_t reg[0xa0];
        for (int i = 0; i < 10; i++) { vis[0x94 / 4] = i % 2 ? 1.5f : -2.0f; vis[0x98 / 4] = 7; DollSample(DB_VIS, (uint64_t)vis); }
        NSString *q = DollReport(DB_VIS);
        CHECK([q containsString:@"+94 x9 -2..1.5"] && ![q containsString:@"+98"], "o doi duoc bao dung, o dung yen khong bao: %s", q.UTF8String);
        DollSample(DB_VIS, 0x10);
        CHECK(gDollB[DB_VIS].n == 10, "dia chi hong: bo qua, khong vang");
        gEqDraw = t_draw;
        const wchar_t *a = L"doll", *c = L"bg_mc";
        memcpy(reg, &a, 8); h_eqDraw(NULL, reg); memcpy(reg, &c, 8); h_eqDraw(NULL, reg); h_eqDraw(NULL, NULL);
        CHECK(tDraw == 3 && gDollB[DB_REGION].n == 1, "o giao dien: chi do o doll, luc nao cung goi ham goc");

        printf(gBad ? "\nCO %d LOI\n" : "\nDAT HET\n", gBad);
        fflush(stdout);
        _exit(gBad ? 1 : 0);
    }
}
