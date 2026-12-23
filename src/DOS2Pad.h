// v3.19: tay cam ao, phan ve va cham (UIKit). Nut tron o giua canh tren: giu 0,5 giay = chinh bo cuc.
// Game chon tay cam hay cam ung mot lan luc mo roi khoa lai, nen tay cam ao duoc noi ngay luc game tim tay cam va luon hien.
// Tay cam that: di qua chinh tay cam ao, game luc nao cung chi thay mot tay cam; luc do nut tren man hinh bien mat.
#pragma once
#import <UIKit/UIKit.h>
#import <CoreHaptics/CoreHaptics.h>
#import <GameController/GameController.h>
#import <objc/message.h>
#import "DOS2PadCore.h"

static BOOL gPdReady = NO;                        // game da khoi dong xong, tay cam ao da vao game
static GCController *gPdPhys = nil;               // tay cam that dang thay cho nut tren man hinh
static int gPdBuzz = 1;                           // rung: 0 tat, 1 nhe, 2 vua
static float gPdAlpha = 0.75f;
static float (*gPdGameDead)(void) = NULL;         // vung chet can trong cau hinh cua game (0..1), <0 = khong doc duoc
static int (*gPdMode)(void) = NULL;               // che do nhap cua game: 0 chuot/phim, 1 tay cam, 2 cam ung

// ---------- rung ----------
static UIImpactFeedbackGenerator *gPdTap[3];
static void PdTapBuzz(void) {
    if (gPdBuzz <= 0) return;
    int k = gPdBuzz;
    if (!gPdTap[k]) gPdTap[k] = [[UIImpactFeedbackGenerator alloc] initWithStyle:k == 1 ? UIImpactFeedbackStyleLight : UIImpactFeedbackStyleMedium];
    [gPdTap[k] impactOccurredWithIntensity:k == 1 ? 0.55 : 0.85];
    [gPdTap[k] prepare];
}
static dispatch_queue_t gPdRumQ;
static CHHapticEngine *gPdEng;
static id<CHHapticPatternPlayer> gPdPlay;
static float gPdRumSide[2], gPdRumNow = 0;
static int gPdRumLog = 0;
static void PdRumbleApply(void) {                 // chi chay tren gPdRumQ
    float want = fminf(fmaxf(gPdRumSide[0], gPdRumSide[1]), 1) * (gPdPhys ? 1 : gPdBuzz == 1 ? 0.4f : gPdBuzz == 2 ? 0.75f : 0);   // tay cam that: rung dung muc game dat
    if (want < 0.03f) want = 0;
    if (fabsf(want - gPdRumNow) < 0.02f && (want > 0) == (gPdRumNow > 0)) return;
    NSError *e = nil;
    if (want == 0) {                              // het rung thi dung han, khong de dong co rung chay nen
        [gPdPlay stopAtTime:0 error:nil]; gPdPlay = nil; gPdRumNow = 0;
        return;
    }
    if (!gPdEng) {
        if (gPdPhys) {
            if (@available(iOS 14.0, *)) gPdEng = [gPdPhys.haptics createEngineWithLocality:GCHapticsLocalityDefault];
        } else if (CHHapticEngine.capabilitiesForHardware.supportsHaptics) gPdEng = [[CHHapticEngine alloc] initAndReturnError:&e];
        if (!gPdEng) return;
        gPdEng.playsHapticsOnly = YES;            // khong dung toi am thanh cua game
        gPdEng.autoShutdownEnabled = YES;
        gPdEng.stoppedHandler = ^(CHHapticEngineStoppedReason r) { (void)r; dispatch_async(gPdRumQ, ^{ gPdPlay = nil; gPdRumNow = 0; }); };
        gPdEng.resetHandler = ^{ dispatch_async(gPdRumQ, ^{ gPdPlay = nil; gPdRumNow = 0; }); };
    }
    if (!gPdPlay) {
        CHHapticEvent *ev = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous
            parameters:@[[[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:1],
                         [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:0.3]]
            relativeTime:0 duration:30];
        CHHapticPattern *pat = [[CHHapticPattern alloc] initWithEvents:@[ev] parameters:@[] error:&e];
        if (![gPdEng startAndReturnError:&e] || !(gPdPlay = [gPdEng createPlayerWithPattern:pat error:&e])) {
            if (gPdRumLog++ < 5) LogLine(@"TAYCAM: khong rung duoc: %@", e.localizedDescription);
            gPdPlay = nil; return;
        }
        [gPdPlay startAtTime:0 error:nil];
        if (gPdRumLog++ < 5) LogLine(@"TAYCAM: game rung %.2f", want);
    }
    CHHapticDynamicParameter *dp = [[CHHapticDynamicParameter alloc] initWithParameterID:CHHapticDynamicParameterIDHapticIntensityControl value:want relativeTime:0];
    [gPdPlay sendParameters:@[dp] atTime:0 error:nil];
    gPdRumNow = want;
}
static void PdRumble(int side, float level) {     // goi tu luong am thanh cua game: chi ghi lai roi tra ve ngay
    dispatch_async(gPdRumQ, ^{ @autoreleasepool { gPdRumSide[side & 1] = isfinite(level) ? level : 0; PdRumbleApply(); } });
}

