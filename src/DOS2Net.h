#pragma once
// v3.26: sua ket noi choi mang (muc "net_fix"). Chi sua cach gui goi va cach chon dia chi, khong dung vao noi dung goi cua game.
//
// 1) Danh sach phong LAN: game gui goi hoi tham (RakNet ping) toi 255.255.255.255 cong 23253-23262 (0x10160c508). iOS chan quang ba
//    voi app khong co quyen multicast. Goi gui thang toi mot may thi chi can nguoi dung cho phep "Mang cuc bo", nen ta gui
//    cung goi do toi tung dia chi trong mang Wi-Fi / diem phat, qua chinh o cam cua game de tra loi ve dung cho.
//    Chi gui toi cong 23253, cong mac dinh cua chu phong.
// 2) Phong online: natpunch5.larian.com co mot dia chi khong con tra loi (do 24/12/2026). Game chi lay dia chi dau tien va nho
//    toi luc tat game (0x100bf3a80), nen trung dia chi chet thi thu lai mai van hong. Ta hoi tham het roi dua dia chi song len dau.
// 3) Ghi log: may nao tra loi, gui loi gi.
#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <os/lock.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include "fishhook.h"

static ssize_t (*o_sendto)(int, const void *, size_t, int, const struct sockaddr *, socklen_t);
static ssize_t (*o_recvfrom)(int, void *, size_t, int, struct sockaddr *, socklen_t *);
static struct hostent *(*o_gethost)(const char *);
static dispatch_queue_t gNetQ;
static os_unfair_lock gNetLock = OS_UNFAIR_LOCK_INIT;

static BOOL NetNew(uint32_t *seen, int cap, uint32_t key) {                  // YES neu chua gap key va con cho de nho
    BOOL neu = NO;
    os_unfair_lock_lock(&gNetLock);
    for (int i = 0; i < cap; i++) {
        if (seen[i] == key) break;
        if (!seen[i]) { seen[i] = key; neu = YES; break; }
    }
    os_unfair_lock_unlock(&gNetLock);
    return neu;
}
static const char *NetIP(uint32_t be, char *b) { struct in_addr a = {be}; inet_ntop(AF_INET, &a, b, 16); return b; }

