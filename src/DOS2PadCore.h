// v3.19: tay cam ao, phan khong dinh toi UIKit (chay thu duoc tren macOS).
// Game doc tay cam qua GCController bang mot nhom ten ham co dinh (dich nguoc 3.6.72: 0x100b887b8, 0x100b892e4, 0x100b8cde4).
// Lam cac doi tuong co dung nhung ham do; khong dung GCController that nen khong dung toi thu vien cua Apple.
#pragma once
#import <Foundation/Foundation.h>
#include <math.h>
#include <os/lock.h>
#include <time.h>

// ---------- trang thai nut: man hinh ghi (luong chinh), game doc (luong cua game) ----------
enum { PB_A, PB_B, PB_X, PB_Y, PB_LB, PB_RB, PB_L3, PB_R3, PB_UP, PB_DOWN, PB_LEFT, PB_RIGHT, PB_LT, PB_RT, PB_N };
enum { PX_LX, PX_LY, PX_RX, PX_RY, PX_N };
static int gPdDown[PB_N];                        // dang giu
static int gPdLatch[PB_N];                       // vua bam ma game chua kip doc: cham rat nhanh van khong mat nut
static float gPdAxis[PX_N];
static int gPdPolls = 0, gPdPresses = 0;

static BOOL PdRead(int i) {
    int l = __atomic_exchange_n(&gPdLatch[i], 0, __ATOMIC_RELAXED);
    return l || __atomic_load_n(&gPdDown[i], __ATOMIC_RELAXED);
}
static float PdAxisRead(int i) { float v; __atomic_load(&gPdAxis[i], &v, __ATOMIC_RELAXED); return v; }
static void PdAxisSet(int i, float v) { __atomic_store(&gPdAxis[i], &v, __ATOMIC_RELAXED); }
static BOOL PdSet(int i, BOOL down) {             // tra ve YES neu vua chuyen tu nha sang bam
    int was = __atomic_exchange_n(&gPdDown[i], down ? 1 : 0, __ATOMIC_RELAXED);
    if (!down || was) return NO;
    __atomic_store_n(&gPdLatch[i], 1, __ATOMIC_RELAXED);
    gPdPresses++;
    return YES;
}