// ---------- ve tung nut ----------
@interface D2PadCtl : UIView { @public int idx; BOOL on, chosen, editing; float kx, ky; }
@end
@implementation D2PadCtl
static void PdText(NSString *t, CGRect r, CGFloat size, UIColor *c) {
    NSDictionary *a = @{NSFontAttributeName: [UIFont systemFontOfSize:size weight:UIFontWeightBold], NSForegroundColorAttributeName: c};
    CGSize z = [t sizeWithAttributes:a];
    [t drawAtPoint:CGPointMake(CGRectGetMidX(r) - z.width / 2, CGRectGetMidY(r) - z.height / 2) withAttributes:a];
}
static void PdShape(UIBezierPath *p, BOOL on, UIColor *line) {
    [[UIColor colorWithWhite:on ? 0.85 : 0.06 alpha:on ? 0.55 : 0.42] setFill]; [p fill];
    [line setStroke]; p.lineWidth = 1.6; [p stroke];
}
- (void)drawRect:(CGRect)full {
    CGRect r = CGRectInset(self.bounds, 2, 2);
    CGFloat w = r.size.width, h = r.size.height, cx = CGRectGetMidX(r), cy = CGRectGetMidY(r);
    UIColor *line = [UIColor colorWithWhite:1 alpha:0.75], *ink = on ? UIColor.blackColor : UIColor.whiteColor;
    switch (kPd[idx].kind) {
        case PK_PILL: {                           // LT/RT bo tron phia tren nhu co bop; LB/RB la thanh dep
            BOOL trig = idx == PC_LT || idx == PC_RT;
            UIBezierPath *p = trig ? [UIBezierPath bezierPathWithRoundedRect:r byRoundingCorners:UIRectCornerTopLeft | UIRectCornerTopRight cornerRadii:CGSizeMake(h * 0.5, h * 0.5)]
                                   : [UIBezierPath bezierPathWithRoundedRect:r cornerRadius:h * 0.42];
            PdShape(p, on, line);
            PdText(idx == PC_R3 ? @"R3" : @[@"LT", @"LB", @"", @"RT", @"RB"][idx], r, h * 0.42, ink);
            break;
        }
        case PK_ROUND: {
            static NSString *const nm[4] = {@"Y", @"X", @"B", @"A"};
            UIColor *col[4] = {[UIColor colorWithRed:1 green:0.80 blue:0.10 alpha:1], [UIColor colorWithRed:0.25 green:0.60 blue:1 alpha:1],
                               [UIColor colorWithRed:1 green:0.27 blue:0.25 alpha:1], [UIColor colorWithRed:0.35 green:0.85 blue:0.35 alpha:1]};
            UIColor *c = col[idx - PC_Y];
            PdShape([UIBezierPath bezierPathWithOvalInRect:r], on, c);
            PdText(nm[idx - PC_Y], r, h * 0.50, on ? UIColor.blackColor : c);
            break;
        }
        case PK_ARROW: {
            PdShape([UIBezierPath bezierPathWithOvalInRect:r], on, line);
            const CGFloat v[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}}, t = w * 0.19, ux = v[idx - PC_UP][0], uy = v[idx - PC_UP][1];
            UIBezierPath *g = [UIBezierPath bezierPath];
            [g moveToPoint:CGPointMake(cx + ux * t, cy + uy * t)];
            [g addLineToPoint:CGPointMake(cx - ux * t * 0.7 + uy * t, cy - uy * t * 0.7 + ux * t)];
            [g addLineToPoint:CGPointMake(cx - ux * t * 0.7 - uy * t, cy - uy * t * 0.7 - ux * t)];
            [g closePath]; [ink setFill]; [g fill];
            break;
        }
        case PK_STICK: {
            PdShape([UIBezierPath bezierPathWithOvalInRect:r], NO, [line colorWithAlphaComponent:0.45]);
            CGFloat kr = w * 0.27, tr = w * 0.21;
            CGRect k = CGRectMake(cx + kx * tr - kr, cy - ky * tr - kr, kr * 2, kr * 2);
            PdShape([UIBezierPath bezierPathWithOvalInRect:k], on, line);
            [[ink colorWithAlphaComponent:0.35] setStroke];
            UIBezierPath *in = [UIBezierPath bezierPathWithOvalInRect:CGRectInset(k, kr * 0.28, kr * 0.28)]; in.lineWidth = 1.2; [in stroke];
            break;
        }
        default: {
            PdShape([UIBezierPath bezierPathWithOvalInRect:r], on, line);
            NSString *nm = idx == PC_VIEW ? @"square.on.square" : idx == PC_MENU ? @"line.horizontal.3" : @"slider.horizontal.3";
            UIImage *im = [[UIImage systemImageNamed:nm withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:h * 0.42 weight:UIImageSymbolWeightSemibold]]
                           imageWithTintColor:ink renderingMode:UIImageRenderingModeAlwaysOriginal];
            [im drawAtPoint:CGPointMake(cx - im.size.width / 2, cy - im.size.height / 2)];
        }
    }
    if (editing && chosen) {
        UIBezierPath *p = [UIBezierPath bezierPathWithRoundedRect:CGRectInset(self.bounds, 1, 1) cornerRadius:8];
        [UIColor.systemYellowColor setStroke]; p.lineWidth = 2; [p stroke];
    }
}
@end

