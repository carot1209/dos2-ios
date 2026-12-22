// Chay tren may macOS (arm64) cua GitHub Actions: bo lay mau CPU. Can biet: ngan xep doc dung khong, co lam ket chuong trinh khong, ton bao nhieu.
#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>
#include <os/proc.h>
static NSMutableString *gOut;
static void LogLine(NSString *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    NSString *s = [[NSString alloc] initWithFormat:fmt arguments:ap];
    va_end(ap);
    @synchronized (gOut) { [gOut appendFormat:@"%@\n", s]; }
    printf("  log: %s\n", s.UTF8String); fflush(stdout);
}
#pragma clang diagnostic ignored "-Wunused-function"
#include "DOS2Prof.h"
static int gBad = 0;
#define CHECK(c, ...) do { BOOL ok_ = (c); printf("%s ", ok_ ? "DAT " : "HONG"); printf(__VA_ARGS__); puts(""); fflush(stdout); if (!ok_) gBad++; } while (0)

static volatile BOOL gStop = NO;
static volatile uint64_t gWork[kPfThreads];
#define NOINL __attribute__((noinline))
NOINL static uint64_t BusyLeaf(uint64_t x) { for (int i = 0; i < 20000; i++) x = x * 6364136223846793005ULL + 1442695040888963407ULL; return x; }
NOINL static uint64_t BusyOuter(uint64_t x) { uint64_t r = BusyLeaf(x); __asm__ volatile("" : "+r"(r)); return r + 1; }
static dispatch_semaphore_t gSem;
NOINL static long WaitHere(void) { long r = dispatch_semaphore_wait(gSem, dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_MSEC)); __asm__ volatile("" : "+r"(r)); return r; }
static void *GameT(void *a) { (void)a; pthread_setname_np("GameThread"); uint64_t x = 1; while (!gStop) { x = BusyOuter(x); gWork[1]++; } return (void *)(uintptr_t)x; }
static void *ServT(void *a) { (void)a; pthread_setname_np("ServerWorker thread"); while (!gStop) { WaitHere(); gWork[2]++; } return NULL; }
static void *MallocT(void *a) {                                               // giu khoa malloc / dyld lien tuc: de lo loi ket khoa
    (void)a; pthread_setname_np("WT_W_0"); void *p[64] = {0}; unsigned r = 7;
    while (!gStop) { r = r * 1664525u + 1013904223u; unsigned k = r >> 26; free(p[k]); p[k] = malloc(1 + (r >> 8) % 70000);
        if (!(r & 0xff00)) { Dl_info d; dladdr((void *)&MallocT, &d); } gWork[3]++; }
    for (int k = 0; k < 64; k++) free(p[k]);
    return NULL;
}
static void *ObjcT(void *a) { (void)a; pthread_setname_np("WT_W_1"); while (!gStop) @autoreleasepool { NSString *s = [NSString stringWithFormat:@"%llu %@", gWork[4], @"abc"]; if (s.length) gWork[4]++; } return NULL; }
static double Speed(double sec) { uint64_t a = gWork[1]; double t = PfNow(); usleep((useconds_t)(sec * 1e6)); return (double)(gWork[1] - a) / (PfNow() - t); }