// ---------- vuot man hinh thay can phai ----------
// Game chi hieu "gat bao nhieu = xoay nhanh bao nhieu" (ngang: xoay camera, doc: phong to/thu nho). Vuot thi tinh bang quang duong.
// Nen: ngon tay di bao nhieu thi cong vao mot khoan no; moi lan game doc can, tra bot mot phan bang do gat. Tong goc xoay ty le voi quang vuot,
// khong phu thuoc FPS, va ngon tay dung thi camera dung (tre khoang 50 ms).
// Duong di trong game: tru vung chet roi gian deu 0..1 (0x100b89164) -> camera (0x1017454f8) CHI xoay khi con hon 0,65, toc do = (u - 0,65) / 0,35 x 90 do/giay;
// phong thi con doi co "dang nhan" nen phai hon 0,80. Duoi moc do game dung im, nen phai cong ca hai moc vao (v3.19 thieu: vuot cham la camera dung).
#define kPdTau 0.05                              // giay: tra no nhanh hay em
static os_unfair_lock gPdLookLock = OS_UNFAIR_LOCK_INIT;
static double gPdOwe[2];                         // diem man hinh con no: ngang, doc (len la duong)
static float gPdDead = 0.265f;                   // vung chet cua game (0..1), doc tu cau hinh cua game khi dang chay
static float gPdLook = 1;                        // toc do vuot nguoi dung chinh
#define kPdCamMin 0.65f
#define kPdZoomLow 0.45                          // phong: phan toc do nho nhat game chiu nhan, (0,80 - 0,65) / 0,35 = 0,43
#define kPdTurn 90.0f                            // do/giay toi da cua game (camera +0x420)
#define kPdTurnFast 270.0f                       // khi vuot: nang tran de camera kip ngon tay
static float gPdBoost = 1;                       // tran dang dung / tran goc
static double PdFull(int ax) { float b; __atomic_load(&gPdBoost, &b, __ATOMIC_RELAXED); return (ax ? 320.0 : 480.0 * b) / gPdLook; }           // diem/giay ung voi gat het co [uoc luong, chinh bang thanh truot]
static void PdLookAdd(int ax, double pt) {
    double cap = PdFull(ax) * 0.25;              // game khong xoay nhanh hon gat het co: khong de don qua 0,25 giay
    os_unfair_lock_lock(&gPdLookLock);
    gPdOwe[ax] = fmin(fmax(gPdOwe[ax] + pt, -cap), cap);
    os_unfair_lock_unlock(&gPdLookLock);
}
// Giu ngon tay lech khoi cho dat ban dau thi camera tu quay tiep (v3.21, nguoi dung muon vay): lech 14 diem bat dau, 70 diem la nhanh nhat.
// Cong them vao phan quay theo quang keo, nen vua keo la nhuc nhich ngay, giu yen thi van quay.
#define kPdHoldFrom 14.0f
#define kPdHoldFull 70.0f
#define kPdHoldTurn 480.0                        // diem/giay luc nhanh nhat = 90 do/giay khi "Toc xoay" = 1, bang gat het co cua game
static double gPdHold = 0;                       // dang tu quay, diem/giay
static float PdHoldRate(float *org, float x) {   // org: moc cua ngon tay; keo qua xa thi moc chay theo, de quay dau la doi chieu duoc ngay
    float d = x - *org, a = fabsf(d);
    if (a > kPdHoldFull) { *org = x - copysignf(kPdHoldFull, d); a = kPdHoldFull; }
    return a <= kPdHoldFrom ? 0 : copysignf((a - kPdHoldFrom) / (kPdHoldFull - kPdHoldFrom) * (float)kPdHoldTurn, d);
}
static void PdLookHold(double rate) { os_unfair_lock_lock(&gPdLookLock); gPdHold = rate; os_unfair_lock_unlock(&gPdLookLock); }
static void PdLookEnd(double keep) {              // nha tay: thoi tu quay, chi cho troi not toi da `keep` giay
    os_unfair_lock_lock(&gPdLookLock);
    gPdHold = 0;
    for (int a = 0; a < 2; a++) { double c = PdFull(a) * keep; gPdOwe[a] = fmin(fmax(gPdOwe[a], -c), c); }
    os_unfair_lock_unlock(&gPdLookLock);
}
static float PdLookStep(int ax, double dt) {      // mot lan game doc -> do gat -1..1
    double full = PdFull(ax), v = 0;
    dt = fmin(fmax(dt, 0), 0.1);
    os_unfair_lock_lock(&gPdLookLock);
    double o = gPdOwe[ax];
    if (!ax && gPdHold) o = gPdOwe[0] = fmin(fmax(o + gPdHold * dt, -full * 0.25), full * 0.25);
    if (fabs(o) < 0.25) gPdOwe[ax] = 0;
    else {
        v = fmin(fmax(o / (full * fmax(kPdTau, dt)), -1), 1);
        if (ax && fabs(v) < kPdZoomLow) v = fabs(o) < kPdZoomLow * full * dt ? 0 : copysign(kPdZoomLow, o);   // chua du mot nac thi de danh, dung dan no
        gPdOwe[ax] = o - v * full * dt;
    }
    os_unfair_lock_unlock(&gPdLookLock);
    if (v == 0) return 0;
    float d = gPdDead, u = kPdCamMin + 0.0005f + (float)fabs(v) * (1 - kPdCamMin - 0.0005f);
    return (float)copysign(d + u * (1 - d), v);
}
static BOOL gPdReal = NO;                         // dang dung tay cam that: can phai lay thang tu tay cam, khong qua phep vuot
static float PdLookRead(int ax) {                 // game goi moi khung, chi mot luong
    if (__atomic_load_n(&gPdReal, __ATOMIC_RELAXED)) return PdAxisRead(ax ? PX_RY : PX_RX);
    static double last[2];
    double now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9;
    float v = PdLookStep(ax, now - last[ax]);
    last[ax] = now;
    PdAxisSet(ax ? PX_RY : PX_RX, v);
    return v;
}
static int PdLookAxis(float dx, float dy) {        // -1 chua ro, 0 xoay, 1 phong. Moi luc chi mot viec, de xoay khong lam phong theo
    if (hypotf(dx, dy) < 6) return -1;
    return fabsf(dy) > 1.5f * fabsf(dx) ? 1 : 0;
}
static int PdLookTurn(int ax, float dx, float dy) { // xet lai sau moi 24 diem: dang phong ma keo ngang thi chuyen sang xoay; tu xoay sang phong phai that doc
    return ax ? PdLookAxis(dx, dy) != 0 : fabsf(dy) > 3 * fabsf(dx);
}
// Camera cua game goi moi khung: tra ve toc do xoay nen dung. Gap so la thi de nguyen va khong nhan tran.
static float PdCamSpeed(float now, BOOL padMode) {
    float want = !padMode || __atomic_load_n(&gPdReal, __ATOMIC_RELAXED) ? kPdTurn : kPdTurnFast, b;
    if (now != kPdTurn && now != kPdTurnFast) want = now;
    b = want == kPdTurnFast ? kPdTurnFast / kPdTurn : 1;
    __atomic_store(&gPdBoost, &b, __ATOMIC_RELAXED);
    return want;
}