// ---------- lop phu ----------
@interface D2PadView : UIView {
    @public D2PadCtl *ctl[PC_N];
    int owner[PC_N];                              // so ngon tay dang giu tung nut
    double lastTap[PC_N], downAt[PC_N];
    CGPoint downP[PC_N];
    BOOL editing, clicked[PC_N], guideHeld;
    int chosen;
    UIView *panel; CGPoint panelOff; UISlider *sSize, *sAlpha; UIButton *bHide, *bBuzz, *bReset; UILabel *title;
    CGPoint dragOff, lookFrom, lookLast;
    id lookFinger; int lookAxis; float lookOrg;   // ngon tay dang vuot man hinh
    UISlider *sLook;
}
@property (nonatomic, strong) NSMapTable *fingers;                                // ngon tay -> so nut
- (void)down:(id)finger at:(CGPoint)p;
- (void)move:(id)finger at:(CGPoint)p;
- (void)up:(id)finger at:(CGPoint)p cancelled:(BOOL)c;
- (void)releaseAll;
- (void)setEditing:(BOOL)v;
@end
static D2PadView *gPdView;

@implementation D2PadView
- (instancetype)initWithFrame:(CGRect)f {
    if (!(self = [super initWithFrame:f])) return nil;
    self.multipleTouchEnabled = YES; self.opaque = NO; self.backgroundColor = UIColor.clearColor;
    self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    self.accessibilityIdentifier = @"DOS2Pad";
    self.fingers = [NSMapTable mapTableWithKeyOptions:NSPointerFunctionsStrongMemory | NSPointerFunctionsObjectPointerPersonality valueOptions:NSPointerFunctionsStrongMemory];
    chosen = -1;
    for (int i = 0; i < PC_N; i++) {
        D2PadCtl *c = ctl[i] = [D2PadCtl new];
        c->idx = i; c.opaque = NO; c.backgroundColor = UIColor.clearColor; c.userInteractionEnabled = NO; c.contentMode = UIViewContentModeRedraw;
        [self addSubview:c];
    }
    return self;
}
- (void)loadLayout {
    CGSize z = self.bounds.size;
    PdDefaults(z.width, z.height, self.safeAreaInsets.left, self.safeAreaInsets.right);
    PdLoad([[NSUserDefaults standardUserDefaults] dictionaryForKey:@"pad_layout"]);
}
- (void)saveLayout { [[NSUserDefaults standardUserDefaults] setObject:PdSave() forKey:@"pad_layout"]; }
- (void)layoutSubviews {
    [super layoutSubviews];
    CGSize z = self.bounds.size;
    if (z.width < z.height || z.height < 100) return;                             // chua xoay ngang
    static CGSize was;
    if (!CGSizeEqualToSize(was, z)) { was = z; [self loadLayout]; }
    [self place];
}
- (void)safeAreaInsetsDidChange { [super safeAreaInsetsDidChange]; if (self.bounds.size.width > self.bounds.size.height) { [self loadLayout]; [self place]; } }
- (void)place {
    CGSize z = self.bounds.size;
    for (int i = 0; i < PC_N; i++) {
        PdPos p = gPdPos[i];
        ctl[i].bounds = CGRectMake(0, 0, kPd[i].w * p.s, kPd[i].h * p.s);
        ctl[i].center = CGPointMake(p.x * z.width, p.y * z.height);
    }
    panel.center = CGPointMake(z.width / 2 + panelOff.x, z.height * 0.56 + panelOff.y);
    [self refresh];
}
- (void)refresh {
    for (int i = 0; i < PC_N; i++) {
        BOOL vis = editing || !gPdPos[i].hidden;
        ctl[i].hidden = !vis;
        ctl[i].alpha = i == PC_GUIDE && !editing ? fminf(gPdAlpha, 0.45f) : editing && gPdPos[i].hidden ? 0.18 : editing ? fmaxf(gPdAlpha, 0.35f) : gPdAlpha;
        ctl[i]->editing = editing; ctl[i]->chosen = i == chosen;
        [ctl[i] setNeedsDisplay];
    }
    self.backgroundColor = editing ? [UIColor colorWithWhite:0 alpha:0.45] : UIColor.clearColor;
}
// ---------- cham ----------
- (void)light:(int)i on:(BOOL)on { ctl[i]->on = on; [ctl[i] setNeedsDisplay]; }
- (void)track:(int)i at:(CGPoint)p {              // can gat: cap nhat theo vi tri ngon tay
    CGSize z = self.bounds.size;
    float dx = p.x - gPdPos[i].x * z.width, dy = p.y - gPdPos[i].y * z.height, r = kPd[i].w * gPdPos[i].s / 2;
    if (hypot(p.x - downP[i].x, p.y - downP[i].y) > 12) downAt[i] = 0;
    float x, y; PdStickValue(dx, dy, r, &x, &y);
    PdAxisSet(PX_LX, x); PdAxisSet(PX_LY, y);
    ctl[i]->kx = x; ctl[i]->ky = y;
    [ctl[i] setNeedsDisplay];
}
- (void)press:(int)i at:(CGPoint)p {
    double now = CACurrentMediaTime();
    switch (kPd[i].kind) {
        case PK_STICK:                            // cham dup va giu = nhan can (L3)
            clicked[i] = now - lastTap[i] < 0.30; downAt[i] = now; downP[i] = p;
            if (clicked[i]) { PdSet(PB_L3, YES); PdTapBuzz(); }
            [self light:i on:clicked[i]];
            [self track:i at:p];
            break;
        case PK_SMALL:
            if (i == PC_VIEW) PdPressView(YES); else PdPressMenu();
            gPdPresses++; PdTapBuzz(); [self light:i on:YES];
            break;
        default: PdSet(kPd[i].btn, YES); PdTapBuzz(); [self light:i on:YES];
    }
    PdTouched();
}
- (void)release:(int)i {
    switch (kPd[i].kind) {
        case PK_STICK:
            PdAxisSet(PX_LX, 0); PdAxisSet(PX_LY, 0);
            ctl[i]->kx = ctl[i]->ky = 0;
            if (clicked[i]) PdSet(PB_L3, NO);
            lastTap[i] = !clicked[i] && CACurrentMediaTime() - downAt[i] < 0.20 ? CACurrentMediaTime() : 0;   // chi cham nhanh, khong keo, moi tinh la cham thu nhat
            clicked[i] = NO;
            break;
        case PK_SMALL: if (i == PC_VIEW) PdPressView(NO); break;
        default: PdSet(kPd[i].btn, NO);
    }
    [self light:i on:NO];
}
- (void)releaseAll {
    for (int i = 0; i < PC_N; i++) { if (owner[i] && i != PC_GUIDE) [self release:i]; owner[i] = 0; }
    [self.fingers removeAllObjects]; guideHeld = NO; lookFinger = nil;
    PdReleaseAll();
}
- (void)guideLong {                               // giu nut tron 0,5 giay
    if (!guideHeld) return;
    guideHeld = NO; owner[PC_GUIDE] = 0; [self light:PC_GUIDE on:NO];
    PdTapBuzz(); [self setEditing:!editing];
}
- (void)down:(id)f at:(CGPoint)p {
    CGSize z = self.bounds.size;
    int i = PdHit(p.x, p.y, z.width, z.height, editing);
    if (editing) {
        chosen = i; [self syncPanel]; [self refresh];
        if (i < 0) return;
        dragOff = CGPointMake(gPdPos[i].x * z.width - p.x, gPdPos[i].y * z.height - p.y);
        [self.fingers removeAllObjects]; [self.fingers setObject:@(i) forKey:f];
        return;
    }
    if (i < 0) {                                  // cho trong = vuot man hinh; ngon thu hai thi bo qua
        if (!lookFinger) { lookFinger = f; lookFrom = lookLast = p; lookAxis = -1; lookOrg = p.x; PdLookEnd(0); }
        return;
    }
    [self.fingers setObject:@(i) forKey:f];
    if (owner[i]++) return;
    if (i == PC_GUIDE) { guideHeld = YES; [self light:i on:YES]; [self performSelector:@selector(guideLong) withObject:nil afterDelay:0.5]; return; }
    [self press:i at:p];
}
- (void)look:(CGPoint)p {
    if (lookAxis < 0) {
        CGPoint o = lookFrom;
        lookAxis = PdLookAxis(p.x - lookFrom.x, p.y - lookFrom.y);
        lookLast = lookFrom = p;                  // bo 6 diem dau, de cham nhe khong lam giat camera
        if (lookAxis < 0) lookFrom = o;
        return;
    }
    float dx = p.x - lookFrom.x, dy = p.y - lookFrom.y;
    if (hypotf(dx, dy) >= 24) {
        int a = PdLookTurn(lookAxis, dx, dy);
        if (a && !lookAxis && PdHoldRate(&lookOrg, p.x) != 0) a = 0;                // dang giu cho quay ma tay troi len xuong: van quay
        if (a != lookAxis) { PdLookEnd(0); lookOrg = lookLast.x; }
        lookAxis = a; lookFrom = p;
    }
    PdLookAdd(lookAxis, lookAxis ? lookLast.y - p.y : p.x - lookLast.x);
    PdLookHold(lookAxis ? 0 : PdHoldRate(&lookOrg, p.x));
    lookLast = p;
}
- (void)move:(id)f at:(CGPoint)p {
    if (f == lookFinger) { [self look:p]; return; }
    NSNumber *n = [self.fingers objectForKey:f];
    if (!n) return;
    int i = n.intValue; CGSize z = self.bounds.size;
    if (editing) {
        gPdPos[i].x = (p.x + dragOff.x) / z.width; gPdPos[i].y = (p.y + dragOff.y) / z.height; PdClamp(&gPdPos[i]);
        ctl[i].center = CGPointMake(gPdPos[i].x * z.width, gPdPos[i].y * z.height);
    } else if (kPd[i].kind == PK_STICK) [self track:i at:p];
}
- (void)up:(id)f at:(CGPoint)p cancelled:(BOOL)c {
    if (f == lookFinger) { if (!c) [self look:p]; lookFinger = nil; PdLookEnd(c ? 0 : 0.08); return; }
    NSNumber *n = [self.fingers objectForKey:f];
    if (!n) return;
    int i = n.intValue; [self.fingers removeObjectForKey:f];
    if (editing) { [self saveLayout]; return; }
    if (owner[i] > 0 && --owner[i] > 0) return;
    if (i != PC_GUIDE) { [self release:i]; return; }
    guideHeld = NO; [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(guideLong) object:nil];
    [self light:i on:NO];                         // cham nhanh nut tron: khong lam gi, de khoi mo bang chinh nham
}
- (void)touchesBegan:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { (void)e; for (UITouch *u in t) if (u.view == self) [self down:u at:[u locationInView:self]]; }
- (void)touchesMoved:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { (void)e; for (UITouch *u in t) [self move:u at:[u locationInView:self]]; }
- (void)touchesEnded:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { (void)e; for (UITouch *u in t) [self up:u at:[u locationInView:self] cancelled:NO]; }
- (void)touchesCancelled:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { (void)e; for (UITouch *u in t) [self up:u at:[u locationInView:self] cancelled:YES]; }
// ---------- chinh ----------
- (UIButton *)button:(NSString *)t x:(CGFloat)x w:(CGFloat)w act:(SEL)a {
    UIButton *b = [UIButton buttonWithType:UIButtonTypeSystem];
    b.frame = CGRectMake(x, 172, w, 36); b.layer.cornerRadius = 9; b.backgroundColor = [UIColor colorWithWhite:1 alpha:0.16];
    b.titleLabel.font = [UIFont systemFontOfSize:14 weight:UIFontWeightSemibold]; b.titleLabel.adjustsFontSizeToFitWidth = YES;
    [b setTitleColor:UIColor.whiteColor forState:UIControlStateNormal]; [b setTitle:t forState:UIControlStateNormal];
    [b addTarget:self action:a forControlEvents:UIControlEventTouchUpInside];
    [panel addSubview:b];
    return b;
}
- (UISlider *)slider:(NSString *)t y:(CGFloat)y min:(float)a max:(float)z act:(SEL)s {
    UILabel *l = [[UILabel alloc] initWithFrame:CGRectMake(16, y, 72, 30)];
    l.text = t; l.textColor = UIColor.whiteColor; l.font = [UIFont systemFontOfSize:14]; [panel addSubview:l];
    UISlider *v = [[UISlider alloc] initWithFrame:CGRectMake(92, y, 232, 30)];
    v.minimumValue = a; v.maximumValue = z;
    [v addTarget:self action:s forControlEvents:UIControlEventValueChanged];
    [v addTarget:self action:@selector(saveAll) forControlEvents:UIControlEventTouchUpInside | UIControlEventTouchUpOutside | UIControlEventTouchCancel];
    [panel addSubview:v];
    return v;
}
- (void)buildPanel {
    panel = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 340, 222)];
    panel.backgroundColor = [UIColor colorWithWhite:0.10 alpha:0.94]; panel.layer.cornerRadius = 16;
    title = [[UILabel alloc] initWithFrame:CGRectMake(12, 8, 316, 34)];
    title.textColor = UIColor.whiteColor; title.textAlignment = NSTextAlignmentCenter; title.numberOfLines = 2; title.font = [UIFont systemFontOfSize:13];
    [panel addSubview:title];
    sSize = [self slider:@"Cỡ" y:48 min:0.5 max:2.2 act:@selector(onSize)];
    sAlpha = [self slider:@"Độ rõ" y:88 min:0.15 max:1 act:@selector(onAlpha)];
    sLook = [self slider:@"Tốc xoay" y:128 min:0.3 max:3 act:@selector(onLook)];
    bHide = [self button:@"" x:12 w:86 act:@selector(onHide)];
    bBuzz = [self button:@"" x:104 w:86 act:@selector(onBuzz)];
    bReset = [self button:@"" x:196 w:72 act:@selector(onReset)];
    [self button:@"Xong" x:274 w:54 act:@selector(onDone)].backgroundColor = [UIColor colorWithRed:0.15 green:0.55 blue:0.25 alpha:1];
    [panel addGestureRecognizer:[[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(onPanel:)]];
    [self addSubview:panel];
}
- (void)onPanel:(UIPanGestureRecognizer *)g {      // keo bang di cho khac khi no che mat nut
    CGPoint d = [g translationInView:self]; CGSize z = self.bounds.size;
    [g setTranslation:CGPointZero inView:self];
    panelOff.x = fmin(fmax(panelOff.x + d.x, -z.width / 2 + 60), z.width / 2 - 60);
    panelOff.y = fmin(fmax(panelOff.y + d.y, -z.height * 0.5), z.height * 0.4);
    panel.center = CGPointMake(z.width / 2 + panelOff.x, z.height * 0.56 + panelOff.y);
}
static void PdTitle(UIButton *b, NSString *t) {     // nut kieu he thong doi chu co hieu ung mo dan, co luc de trong chu
    [UIView performWithoutAnimation:^{ [b setTitle:t forState:UIControlStateNormal]; [b layoutIfNeeded]; }];
}
- (void)syncPanel {
    title.text = chosen < 0 ? @"Kéo nút để dời, chạm một nút để chỉnh riêng nút đó. Bảng này cũng kéo được."
               : chosen == PC_GUIDE ? @"Đang chọn nút chỉnh này" : [NSString stringWithFormat:@"Đang chọn: %@", @[@"LT", @"LB", @"cần trái", @"RT", @"RB", @"Y", @"X", @"B", @"A", @"R3", @"View", @"Menu", @"", @"phím lên", @"phím xuống", @"phím trái", @"phím phải"][chosen]];
    sSize.value = chosen < 0 ? gPdPos[PC_LS].s : gPdPos[chosen].s;
    sAlpha.value = gPdAlpha; sLook.value = gPdLook;
    BOOL can = chosen >= 0 && chosen != PC_GUIDE;
    bHide.enabled = can; bHide.alpha = can ? 1 : 0.35;
    PdTitle(bHide, can && gPdPos[chosen].hidden ? @"Hiện nút" : @"Ẩn nút");
    PdTitle(bBuzz, @[@"Rung: tắt", @"Rung: nhẹ", @"Rung: vừa"][gPdBuzz]);
    PdTitle(bReset, @"Đặt lại"); bReset.tag = 0;
}
- (void)setEditing:(BOOL)v {
    [self releaseAll];
    editing = v; chosen = -1;
    if (v && !panel) [self buildPanel];
    panel.hidden = !v;
    if (v) [self syncPanel]; else [self saveAll];
    [self place];
}
- (void)saveAll { [self saveLayout]; [self saveSliders]; }
- (void)saveSliders {
    NSUserDefaults *u = [NSUserDefaults standardUserDefaults];
    [u setFloat:gPdAlpha forKey:@"pad_alpha"]; [u setInteger:gPdBuzz forKey:@"pad_buzz"]; [u setFloat:gPdLook forKey:@"pad_look"];
}
- (void)onSize {                                  // khong chon nut nao = doi ca bo
    if (chosen >= 0) gPdPos[chosen].s = sSize.value;
    else for (int i = 0; i < PC_N; i++) if (i != PC_GUIDE) gPdPos[i].s = sSize.value;
    [self place];
}
- (void)onLook { gPdLook = sLook.value; }
- (void)onAlpha { gPdAlpha = sAlpha.value; [self refresh]; }
- (void)onHide { if (chosen < 0 || chosen == PC_GUIDE) return; gPdPos[chosen].hidden = !gPdPos[chosen].hidden; [self saveAll]; [self syncPanel]; [self refresh]; }
- (void)onBuzz { gPdBuzz = (gPdBuzz + 1) % 3; PdTapBuzz(); [self saveAll]; [self syncPanel]; }
- (void)onReset {                                 // bam lan hai moi xoa bo cuc da chinh
    if (!bReset.tag) { bReset.tag = 1; PdTitle(bReset, @"Chắc chưa?"); return; }
    [[NSUserDefaults standardUserDefaults] removeObjectForKey:@"pad_layout"];
    chosen = -1; gPdAlpha = 0.75f; gPdLook = 1; [self saveSliders]; [self loadLayout]; [self syncPanel]; [self place];
}
- (void)onDone { [self setEditing:NO]; }
@end

