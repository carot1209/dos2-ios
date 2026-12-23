// Chay tren macOS: tay cam ao, phan khong dinh UIKit. Goi dung cac ham ma game goi, dung cach game goi (objc_msgSend, khong ARC giu ho).
#import <Foundation/Foundation.h>
#import <objc/message.h>
static NSMutableString *gOut;
static void LogLine(NSString *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    NSString *s = [[NSString alloc] initWithFormat:fmt arguments:ap];
    va_end(ap);
    [gOut appendFormat:@"%@\n", s]; printf("  log: %s\n", s.UTF8String);
}
#include "DOS2PadCore.h"
static int gBad = 0;
#define CHECK(c, ...) do { BOOL ok_ = (c); printf("%s ", ok_ ? "DAT " : "HONG"); printf(__VA_ARGS__); puts(""); if (!ok_) gBad++; } while (0)
typedef void *P;
static P G(P o, const char *s) { return ((P (*)(P, SEL))objc_msgSend)(o, sel_registerName(s)); }
static BOOL Is(P o) { return ((BOOL (*)(P, SEL))objc_msgSend)(o, sel_registerName("isPressed")); }
static float Val(P o) { return ((float (*)(P, SEL))objc_msgSend)(o, sel_registerName("value")); }
static BOOL Eq(float a, float b) { return fabsf(a - b) < 0.001f; }
static float gSide[2] = {-1, -1};
static void Rum(int s, float v) { gSide[s] = v; }
@interface FakeParam : NSObject
@property float value;
@end
@implementation FakeParam
@end