// ---------- cac doi tuong gia ----------
// Ham tra ve void* de ARC khong them autorelease: luong game doc hon 1000 lan/giay va co the khong co pool.
#define PdRef(x) ((__bridge void *)(x))
@interface D2PadPart : NSObject
@end
@implementation D2PadPart                          // game goi ham chua lam -> ghi log va tra 0, khong vang
- (NSMethodSignature *)methodSignatureForSelector:(SEL)s {
    NSMethodSignature *m = [super methodSignatureForSelector:s];
    return m ?: [NSMethodSignature signatureWithObjCTypes:"@@:"];
}
- (void)forwardInvocation:(NSInvocation *)inv {
    static int n = 0;
    if (__atomic_fetch_add(&n, 1, __ATOMIC_RELAXED) < 20) LogLine(@"TAYCAM: game goi ham chua lam %@ %@", NSStringFromClass([self class]), NSStringFromSelector(inv.selector));
    void *zero = NULL;
    [inv setReturnValue:&zero];
}
@end

@interface D2PadButton : D2PadPart { @public int idx; void (^changed)(id, float, BOOL); }
@end
@implementation D2PadButton
- (BOOL)isPressed { return idx >= 0 && PdRead(idx); }
- (float)value { return idx >= 0 && PdRead(idx) ? 1.0f : 0.0f; }
- (void)setPressedChangedHandler:(void (^)(id, float, BOOL))h { changed = [h copy]; }
- (void)setValueChangedHandler:(id)h { (void)h; }
@end

@interface D2PadAxis : D2PadPart { @public int idx; float sign; BOOL half, look; }   // half: nua truc (up/down...) chi tra 0..1
@end
@implementation D2PadAxis
- (float)value { if (look) return PdLookRead(idx == PX_RY); float v = PdAxisRead(idx) * sign; return half && v < 0 ? 0 : v; }
- (BOOL)isPressed { return fabsf([self value]) > 0.5f; }
@end

@interface D2PadStick : D2PadPart { @public id x, y, up, down, left, right; }
@end
@implementation D2PadStick
- (void *)xAxis { return PdRef(x); }
- (void *)yAxis { return PdRef(y); }
- (void *)up { return PdRef(up); }
- (void *)down { return PdRef(down); }
- (void *)left { return PdRef(left); }
- (void *)right { return PdRef(right); }
@end