// ---------- nut an khung thoai (v3.22) ----------
// Nam ngoai lop tay cam ao de van dung duoc khi cam tay cam that. Chi hien luc game dang mo khung thoai; giu va keo de doi cho.
static BOOL (*gPdDialog)(void);                   // khung thoai co dang mo khong
static BOOL *gPdDlgOff;                           // YES = dang an
@interface D2Eye : UIButton
@end
static D2Eye *gPdEye;
@implementation D2Eye
- (instancetype)initWithFrame:(CGRect)f {
    if (!(self = [super initWithFrame:f])) return nil;
    self.accessibilityIdentifier = @"DOS2Eye"; self.hidden = YES;
    self.backgroundColor = [UIColor colorWithWhite:0.06 alpha:0.42]; self.tintColor = UIColor.whiteColor;
    self.layer.borderWidth = 1.6; self.layer.borderColor = [UIColor colorWithWhite:1 alpha:0.75].CGColor;
    [self addTarget:self action:@selector(flip) forControlEvents:UIControlEventTouchUpInside];
    [self addGestureRecognizer:[[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(drag:)]];
    return self;
}
- (void)place {
    CGSize z = self.superview.bounds.size;
    CGFloat k = fmin(z.height / 414, 1.6);
    NSArray *a = [[NSUserDefaults standardUserDefaults] arrayForKey:@"eye_pos"];
    BOOL ok = a.count == 2 && [a[0] isKindOfClass:[NSNumber class]] && [a[1] isKindOfClass:[NSNumber class]];
    self.bounds = CGRectMake(0, 0, 42 * k, 42 * k); self.layer.cornerRadius = 21 * k;
    self.center = ok ? CGPointMake(fmin(fmax([a[0] doubleValue], 0.03), 0.97) * z.width, fmin(fmax([a[1] doubleValue], 0.05), 0.95) * z.height)
                     : CGPointMake(z.width / 2 + 120 * k, 46 * k);      // canh nut Menu
}
- (void)show {
    BOOL off = *gPdDlgOff;
    [self setImage:[UIImage systemImageNamed:off ? @"eye" : @"eye.slash" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:self.bounds.size.height * 0.40 weight:UIImageSymbolWeightSemibold]]
          forState:UIControlStateNormal];
    self.alpha = off ? fminf(gPdAlpha, 0.45f) : gPdAlpha;                          // khung da an thi nut cung mo bot
}
- (void)flip {
    __atomic_store_n(gPdDlgOff, !*gPdDlgOff, __ATOMIC_RELAXED);
    PdTapBuzz(); [self show];
    LogLine(@"KHUNGTHOAI: %@", *gPdDlgOff ? @"an" : @"hien lai");
}
- (void)drag:(UIPanGestureRecognizer *)g {
    CGPoint d = [g translationInView:self.superview]; CGSize z = self.superview.bounds.size;
    [g setTranslation:CGPointZero inView:self.superview];
    self.center = CGPointMake(fmin(fmax(self.center.x + d.x, z.width * 0.03), z.width * 0.97), fmin(fmax(self.center.y + d.y, z.height * 0.05), z.height * 0.95));
    if (g.state == UIGestureRecognizerStateEnded || g.state == UIGestureRecognizerStateCancelled)
        [[NSUserDefaults standardUserDefaults] setObject:@[@(self.center.x / z.width), @(self.center.y / z.height)] forKey:@"eye_pos"];
}
@end
static void PdEyeTick(void) {                     // 5 lan moi giay, luong chinh
    BOOL on = gPdDialog && gPdDialog();
    if (!on) { gPdEye.hidden = YES; return; }
    UIWindow *win = UIApplication.sharedApplication.windows.firstObject;
    if (!win || win.bounds.size.width < win.bounds.size.height) return;
    if (!gPdEye) gPdEye = [[D2Eye alloc] initWithFrame:CGRectZero];
    if (gPdEye.superview != win) { [win addSubview:gPdEye]; [gPdEye place]; }
    if (gPdEye.hidden) { [win bringSubviewToFront:gPdEye]; [gPdEye place]; gPdEye.hidden = NO; [gPdEye show]; LogLine(@"KHUNGTHOAI: hien nut an khung"); }
    else if ((gPdEye.alpha < gPdAlpha - 0.01f) != (*gPdDlgOff && gPdAlpha > 0.45f)) [gPdEye show];                          // game tu bo trang thai an khi sang thoai khac
}
static void PdEyeInstall(BOOL (*open)(void), BOOL *off) {
    gPdDialog = open; gPdDlgOff = off;
    dispatch_source_t t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(t, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), NSEC_PER_SEC / 5, NSEC_PER_SEC / 20);
    dispatch_source_set_event_handler(t, ^{ @try { PdEyeTick(); } @catch (NSException *ex) { } });
    dispatch_resume(t);
    static dispatch_source_t keep; keep = t;
}
static void PdToast(NSString *s) {                // mot dong chu tu tat sau 5 giay
    dispatch_async(dispatch_get_main_queue(), ^{
        UIWindow *win = UIApplication.sharedApplication.windows.firstObject;
        if (!win) return;
        UILabel *l = [UILabel new];
        l.text = s; l.textColor = UIColor.whiteColor; l.font = [UIFont systemFontOfSize:15 weight:UIFontWeightSemibold]; l.textAlignment = NSTextAlignmentCenter;
        l.backgroundColor = [UIColor colorWithWhite:0.08 alpha:0.9]; l.layer.cornerRadius = 12; l.clipsToBounds = YES; l.accessibilityIdentifier = @"DOS2Toast";
        CGSize z = [l sizeThatFits:win.bounds.size];
        l.frame = CGRectMake((win.bounds.size.width - z.width - 36) / 2, win.bounds.size.height * 0.80, z.width + 36, 40);
        [win addSubview:l];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ [l removeFromSuperview]; });
    });
}