// ---------- do phong LAN ----------
// Cac dia chi khac trong cung mang; mang rong hon /24 thi chi lay /24 quanh minh. ip, mask, ket qua: thu tu byte cua may
static int NetHosts(uint32_t ip, uint32_t mask, uint32_t *out, int cap) {
    if ((ip >> 16) == 0xa9fe || !ip) return 0;                               // 169.254: chua co mang that
    mask |= 0xffffff00;
    int n = 0;
    for (uint32_t h = (ip & mask) + 1; h < (ip | ~mask) && n < cap; h++) if (h != ip) out[n++] = h;
    return n;
}
static int NetScan(uint32_t *out, int cap, NSMutableString *names) {
    struct ifaddrs *l = NULL;
    int n = 0;
    if (getifaddrs(&l)) return 0;
    for (struct ifaddrs *i = l; i; i = i->ifa_next) {
        unsigned f = i->ifa_flags;
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !i->ifa_netmask) continue;
        if (!(f & IFF_UP) || !(f & IFF_BROADCAST) || (f & (IFF_LOOPBACK | IFF_POINTOPOINT))) continue;   // bo mang di dong va VPN
        uint32_t ip = ntohl(((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr), m = ntohl(((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr);
        int k = NetHosts(ip, m, out + n, cap - n);
        if (k) { char b[16]; [names appendFormat:@" %s=%s(%d)", i->ifa_name, NetIP(htonl(ip), b), k]; }
        n += k;
    }
    freeifaddrs(l);
    return n;
}
static void NetSweep(int fd, NSData *pkt, uint16_t portBE) {                 // chay tren gNetQ, fd la ban sao, tu dong lai
    static unsigned times = 0;
    static uint32_t to[1024];
    NSMutableString *names = [NSMutableString string];
    int n = NetScan(to, 1024, names), ok = 0, bad = 0, err = 0;
    for (int round = 0; round < 2 && n; round++) {                           // lan 1 con lam iOS tim dia chi may, lan 2 moi chac toi noi
        if (round) usleep(500000);
        for (int i = 0; i < n; i++) {
            struct sockaddr_in a = {0};
            a.sin_len = sizeof a; a.sin_family = AF_INET; a.sin_port = portBE; a.sin_addr.s_addr = htonl(to[i]);
            if (o_sendto(fd, pkt.bytes, pkt.length, 0, (struct sockaddr *)&a, sizeof a) < 0) { bad++; err = errno; } else ok++;
            if (i % 16 == 15) usleep(4000);
        }
    }
    close(fd);
    if (++times <= 12) LogLine(@"MANG: do phong LAN%@, gui duoc %d, loi %d (errno %d)", n ? names : @": khong thay Wi-Fi", ok, bad, err);
}
static ssize_t h_sendto(int fd, const void *p, size_t n, int fl, const struct sockaddr *to, socklen_t tl) {
    ssize_t r = o_sendto(fd, p, n, fl, to, tl);
    int e = errno;
    const struct sockaddr_in *a = (const struct sockaddr_in *)to;
    if (!a || tl < sizeof *a || a->sin_family != AF_INET) { errno = e; return r; }
    uint16_t port = ntohs(a->sin_port);
    if (a->sin_addr.s_addr == INADDR_BROADCAST && port == 23253 && n && n <= 512) {
        static double last = -100;
        double now = CACurrentMediaTime();
        BOOL go = NO;
        os_unfair_lock_lock(&gNetLock);
        if (now - last > 3) { last = now; go = YES; }
        os_unfair_lock_unlock(&gNetLock);
        int d = go ? dup(fd) : -1;                                           // game co the dong o cam truoc khi gui xong
        if (d >= 0) @autoreleasepool {
            NSData *pkt = [NSData dataWithBytes:p length:n];
            uint16_t be = a->sin_port;
            dispatch_async(gNetQ, ^{ @autoreleasepool { NetSweep(d, pkt, be); } });
        }
    }
    static uint32_t seen[24];
    if (r < 0 && e != EWOULDBLOCK && NetNew(seen, 24, a->sin_addr.s_addr)) @autoreleasepool {
        char b[16];
        LogLine(@"MANG: gui toi %s:%u loi %d (%s)", NetIP(a->sin_addr.s_addr, b), port, e, strerror(e));
    }
    errno = e;
    return r;
}
static ssize_t h_recvfrom(int fd, void *p, size_t n, int fl, struct sockaddr *from, socklen_t *fromL) {
    ssize_t r = o_recvfrom(fd, p, n, fl, from, fromL);
    if (r > 0 && p && from && from->sa_family == AF_INET) {
        static uint32_t seen[32];
        const struct sockaddr_in *a = (const struct sockaddr_in *)from;
        if (NetNew(seen, 32, a->sin_addr.s_addr)) @autoreleasepool {
            char b[16];
            LogLine(@"MANG: nhan goi dau tien tu %s:%u, loai 0x%02x, %zd byte", NetIP(a->sin_addr.s_addr, b), ntohs(a->sin_port), *(uint8_t *)p, r);
        }
    }
    return r;
}

// ---------- may chu natpunch ----------
// Hoi tham n dia chi cung luc, tra ve so thu tu cua dia chi tra loi dau tien, -1 neu khong ai tra loi trong ms
static int NetFirstAlive(const uint32_t *ip, int n, uint16_t port, int ms) {
    static const uint8_t magic[16] = {0, 0xff, 0xff, 0, 0xfe, 0xfe, 0xfe, 0xfe, 0xfd, 0xfd, 0xfd, 0xfd, 0x12, 0x34, 0x56, 0x78};
    int fd = socket(AF_INET, SOCK_DGRAM, 0), got = -1;
    if (fd < 0) return -1;
    uint8_t m[33] = {1};
    memcpy(m + 9, magic, 16); arc4random_buf(m + 25, 8);
    double t0 = CACurrentMediaTime(), sent = -1;
    while (got < 0) {
        double t = (CACurrentMediaTime() - t0) * 1000;
        if (t >= ms) break;
        if (sent < 0 || t - sent > 300) {                                    // goi co the rot, gui lai
            sent = t;
            for (int i = 0; i < n; i++) {
                struct sockaddr_in a = {0};
                a.sin_len = sizeof a; a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = ip[i];
                o_sendto(fd, m, sizeof m, 0, (struct sockaddr *)&a, sizeof a);
            }
        }
        struct pollfd pf = {fd, POLLIN, 0};
        if (poll(&pf, 1, 50) <= 0) continue;
        uint8_t b[600];
        struct sockaddr_in f = {0};
        socklen_t fl = sizeof f;
        if (o_recvfrom(fd, b, sizeof b, 0, (struct sockaddr *)&f, &fl) < 1 || b[0] != 0x1c) continue;
        for (int i = 0; i < n; i++) if (ip[i] == f.sin_addr.s_addr) { got = i; break; }
    }
    close(fd);
    return got;
}
static struct hostent *h_gethost(const char *name) {
    struct hostent *h = o_gethost(name);
    if (!name || strncmp(name, "natpunch", 8)) return h;
    @autoreleasepool {
        if (!h || h->h_addrtype != AF_INET || !h->h_addr_list[0]) { LogLine(@"MANG: khong tra duoc dia chi %s", name); return h; }
        uint32_t ip[8];
        int n = 0;
        NSMutableString *all = [NSMutableString string];
        for (; n < 8 && h->h_addr_list[n]; n++) { char b[16]; memcpy(&ip[n], h->h_addr_list[n], 4); [all appendFormat:@" %s", NetIP(ip[n], b)]; }
        double t0 = CACurrentMediaTime();
        int k = NetFirstAlive(ip, n, 61111, 1000);
        if (k > 0) { char *t = h->h_addr_list[0]; h->h_addr_list[0] = h->h_addr_list[k]; h->h_addr_list[k] = t; }
        char b[16];
        LogLine(@"MANG: %s =%@ -> %s sau %.0f ms", name, all, k < 0 ? "khong may nao tra loi" : NetIP(ip[k], b), (CACurrentMediaTime() - t0) * 1000);
    }
    return h;
}

static void InstallNet(void) {
    o_sendto = (void *)dlsym(RTLD_DEFAULT, "sendto");
    o_recvfrom = (void *)dlsym(RTLD_DEFAULT, "recvfrom");
    o_gethost = (void *)dlsym(RTLD_DEFAULT, "gethostbyname");
    if (!o_sendto || !o_recvfrom || !o_gethost) { LogLine(@"MANG: khong thay ham mang, bo qua"); return; }
    gNetQ = dispatch_queue_create("dos2net", DISPATCH_QUEUE_SERIAL);
    static void *ign[3];
    struct rebinding rb[] = {{"sendto", (void *)h_sendto, &ign[0]}, {"recvfrom", (void *)h_recvfrom, &ign[1]}, {"gethostbyname", (void *)h_gethost, &ign[2]}};
    int r = rebind_symbols_image((void *)_dyld_get_image_header(0), gSlide, rb, 3);
    LogLine(@"MANG: sua ket noi=%d", r == 0);
}