@interface D2PadGamepad : D2PadPart { @public D2PadButton *b[PB_N]; D2PadButton *view; D2PadStick *dpad, *ls, *rs; void (^changed)(id, id); }
@end
@implementation D2PadGamepad
- (void *)buttonA { __atomic_add_fetch(&gPdPolls, 1, __ATOMIC_RELAXED); return PdRef(b[PB_A]); }
- (void *)buttonB { return PdRef(b[PB_B]); }
- (void *)buttonX { return PdRef(b[PB_X]); }
- (void *)buttonY { return PdRef(b[PB_Y]); }
- (void *)leftShoulder { return PdRef(b[PB_LB]); }
- (void *)rightShoulder { return PdRef(b[PB_RB]); }
- (void *)leftTrigger { return PdRef(b[PB_LT]); }
- (void *)rightTrigger { return PdRef(b[PB_RT]); }
- (void *)leftThumbstickButton { return PdRef(b[PB_L3]); }
- (void *)rightThumbstickButton { return PdRef(b[PB_R3]); }
- (void *)buttonOptions { return PdRef(view); }
- (void *)dpad { return PdRef(dpad); }
- (void *)leftThumbstick { return PdRef(ls); }
- (void *)rightThumbstick { return PdRef(rs); }
- (void)setValueChangedHandler:(void (^)(id, id))h { changed = [h copy]; }
@end

@interface D2PadController : D2PadPart { @public D2PadGamepad *pad; id hap; long player; void (^paused)(id); }
@end
@implementation D2PadController
- (void *)extendedGamepad { return PdRef(pad); }
- (long)playerIndex { return player; }
- (void)setPlayerIndex:(long)p { player = p; }
- (void *)vendorName { return PdRef(@"Xbox Wireless Controller"); }
- (void *)productCategory { return PdRef(@"Xbox One"); }       // game chon bo ky hieu nut Xbox theo chuoi nay
- (void *)haptics { return PdRef(hap); }
- (void)setControllerPausedHandler:(void (^)(id))h { paused = [h copy]; }
@end

// ---------- rung cua game: game xin "dong co rung", ta nhan muc rung roi chuyen cho iPhone ----------
static void (*gPdRumble)(int side, float level) = NULL;                          // side 0 trai, 1 phai
@interface D2PadMotor : D2PadPart { @public int side; }                           // vua la CHHapticEngine vua la player
@end
@implementation D2PadMotor
- (BOOL)startAndReturnError:(void *)e { (void)e; return YES; }
- (void *)createPlayerWithPattern:(void *)p error:(void *)e { (void)p; (void)e; return PdRef(self); }
- (BOOL)startAtTime:(double)t error:(void *)e { (void)t; (void)e; return YES; }
- (BOOL)stopAtTime:(double)t error:(void *)e { (void)t; (void)e; if (gPdRumble) gPdRumble(side, 0); return YES; }
- (void)stopWithCompletionHandler:(void *)h { (void)h; if (gPdRumble) gPdRumble(side, 0); }
- (BOOL)sendParameters:(NSArray *)a atTime:(double)t error:(void *)e {
    (void)t; (void)e;
    @autoreleasepool { for (id p in a) if (gPdRumble) gPdRumble(side, [[p valueForKey:@"value"] floatValue]); }
    return YES;
}
@end
@interface D2PadHaptics : D2PadPart { @public D2PadMotor *l, *r; }
@end
@implementation D2PadHaptics
- (void *)createEngineWithLocality:(NSString *)w { return PdRef([w rangeOfString:@"Right" options:NSCaseInsensitiveSearch].length ? r : l); }
@end