// ---------- tay cam that di qua tay cam ao ----------
static void PdRumbleReset(void) {                 // doi noi rung: iPhone <-> tay cam that
    dispatch_async(gPdRumQ, ^{ [gPdPlay stopAtTime:0 error:nil]; [gPdEng stopWithCompletionHandler:nil]; gPdPlay = nil; gPdEng = nil; gPdRumNow = 0; });
}
static void PdFromReal(GCExtendedGamepad *g) {    // chep moi nut cua tay cam that sang trang thai ma game doc
    GCControllerButtonInput *const b[PB_N] = {g.buttonA, g.buttonB, g.buttonX, g.buttonY, g.leftShoulder, g.rightShoulder, g.leftThumbstickButton, g.rightThumbstickButton,
                                              g.dpad.up, g.dpad.down, g.dpad.left, g.dpad.right, g.leftTrigger, g.rightTrigger};
    for (int i = 0; i < PB_N; i++) PdSet(i, b[i].isPressed);
    PdAxisSet(PX_LX, g.leftThumbstick.xAxis.value); PdAxisSet(PX_LY, g.leftThumbstick.yAxis.value);
    PdAxisSet(PX_RX, g.rightThumbstick.xAxis.value); PdAxisSet(PX_RY, g.rightThumbstick.yAxis.value);
    PdTouched();
}
static void PdAdopt(GCController *c) {            // nil = thoi dung tay cam that, hien lai nut tren man hinh
    GCExtendedGamepad *old = gPdPhys.extendedGamepad, *g = c.extendedGamepad;
    old.valueChangedHandler = nil; old.buttonMenu.pressedChangedHandler = nil; old.buttonOptions.pressedChangedHandler = nil;
    if (gPdView->editing) [gPdView setEditing:NO];
    [gPdView releaseAll]; PdReleaseAll();
    gPdPhys = c;
    __atomic_store_n(&gPdReal, c != nil, __ATOMIC_RELAXED);
    PdRumbleReset();
    gPdView.hidden = c != nil;
    LogLine(@"TAYCAM: %@", c ? [NSString stringWithFormat:@"dung tay cam that (%@), nut tren man hinh an di", c.productCategory] : @"het tay cam that, hien lai nut tren man hinh");
    if (!c) return;
    c.playerIndex = GCControllerPlayerIndex1;
    g.valueChangedHandler = ^(GCExtendedGamepad *p, GCControllerElement *e) { (void)e; PdFromReal(p); };
    g.buttonMenu.pressedChangedHandler = ^(GCControllerButtonInput *b, float v, BOOL down) { (void)b; (void)v; if (down) PdPressMenu(); };
    g.buttonOptions.pressedChangedHandler = ^(GCControllerButtonInput *b, float v, BOOL down) { (void)b; (void)v; PdPressView(down); };
}
// ---------- noi voi game ----------
static IMP gPdOldConn, gPdOldDisc;
static void h_padConn(id self, SEL _cmd, NSNotification *n) {
    GCController *c = n.object;
    if (c == gPdPhys && c) return;
    if (!gPdPhys && c.extendedGamepad) { PdAdopt(c); return; }                    // tay thu nhat: thay cho nut tren man hinh
    ((void (*)(id, SEL, id))gPdOldConn)(self, _cmd, n);                           // tay thu hai tro di: cua nguoi choi thu hai, de game tu nhan
}
static void h_padDisc(id self, SEL _cmd, NSNotification *n) {
    if (n.object && n.object == gPdPhys) { PdAdopt(nil); return; }                // game khong biet la da rut, nen khong hien bao mat tay cam
    ((void (*)(id, SEL, id))gPdOldDisc)(self, _cmd, n);
}
static void h_openPads(id self, SEL _cmd) {       // cuoi ham startApp, luc game tim tay cam co san: dua tay cam ao vao truoc man chon tay cam/cam ung
    (void)_cmd;
    ((void (*)(id, SEL, id))gPdOldConn)(self, sel_registerName("gameControllerDidConnect:"),
        [NSNotification notificationWithName:@"GCControllerDidConnectNotification" object:PdController()]);
    LogLine(@"TAYCAM: da noi tay cam ao, game nhan nut View=%d Menu=%d", gPdCtl->pad->view->changed != nil, gPdCtl->paused != nil);
    for (GCController *c in [GCController controllers])
        h_padConn(self, sel_registerName("gameControllerDidConnect:"), [NSNotification notificationWithName:@"GCControllerDidConnectNotification" object:c]);
    gPdReady = YES;
}
static void PadInstall(void) {                    // goi luc nap dylib, truoc khi UIKit chay. Doi cong tac trong Cai dat thi mo lai game moi an, vi game khoa che do tu luc mo
    gPdRumQ = dispatch_queue_create("dos2.rung", DISPATCH_QUEUE_SERIAL);
    gPdRumble = PdRumble;
    PdController();
    Class c = NSClassFromString(@"AppDelegate");
    Method m = c ? class_getInstanceMethod(c, sel_registerName("openConnectedMFiDevices")) : NULL;
    Method mc = c ? class_getInstanceMethod(c, sel_registerName("gameControllerDidConnect:")) : NULL;
    Method md = c ? class_getInstanceMethod(c, sel_registerName("gameControllerDidDisconnect:")) : NULL;
    if (!m || !mc || !md) { LogLine(@"TAYCAM: file chay khac ban da biet, khong bat duoc"); return; }
    gPdOldConn = method_setImplementation(mc, (IMP)h_padConn);
    gPdOldDisc = method_setImplementation(md, (IMP)h_padDisc);
    method_setImplementation(m, (IMP)h_openPads);
    NSUserDefaults *u = [NSUserDefaults standardUserDefaults];
    if ([u objectForKey:@"pad_alpha"]) gPdAlpha = fminf(fmaxf([u floatForKey:@"pad_alpha"], 0.15f), 1);
    if ([u objectForKey:@"pad_look"]) gPdLook = fminf(fmaxf([u floatForKey:@"pad_look"], 0.3f), 3);
    if ([u objectForKey:@"pad_buzz"]) gPdBuzz = (int)MIN(MAX([u integerForKey:@"pad_buzz"], 0), 2);
    [[NSNotificationCenter defaultCenter] addObserverForName:UIApplicationWillResignActiveNotification object:nil queue:nil
                                                  usingBlock:^(NSNotification *n) { (void)n; [gPdView releaseAll]; PdReleaseAll(); }];
}
static void PadTick(void) {                       // moi giay, luong chinh
    if (!gPdReady) return;
    UIWindow *win = UIApplication.sharedApplication.windows.firstObject;
    UIView *game = win.rootViewController.view;
    if (!win || win.bounds.size.width < win.bounds.size.height) return;
    if (gPdView.superview != win) {
        if (!gPdView) { gPdView = [[D2PadView alloc] initWithFrame:win.bounds]; LogLine(@"TAYCAM: san sang, tay cam that=%d", gPdPhys != nil); }
        // Ngay tren lop game, duoi cac hop thoai cua iOS mo sau do
        if (game.superview == win) [win insertSubview:gPdView aboveSubview:game]; else [win addSubview:gPdView];
    }
    gPdView.hidden = gPdPhys != nil;
    float dead = gPdGameDead ? gPdGameDead() : -1;
    if (dead >= 0 && dead < 0.9f && fabsf(dead - gPdDead) > 0.0005f) { gPdDead = dead; LogLine(@"TAYCAM: vung chet can cua game %.3f", dead); }
    static int sec = 0, polls = 0, presses = 0;
    if (++sec % 10 == 0 && gPdPresses != presses) {
        LogLine(@"TAYCAM 10s: bam %d nut, game doc %d lan/giay, che do nhap cua game=%d", gPdPresses - presses, (__atomic_load_n(&gPdPolls, __ATOMIC_RELAXED) - polls) / 10, gPdMode ? gPdMode() : -1);
        presses = gPdPresses;
    }
    if (sec % 10 == 0) polls = __atomic_load_n(&gPdPolls, __ATOMIC_RELAXED);
}