int main(void) {
    @autoreleasepool {
        gOut = [NSMutableString string]; gSem = dispatch_semaphore_create(0); gCapNow = 30;
        NSString *dir = [NSTemporaryDirectory() stringByAppendingPathComponent:@"prof316"];
        [[NSFileManager defaultManager] removeItemAtPath:dir error:nil];
        [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
        NSString *bin = [dir stringByAppendingPathComponent:@"dos2prof.bin"];
        [[NSMutableData dataWithLength:300000] writeToFile:bin atomically:NO];               // phien truoc
        pthread_t t[4]; void *(*fn[4])(void *) = { GameT, ServT, MallocT, ObjcT };
        for (int i = 0; i < 4; i++) pthread_create(&t[i], NULL, fn[i], NULL);
        usleep(300000);
        double s0 = Speed(2);
        StartProf(dir);
        CHECK(gPfFd >= 0, "da khoi dong");
        CHECK([[NSFileManager defaultManager] fileExistsAtPath:[dir stringByAppendingPathComponent:@"dos2prof_truoc.bin"]], "giu lai file phien truoc");
        double ghz = SpinGHz(); CHECK(ghz > 0.5 && ghz < 6, "vong thu xung CPU: %.2f GHz", ghz);
        uint64_t w0[kPfThreads]; for (int k = 1; k < kPfThreads; k++) w0[k] = gWork[k];
        double s1 = 0, tw = PfNow();
        // 14 "giay" (moi giay thu dai 0,5 s): 1-7 du FPS, 8-14 tut FPS
        for (int i = 1; i <= 14; i++) { ProfTick(i <= 7 ? 30 : 15, YES, i * 0.7, 1); ProfTick10((uint64_t)i * 20); s1 += Speed(0.5) / 14; }
        ProfTick(30, YES, 11, 1); usleep(200000);
        for (int k = 1; k < kPfThreads; k++) CHECK(gWork[k] > w0[k] + 20, "luong %s van chay: +%llu", kPfName[k], gWork[k] - w0[k]);
        tw = PfNow() - tw;
        double heldPct = (double)gPfHeld / 1e7 / tw / kPfThreads, ownPct = (double)gPfOwnCpu / 1e7 / tw;
        close(gPfFd); gPfFd = -1; usleep(300000);                                  // tat bo do roi do lai toc do goc: may ao luc nhanh luc cham
        double s2 = Speed(4);
        printf("  toc do luong tinh toan: truoc %.0f, dang do %.0f, sau %.0f vong/giay\n", s0, s1, s2);
        printf("  bo do: %llu mau trong %.1f giay; moi luong bi dung %.2f%% thoi gian (lau nhat %.2f ms); CPU cua bo do %.2f%%\n", gPfTaken, tw, heldPct, (double)gPfHeldMax / 1e6, ownPct);
        CHECK(heldPct < 2, "moi luong chi bi dung %.2f%% thoi gian", heldPct);
        CHECK(ownPct < 10, "CPU cua bo do %.2f%% mot nhan", ownPct);
        CHECK(s1 > MIN(s0, s2) * 0.75, "khong lam cham dang ke");
        CHECK(gPfSuspFail == 0, "dung luong loi %u lan", gPfSuspFail);
        CHECK([gOut containsString:@"XUNG 10s:"], "co dong XUNG");
        gStop = YES; for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);

        // ---- doc lai file ----
        NSData *d = [NSData dataWithContentsOfFile:bin]; const uint8_t *b = d.bytes; size_t n = d.length, o = sizeof(PfHead);
        int secs = 0, kept = 0, nT[kPfThreads] = {0}, run[kPfThreads] = {0}, hit[kPfThreads] = {0}, names = 0, badrec = 0, sem = 0, mainSleep = 0;
        NSMutableArray *nm = [NSMutableArray array];
        uint64_t outer = (uint64_t)(uintptr_t)&BusyOuter - gPfBase, leaf = (uint64_t)(uintptr_t)&BusyLeaf - gPfBase, wait = (uint64_t)(uintptr_t)&WaitHere - gPfBase;
        while (o + 4 <= n) {
            PfRec r; memcpy(&r, b + o, 4); o += 4;
            if (o + r.len > n) { badrec++; break; }
            if (r.type == 'S') { PfSec s; if (r.len != sizeof s) badrec++; else { memcpy(&s, b + o, sizeof s); secs++; kept += s.kept; } }
            else if (r.type == 'N') { uint32_t id; memcpy(&id, b + o, 4); if (id != (uint32_t)names) badrec++; names++; [nm addObject:[[NSString alloc] initWithBytes:b + o + 4 length:r.len - 4 encoding:NSUTF8StringEncoding] ?: @"?"]; }
            else if (r.type == 'T') {
                int c = b[o + 5]; if (r.a >= kPfThreads || r.len != 8 + 4 * c) { badrec++; o += r.len; continue; }
                nT[r.a]++; run[r.a] += b[o + 4];
                uint32_t f[kPfFrames]; memcpy(f, b + o + 8, 4 * (size_t)c);
                BOOL A = NO, B = NO, W = NO, S = NO, U = NO;
                for (int i = 0; i < c; i++) {
                    if (f[i] - outer < 80) A = YES;
                    if (f[i] - leaf < 120) B = YES;
                    if (f[i] - wait < 120) W = YES;
                    if (f[i] >> 31 && f[i] != 0xffffffffu && (f[i] & 0x7fffffff) < nm.count) { NSString *x = nm[f[i] & 0x7fffffff]; if ([x containsString:@"semaphore"]) S = YES; if ([x containsString:@"sleep"] || [x containsString:@"semwait"]) U = YES; }
                }
                if (r.a == 1) hit[1] += A && B; if (r.a == 2) { hit[2] += W; sem += S; } if (r.a == 0) mainSleep += U;
            } else { badrec++; break; }
            o += r.len;
        }
        printf("  %zu byte, %d giay (%d giu mau), %d ten; mau: %d %d %d %d %d; dang chay: %d %d %d %d %d\n", n, secs, kept, names, nT[0], nT[1], nT[2], nT[3], nT[4], run[0], run[1], run[2], run[3], run[4]);
        CHECK(!badrec, "file dung dinh dang (%d loi)", badrec);
        CHECK(secs == 14 && kept >= 7 && kept <= 9, "14 giay, chi giu giay tut FPS va 1/10 giay thuong: %d/%d", kept, secs);
        for (int k = 0; k < kPfThreads; k++) CHECK(nT[k] > 40, "luong %s: %d mau", kPfName[k], nT[k]);
        CHECK(hit[1] > nT[1] * 0.9, "GameThread: %d/%d mau thay du BusyLeaf < BusyOuter", hit[1], nT[1]);
        CHECK(hit[2] > nT[2] * 0.95 && sem > nT[2] * 0.8, "ServerWorker: %d thay WaitHere, %d thay ham semaphore, tren %d", hit[2], sem, nT[2]);
        CHECK(run[1] > nT[1] * 0.9 && run[2] < nT[2] * 0.1, "phan biet dang chay / dang cho");
        CHECK(mainSleep > nT[0] * 0.8, "luong chinh: %d/%d mau thay dang ngu", mainSleep, nT[0]);
        [[NSFileManager defaultManager] copyItemAtPath:bin toPath:@"prof_mau.bin" error:nil];
        puts(gBad ? "CO LOI" : "TAT CA DAT");
        return gBad != 0;
    }
}