static D2PadController *gPdCtl = nil;
static D2PadButton *PdButton(int i) { D2PadButton *b = [D2PadButton new]; b->idx = i; return b; }
static D2PadAxis *PdAxis(int i, float sign, BOOL half) { D2PadAxis *a = [D2PadAxis new]; a->idx = i; a->sign = sign; a->half = half; return a; }
static D2PadStick *PdStick(int ix, int iy) {
    D2PadStick *s = [D2PadStick new];
    s->x = PdAxis(ix, 1, NO); s->y = PdAxis(iy, 1, NO);
    s->up = PdAxis(iy, 1, YES); s->down = PdAxis(iy, -1, YES); s->left = PdAxis(ix, -1, YES); s->right = PdAxis(ix, 1, YES);
    return s;
}
static D2PadController *PdController(void) {
    if (gPdCtl) return gPdCtl;
    D2PadGamepad *g = [D2PadGamepad new];
    for (int i = 0; i < PB_N; i++) g->b[i] = PdButton(i);
    g->view = PdButton(-1);
    g->dpad = [D2PadStick new];
    g->dpad->up = g->b[PB_UP]; g->dpad->down = g->b[PB_DOWN]; g->dpad->left = g->b[PB_LEFT]; g->dpad->right = g->b[PB_RIGHT];
    g->ls = PdStick(PX_LX, PX_LY); g->rs = PdStick(PX_RX, PX_RY);
    ((D2PadAxis *)g->rs->x)->look = ((D2PadAxis *)g->rs->y)->look = YES;
    D2PadHaptics *h = [D2PadHaptics new];
    h->l = [D2PadMotor new]; h->r = [D2PadMotor new]; h->r->side = 1;
    D2PadController *c = [D2PadController new];
    c->pad = g; c->hap = h; c->player = -1;                                       // -1 = chua gan nguoi choi, nhu tay cam that
    return gPdCtl = c;
}
static void PdTouched(void) { D2PadGamepad *g = gPdCtl->pad; if (g->changed) g->changed(g, nil); }
static void PdPressView(BOOL down) { D2PadButton *v = gPdCtl->pad->view; if (v->changed) v->changed(v, down ? 1 : 0, down); }
static void PdPressMenu(void) { if (gPdCtl->paused) gPdCtl->paused(gPdCtl); }