int main(void) {
    gOut = [NSMutableString string];
    P c = PdRef(PdController()), g = G(c, "extendedGamepad");
    CHECK(g && [(__bridge id)G(c, "productCategory") isEqualToString:@"Xbox One"], "game nhan la tay cam Xbox");
    CHECK([(__bridge id)G(c, "vendorName") UTF8String] != NULL, "co ten tay cam");
    CHECK(((long (*)(P, SEL))objc_msgSend)(c, @selector(playerIndex)) == -1, "chua gan nguoi choi");
    ((void (*)(P, SEL, long))objc_msgSend)(c, @selector(setPlayerIndex:), 0);
    CHECK(((long (*)(P, SEL))objc_msgSend)(c, @selector(playerIndex)) == 0, "gan nguoi choi 1");

    const char *nm[PB_N] = {"buttonA", "buttonB", "buttonX", "buttonY", "leftShoulder", "rightShoulder", "leftThumbstickButton", "rightThumbstickButton"};
    const char *dn[4] = {"up", "down", "left", "right"};
    for (int i = 0; i < 12; i++) {
        P b = i < 8 ? G(g, nm[i]) : G(G(g, "dpad"), dn[i - 8]);
        BOOL a0 = Is(b); PdSet(i, YES); BOOL a1 = Is(b), a2 = Is(b);
        int others = 0; for (int k = 0; k < 12; k++) if (k != i && Is(k < 8 ? G(g, nm[k]) : G(G(g, "dpad"), dn[k - 8]))) others++;
        PdSet(i, NO); BOOL a3 = Is(b);
        CHECK(!a0 && a1 && a2 && !a3 && !others, "nut %s: bam, giu, nha dung va khong lan sang nut khac", i < 8 ? nm[i] : dn[i - 8]);
    }
    PdSet(PB_LT, YES); CHECK(Eq(Val(G(g, "leftTrigger")), 1) && Eq(Val(G(g, "rightTrigger")), 0), "co trai"); PdSet(PB_LT, NO);
    CHECK(Eq(Val(G(g, "leftTrigger")), 0), "nha co trai");
    PdSet(PB_A, YES); PdSet(PB_A, NO);
    CHECK(Is(G(g, "buttonA")) && !Is(G(g, "buttonA")), "cham nhanh hon mot khung van duoc doc dung mot lan");

    PdAxisSet(PX_LX, -0.5f); PdAxisSet(PX_LY, -0.96f);
    CHECK(Eq(Val(G(G(g, "leftThumbstick"), "xAxis")), -0.5f) && Eq(Val(G(G(g, "leftThumbstick"), "yAxis")), -0.96f), "can trai");
    CHECK(Eq(Val(G(G(g, "leftThumbstick"), "down")), 0.96f) && Eq(Val(G(G(g, "leftThumbstick"), "up")), 0) && Eq(Val(G(G(g, "rightThumbstick"), "xAxis")), 0), "nua truc; khong vuot thi can phai dung yen");
    PdSet(PB_X, YES); PdReleaseAll();
    CHECK(!Is(G(g, "buttonX")) && Eq(Val(G(G(g, "leftThumbstick"), "xAxis")), 0), "nha het");

    __block int view = 0, menu = 0, chg = 0; __block float vv = -1;
    void (^hv)(id, float, BOOL) = ^(id b, float v, BOOL p) { (void)b; view += p ? 1 : 10; vv = v; };
    void (^hm)(id) = ^(id x) { menu += x == (__bridge id)c; };
    void (^hc)(id, id) = ^(id a, id b) { (void)b; chg += a == (__bridge id)g; };
    ((void (*)(P, SEL, id))objc_msgSend)(G(g, "buttonOptions"), sel_registerName("setPressedChangedHandler:"), hv);
    ((void (*)(P, SEL, id))objc_msgSend)(c, sel_registerName("setControllerPausedHandler:"), hm);
    ((void (*)(P, SEL, id))objc_msgSend)(g, sel_registerName("setValueChangedHandler:"), hc);
    PdPressView(YES); PdPressView(NO); PdPressMenu(); PdTouched();
    CHECK(view == 11 && vv == 0 && menu == 1 && chg == 1, "nut View, Menu va bao thay doi goi dung ham cua game");

    gPdRumble = Rum;
    P h = G(c, "haptics");
    P (*mk)(P, SEL, id) = (P (*)(P, SEL, id))objc_msgSend;
    P el = mk(h, sel_registerName("createEngineWithLocality:"), @"LeftHandle"), er = mk(h, sel_registerName("createEngineWithLocality:"), @"RightHandle");
    CHECK(el && er && el != er, "hai dong co rung");
    CHECK(((BOOL (*)(P, SEL, P))objc_msgSend)(el, sel_registerName("startAndReturnError:"), NULL), "dong co chay");
    P pl = ((P (*)(P, SEL, P, P))objc_msgSend)(er, sel_registerName("createPlayerWithPattern:error:"), NULL, NULL);
    FakeParam *fp = [FakeParam new]; fp.value = 0.6f;
    ((BOOL (*)(P, SEL, id, double, P))objc_msgSend)(pl, sel_registerName("sendParameters:atTime:error:"), @[fp], 0.0, NULL);
    CHECK(Eq(gSide[1], 0.6f) && gSide[0] == -1, "muc rung cua game toi dung ben");
    ((void (*)(P, SEL))objc_msgSend)(g, sel_registerName("motionLaGiDo"));
    CHECK([gOut containsString:@"motionLaGiDo"], "ham la chi ghi log, khong vang");

    // ---------- bo cuc tren man hinh iPhone 11 Pro Max ----------
    const float W = 896, H = 414;
    PdDefaults(W, H, 44, 44);
    for (int i = 0; i < PC_N; i++) {
        float x = gPdPos[i].x * W, y = gPdPos[i].y * H, w = kPd[i].w * gPdPos[i].s / 2, hh = kPd[i].h * gPdPos[i].s / 2;
        CHECK(x - w >= 44 && x + w <= W - 44 && y - hh >= 0 && y + hh <= H - 21, "%s nam gon trong vung an toan (%.0f,%.0f)", kPd[i].key, x, y);
        CHECK(PdHit(x, y, W, H, NO) == i, "cham giua %s trung dung nut", kPd[i].key);
        for (int k = 0; k < i; k++) {
            float dx = fabsf(x - gPdPos[k].x * W), dy = fabsf(y - gPdPos[k].y * H), gx = dx - w - kPd[k].w / 2, gy = dy - hh - kPd[k].h / 2;
            BOOL round = kPd[i].kind != PK_PILL && kPd[k].kind != PK_PILL;
            if (round ? hypotf(dx, dy) < w + kPd[k].w / 2 : (gx < 0 && gy < 0)) CHECK(NO, "%s de len %s", kPd[i].key, kPd[k].key);
        }
    }
#define X(a) (gPdPos[a].x)
#define Y(a) (gPdPos[a].y)
    CHECK(Y(PC_LS) < Y(PC_UP) && X(PC_LEFT) < X(PC_UP) && X(PC_DOWN) < X(PC_RIGHT) && Y(PC_R3) > Y(PC_A) && Y(PC_LT) < Y(PC_LB) && Y(PC_RT) < Y(PC_RB), "thu tu can, D-pad, co bop nhu tay Xbox");
    CHECK(Y(PC_Y) < Y(PC_X) && X(PC_X) < X(PC_Y) && X(PC_B) > X(PC_Y) && Y(PC_A) > Y(PC_X) && X(PC_VIEW) < X(PC_GUIDE) && X(PC_MENU) > X(PC_GUIDE), "Y tren, X trai, B phai, A duoi; View trai, Menu phai");
    CHECK(PdHit(W * 0.42f, H * 0.6f, W, H, NO) == -1, "giua man hinh khong co nut");
    gPdPos[PC_A].hidden = YES;
    CHECK(PdHit(X(PC_A) * W, Y(PC_A) * H, W, H, NO) == -1 && PdHit(X(PC_A) * W, Y(PC_A) * H, W, H, YES) == PC_A, "nut bi an: khong bam duoc, nhung van chon duoc khi chinh");

    gPdPos[PC_LS] = (PdPos){0.25f, 0.6f, 1.4f, NO};
    NSData *js = [NSPropertyListSerialization dataWithPropertyList:PdSave() format:NSPropertyListBinaryFormat_v1_0 options:0 error:nil];
    NSDictionary *back = [NSPropertyListSerialization propertyListWithData:js options:0 format:NULL error:nil];
    PdDefaults(W, H, 44, 44); PdLoad(back);
    CHECK(Eq(gPdPos[PC_LS].x, 0.25f) && Eq(gPdPos[PC_LS].s, 1.4f) && gPdPos[PC_A].hidden, "luu va doc lai bo cuc");
    PdDefaults(W, H, 44, 44); PdPos a = gPdPos[PC_A];
    PdLoad(@{@"a": @[@"x", @1, @1, @0], @"b": @5, @"guide": @[@0.5, @0.5, @1, @YES], @"ls": @[@9, @-3, @50, @NO], @"r3": @[@(NAN), @0, @1, @0]});
    CHECK(Eq(gPdPos[PC_A].x, a.x) && !gPdPos[PC_GUIDE].hidden && gPdPos[PC_LS].x <= 0.98f && gPdPos[PC_LS].y >= 0.03f && gPdPos[PC_LS].s <= 2.2f && isfinite(gPdPos[PC_R3].x), "bo cuc hong khong lam mat nut");
    PdLoad((NSDictionary *)@[@1]);

    float x, y;
    PdStickValue(100, 0, 60, &x, &y); CHECK(Eq(x, 1) && Eq(y, 0), "gat het sang phai");
    PdStickValue(0, -20, 60, &x, &y); CHECK(Eq(x, 0) && y > 0.4f && y < 0.5f, "gat nhe len tren la duong");
    PdStickValue(80, 80, 60, &x, &y); CHECK(Eq(hypotf(x, y), 1), "gat cheo khong vuot 1");

    // ---------- vuot man hinh: lam lai phep tinh cua game (0x100b89164 -> camera 0x1017454f8) roi cong tong goc xoay ----------
    gPdDead = 0.244f;
#define CAM(expr, floor) ({ float o = (expr), m = fabsf(o), u = m <= gPdDead ? 0 : (m - gPdDead) / (1 - gPdDead); u <= (floor) ? 0 : copysign((u - 0.65) / 0.35, o); })
    CHECK(PdCamSpeed(90, YES) == 270 && gPdBoost == 3 && PdCamSpeed(270, NO) == 90 && gPdBoost == 1 && PdCamSpeed(55, YES) == 55 && gPdBoost == 1, "toc do camera: tay ao 270, cam ung 90, so la thi de nguyen");
    gPdReal = YES; CHECK(PdCamSpeed(270, YES) == 90 && gPdBoost == 1, "tay cam that: tra lai 90 do/giay cua game"); gPdReal = NO; PdCamSpeed(90, YES);
    const double fps[4] = {60, 30, 20, 13}, spd[5] = {15, 60, 200, 600, 1200};
    for (int ax = 0; ax < 2; ax++) for (int q = 0; q < (ax ? 3 : 5); q++) for (int k = 0; k < 4; k++) {                     // giu ngon tay keo deu 2 giay
        double dt = 1 / fps[k], sum = 0, late = 0; int moved = 0, n = 0; PdLookEnd(0);
        for (double t = 0; t < 2.4; t += dt) {
            if (t < 2) PdLookAdd(ax, spd[q] * dt);
            double v = CAM(PdLookStep(ax, dt), ax ? 0.80 : 0.65) * dt * PdFull(ax);
            sum += v; if (t > 1 && t < 2) { late += v; n++; moved += v > 0; }
        }
        double want = spd[q] * 2;
        CHECK(fabs(sum - want) < want * 0.06 + 6 && late > spd[q] * 0.8 - 6 && (ax || moved == n), "%s %.0f diem/giay o %.0f FPS: di %.0f/%.0f, giay thu hai van di %.0f", ax ? "phong" : "xoay", spd[q], fps[k], sum, want, late);
    }
    PdLookEnd(0); PdLookAdd(0, -1); CHECK(CAM(PdLookStep(0, 0.033), 0.65) < 0, "nhich 1 diem camera cung nhuc nhich, dung chieu"); PdLookEnd(0);
    PdLookAdd(0, 5000); int n = 0; PdLookEnd(0.08); while (PdLookStep(0, 0.033) != 0 && n < 100) n++;
    CHECK(n <= 12, "vuot that manh roi nha: camera dung sau %d khung", n);
    CHECK(PdLookTurn(1, 30, 5) == 0 && PdLookTurn(1, 5, 30) == 1 && PdLookTurn(0, 15, 25) == 0 && PdLookTurn(0, 3, 25) == 1, "dang phong ma keo ngang thi sang xoay; dang xoay hoi lech khong thanh phong");
    // giu ngon tay lech roi de yen: phai quay mai, tha ra thi dung, keo nguoc lai thi doi chieu
    float org = 100; CHECK(PdHoldRate(&org, 110) == 0 && PdHoldRate(&org, 142) == 240 && PdHoldRate(&org, 58) == -240 && org == 100, "lech 10 diem chua tu quay, 42 diem quay nua toc, hai chieu deu nhau");
    CHECK(PdHoldRate(&org, 400) == 480 && org == 330 && PdHoldRate(&org, 330) == 0 && PdHoldRate(&org, 288) == -240, "keo qua xa thi moc chay theo, quay dau 70 diem la dung, qua nua la doi chieu");
    for (int k = 0; k < 4; k++) for (int q = 0; q < 2; q++) {
        double dt = 1 / fps[k], rate = q ? 480 : -120, sum = 0; int dung = 0; PdLookEnd(0); PdLookHold(rate);
        for (double t = 0; t < 3; t += dt) { double v = CAM(PdLookStep(0, dt), 0.65) * dt * PdFull(0); if (t > 1) sum += v; if (t > 0.3 && v * rate <= 0) dung++; }
        PdLookEnd(0.08); int m = 0; while (PdLookStep(0, dt) != 0 && m < 100) m++;
        CHECK(fabs(sum - rate * 2) < fabs(rate) * 0.2 && !dung && m * dt < 0.55, "giu yen o %.0f FPS: quay deu %.0f diem/giay (dat %.0f), tha tay dung sau %.2f giay", fps[k], sum / 2, rate, m * dt);
    }
    // app khac (Cai dat) doi gia tri khi minh dang chay: phai doc lai duoc ngay
    @autoreleasepool {
        NSUserDefaults *u = [NSUserDefaults standardUserDefaults]; __block int bao = 0;
        id ob = [[NSNotificationCenter defaultCenter] addObserverForName:NSUserDefaultsDidChangeNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; bao++; }];
        [u setBool:NO forKey:@"gfx_bench"]; [u synchronize]; BOOL truoc = [u boolForKey:@"gfx_bench"];
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]]; bao = 0;
        int rc = system([[NSString stringWithFormat:@"/usr/bin/defaults write %@ gfx_bench -bool YES", [NSProcessInfo processInfo].processName] UTF8String]);
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1]];
        printf("     app khac doi cai dat: he thong bao %d lan\n", bao);
        [u synchronize]; CHECK(rc == 0 && !truoc && [u boolForKey:@"gfx_bench"], "doc lai thay gia tri app khac vua doi");
        [[NSNotificationCenter defaultCenter] removeObserver:ob]; [u removeObjectForKey:@"gfx_bench"];
    }
    PdLookEnd(0); PdCamSpeed(90, NO);
    CHECK(PdLookAxis(3, 2) == -1 && PdLookAxis(20, 12) == 0 && PdLookAxis(5, -20) == 1, "vuot ngang la xoay, doc la phong, cham nhe khong tinh");
    PdLookAdd(1, 30); usleep(20000); CHECK(Val(G(G(g, "rightThumbstick"), "yAxis")) > 0.8f && Val(G(G(g, "rightThumbstick"), "xAxis")) == 0, "vuot len: game thay can phai day len");
    PdReleaseAll(); CHECK(Val(G(G(g, "rightThumbstick"), "yAxis")) == 0, "nha het thi camera dung");
    gPdReal = YES; PdAxisSet(PX_RX, -0.7f); CHECK(Eq(Val(G(G(g, "rightThumbstick"), "xAxis")), -0.7f) && Eq(Val(G(G(g, "rightThumbstick"), "xAxis")), -0.7f), "tay cam that: can phai di thang, giu nguyen"); gPdReal = NO; PdReleaseAll();
    gPdLook = 2; CHECK(PdFull(0) == 240, "toc xoay gap doi thi vuot nua quang duong"); gPdLook = 1;

    // hai luong cung luc: khong mat nut va khong vang
    __block int seen = 0, reads = 0; __block BOOL stop = NO; dispatch_semaphore_t done = dispatch_semaphore_create(0);
    dispatch_async(dispatch_get_global_queue(0, 0), ^{ BOOL was = NO; while (!__atomic_load_n(&stop, __ATOMIC_RELAXED)) { BOOL n = Is(G(g, "buttonB")); if (n && !was) seen++; was = n; __atomic_add_fetch(&reads, 1, __ATOMIC_RELEASE); usleep(200); } dispatch_semaphore_signal(done); });
    for (int i = 0; i < 200; i++) { PdSet(PB_B, YES); PdSet(PB_B, NO); for (int r0 = __atomic_load_n(&reads, __ATOMIC_ACQUIRE); __atomic_load_n(&reads, __ATOMIC_ACQUIRE) < r0 + 3;) usleep(100); }   // cho game doc roi moi cham tiep
    __atomic_store_n(&stop, YES, __ATOMIC_RELAXED); dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    CHECK(seen == 200, "200 lan cham rat nhanh, game thay %d", seen);
    printf(gBad ? "HONG %d muc\n" : "TAT CA DAT\n", gBad);
    return gBad != 0;
}