// ---------- bo cuc: thu tu va vi tri tuong doi nhu tay cam Xbox ----------
enum { PC_LT, PC_LB, PC_LS, PC_RT, PC_RB, PC_Y, PC_X, PC_B, PC_A, PC_R3, PC_VIEW, PC_MENU, PC_GUIDE, PC_UP, PC_DOWN, PC_LEFT, PC_RIGHT, PC_N };
enum { PK_PILL, PK_STICK, PK_ARROW, PK_ROUND, PK_SMALL };
typedef struct { const char *key; int kind; int btn; float w, h; } PdInfo;       // w, h tinh bang point khi co = 1
static const PdInfo kPd[PC_N] = {
    {"lt", PK_PILL, PB_LT, 84, 46}, {"lb", PK_PILL, PB_LB, 100, 34}, {"ls", PK_STICK, -1, 124, 124},
    {"rt", PK_PILL, PB_RT, 84, 46}, {"rb", PK_PILL, PB_RB, 100, 34},
    {"y", PK_ROUND, PB_Y, 52, 52}, {"x", PK_ROUND, PB_X, 52, 52}, {"b", PK_ROUND, PB_B, 52, 52}, {"a", PK_ROUND, PB_A, 52, 52},
    {"r3", PK_PILL, PB_R3, 48, 34}, {"view", PK_SMALL, -1, 34, 34}, {"menu", PK_SMALL, -1, 34, 34}, {"guide", PK_SMALL, -1, 40, 40},
    {"up", PK_ARROW, PB_UP, 40, 40}, {"down", PK_ARROW, PB_DOWN, 40, 40}, {"left", PK_ARROW, PB_LEFT, 40, 40}, {"right", PK_ARROW, PB_RIGHT, 40, 40},   // D-pad tach roi: moi huong mot nut
};
typedef struct { float x, y, s; BOOL hidden; } PdPos;                              // x, y: phan cua man hinh (0..1); s: co
static PdPos gPdPos[PC_N];
static void PdDefaults(float W, float H, float L, float R) {                      // L, R: phan bi tai tho che
    float k = H / 414.0f;                                                         // iPhone 11 Pro Max nam ngang: 896 x 414
    if (k > 1.6f) k = 1.6f;
    const float l = L + 86 * k, r = W - R - 86 * k, d = 44 * k;
    const float at[PC_N][2] = {
        {l - 8 * k, 36 * k}, {l - 8 * k, 88 * k}, {l, 196 * k},
        {r + 8 * k, 36 * k}, {r + 8 * k, 88 * k}, {r, 196 * k - d}, {r - d, 196 * k}, {r + d, 196 * k}, {r, 196 * k + d},
        {r, 302 * k}, {W / 2 - 58 * k, 46 * k}, {W / 2 + 58 * k, 46 * k}, {W / 2, 26 * k},
        {l - 16 * k, 372 * k}, {l + 32 * k, 372 * k}, {l - 64 * k, 372 * k}, {l + 80 * k, 372 * k},      // mot hang sat mep duoi, ngay duoi can trai
    };
    for (int i = 0; i < PC_N; i++) gPdPos[i] = (PdPos){at[i][0] / W, at[i][1] / H, k, NO};
}
static NSDictionary *PdSave(void) {
    NSMutableDictionary *d = [NSMutableDictionary dictionary];
    for (int i = 0; i < PC_N; i++) d[@(kPd[i].key)] = @[@(gPdPos[i].x), @(gPdPos[i].y), @(gPdPos[i].s), @(gPdPos[i].hidden)];
    return d;
}
static void PdClamp(PdPos *p) {
    p->x = fminf(fmaxf(p->x, 0.02f), 0.98f); p->y = fminf(fmaxf(p->y, 0.03f), 0.97f); p->s = fminf(fmaxf(p->s, 0.5f), 2.2f);
}
static void PdLoad(NSDictionary *d) {                                              // goi sau PdDefaults; muc hong hoac thieu thi giu mac dinh
    if (![d isKindOfClass:[NSDictionary class]]) return;
    for (int i = 0; i < PC_N; i++) {
        NSArray *a = d[@(kPd[i].key)];
        if (![a isKindOfClass:[NSArray class]] || a.count != 4) continue;
        BOOL ok = YES;
        for (id v in a) if (![v isKindOfClass:[NSNumber class]] || !isfinite([v doubleValue])) ok = NO;
        if (!ok) continue;
        PdPos p = {[a[0] floatValue], [a[1] floatValue], [a[2] floatValue], [a[3] boolValue]};
        PdClamp(&p);
        if (i == PC_GUIDE) p.hidden = NO;                                         // an nut nay thi khong con cach mo bang chinh
        gPdPos[i] = p;
    }
}
// Nut nao nam duoi ngon tay: lay nut gan nhat tinh theo co cua no; vung nhan rong hon hinh ve mot chut
static int PdHit(float px, float py, float W, float H, BOOL editing) {
    int best = -1; float bd = 1;
    for (int i = 0; i < PC_N; i++) {
        if (gPdPos[i].hidden && !editing) continue;
        float s = gPdPos[i].s, dx = fabsf(px - gPdPos[i].x * W), dy = fabsf(py - gPdPos[i].y * H), m = kPd[i].kind == PK_STICK ? 12 : 9, d;
        float hw = kPd[i].w * s / 2 + m, hh = kPd[i].h * s / 2 + m;
        if (kPd[i].kind == PK_PILL) d = fmaxf(dx / hw, dy / hh);
        else d = hypotf(dx / hw, dy / hh);
        if (d <= bd) { bd = d; best = i; }
    }
    return best;
}
// Can gat: do lech so voi tam -> -1..1, len la duong. Gat het 72% ban kinh la toi da nen khong can keo sat vien.
static void PdStickValue(float dx, float dy, float radius, float *x, float *y) {
    float r = radius * 0.72f, vx = dx / r, vy = -dy / r, n = hypotf(vx, vy);
    if (n > 1) { vx /= n; vy /= n; }
    *x = vx; *y = vy;
}
static void PdReleaseAll(void) {
    for (int i = 0; i < PB_N; i++) { PdSet(i, NO); __atomic_store_n(&gPdLatch[i], 0, __ATOMIC_RELAXED); }
    for (int i = 0; i < PX_N; i++) PdAxisSet(i, 0);
    PdLookEnd(0);
}
