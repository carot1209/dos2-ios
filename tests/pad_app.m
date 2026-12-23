// Ung dung nho chay tren iPhone gia lap: dung dung lop tay cam cua dylib, gia lam game, bam thu va chup hinh.
#import <UIKit/UIKit.h>
#import <objc/runtime.h>
static NSString *gDir; static NSMutableString *gRes; static int gBad = 0;
static void LogLine(NSString *fmt, ...) {
    va_list ap; va_start(ap, fmt); NSString *s = [[NSString alloc] initWithFormat:fmt arguments:ap]; va_end(ap);
    [gRes appendFormat:@"  log: %@\n", s];
}
#import "DOS2Pad.h"
#define CHECK(c, t) do { BOOL ok_ = (c); [gRes appendFormat:@"%@ %@\n", ok_ ? @"DAT " : @"HONG", t]; if (!ok_) gBad++; } while (0)
static NSMutableArray *gGot; static int gMenu = 0, gView = 0;
@interface Game : UIView
@end
@implementation Game
- (void)touchesBegan:(NSSet *)t withEvent:(UIEvent *)e { (void)t; (void)e; }
@end
@interface VC : UIViewController
@end
@implementation VC
- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscapeRight; }
- (BOOL)prefersStatusBarHidden { return YES; }
@end
@interface AppDelegate : UIResponder <UIApplicationDelegate>
@property (nonatomic, strong) UIWindow *window;
@end
// tay cam that gia: co dung nhung ham ma DOS2Pad.h doc tu GCController
@interface TBtn : NSObject
@property BOOL isPressed; @property float value; @property (copy) void (^pressedChangedHandler)(id, float, BOOL);
@end
@implementation TBtn
@end
@interface TStick : NSObject
@property (strong) TBtn *xAxis, *yAxis, *up, *down, *left, *right;
@end
@implementation TStick
- (instancetype)init { self = [super init]; self.xAxis = [TBtn new]; self.yAxis = [TBtn new]; self.up = [TBtn new]; self.down = [TBtn new]; self.left = [TBtn new]; self.right = [TBtn new]; return self; }
@end
@interface TPad : NSObject
@property (strong) TBtn *buttonA, *buttonB, *buttonX, *buttonY, *leftShoulder, *rightShoulder, *leftThumbstickButton, *rightThumbstickButton, *leftTrigger, *rightTrigger, *buttonMenu, *buttonOptions;
@property (strong) TStick *dpad, *leftThumbstick, *rightThumbstick;
@property (copy) void (^valueChangedHandler)(id, id);
@end
@implementation TPad
- (instancetype)init {
    self = [super init];
    for (NSString *k in @[@"buttonA", @"buttonB", @"buttonX", @"buttonY", @"leftShoulder", @"rightShoulder", @"leftThumbstickButton", @"rightThumbstickButton", @"leftTrigger", @"rightTrigger", @"buttonMenu", @"buttonOptions"]) [self setValue:[TBtn new] forKey:k];
    for (NSString *k in @[@"dpad", @"leftThumbstick", @"rightThumbstick"]) [self setValue:[TStick new] forKey:k];
    return self;
}
@end
@interface TCtl : NSObject
@property (strong) TPad *extendedGamepad; @property NSInteger playerIndex; @property (readonly) NSString *productCategory; @property (strong) id haptics;
@end
@implementation TCtl
- (instancetype)init { self = [super init]; self.extendedGamepad = [TPad new]; return self; }
- (NSString *)productCategory { return @"Thu"; }
@end
static void Shot(NSString *n) {
    UIView *w = gPdView.window;
    [w layoutIfNeeded];
    UIGraphicsImageRenderer *r = [[UIGraphicsImageRenderer alloc] initWithBounds:w.bounds];
    [UIImagePNGRepresentation([r imageWithActions:^(UIGraphicsImageRendererContext *c) { (void)c; [w drawViewHierarchyInRect:w.bounds afterScreenUpdates:YES]; }]) writeToFile:[gDir stringByAppendingPathComponent:n] atomically:YES];
}
static CGPoint At(int i) { CGSize z = gPdView.bounds.size; return CGPointMake(gPdPos[i].x * z.width, gPdPos[i].y * z.height); }
static void Wait(double s) { [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:s]]; }
static void Tap(int i) { id f = [NSObject new]; [gPdView down:f at:At(i)]; [gPdView up:f at:At(i) cancelled:NO]; }
static UIView *Hit(CGPoint p) { return [UIApplication.sharedApplication.delegate.window hitTest:p withEvent:nil]; }
static BOOL gTDlg = NO, gTOff = NO;
static BOOL TDlg(void) { return gTDlg; }
@implementation AppDelegate
- (void)openConnectedMFiDevices { }
- (void)gameControllerDidConnect:(NSNotification *)n {
    [gGot addObject:n.object]; if (n.object != gPdCtl) return;
    D2PadController *c = n.object;
    [c setControllerPausedHandler:^(id x) { (void)x; gMenu++; }];
    [c->pad->view setPressedChangedHandler:^(id b, float v, BOOL p) { (void)b; (void)v; gView += p ? 1 : 10; }];
}
- (void)gameControllerDidDisconnect:(NSNotification *)n { [gGot removeObject:n.object]; }
- (BOOL)application:(UIApplication *)app didFinishLaunchingWithOptions:(NSDictionary *)o {
    (void)app; (void)o;
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    VC *vc = [VC new]; vc.view = [Game new];
    CAGradientLayer *g = [CAGradientLayer layer]; g.frame = CGRectMake(0, 0, 1000, 1000);        // nen nua sang nua toi de xem nut co ro khong
    g.colors = @[(id)[UIColor colorWithRed:0.12 green:0.18 blue:0.14 alpha:1].CGColor, (id)[UIColor colorWithRed:0.80 green:0.74 blue:0.58 alpha:1].CGColor];
    g.startPoint = CGPointMake(0, 0.2); g.endPoint = CGPointMake(0.9, 0.3);
    [vc.view.layer addSublayer:g];
    self.window.rootViewController = vc; [self.window makeKeyAndVisible];
    [self performSelector:@selector(chay) withObject:nil afterDelay:2];          // khong dung dispatch_after: hang doi chinh bi chiem thi hop thoai khong dong duoc
    return YES;
}
- (void)chay { @try { [self run]; } @catch (NSException *e) { CHECK(NO, e.description); } [self finish]; }
- (void)finish {
    [gRes appendString:gBad ? @"KET QUA HONG\n" : @"KET QUA DAT\n"];
    [gRes writeToFile:[gDir stringByAppendingPathComponent:@"ketqua.txt"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
}
- (void)run {
    PadTick();
    CHECK(!gPdView, @"game chua khoi dong xong thi chua hien gi");
    [self openConnectedMFiDevices]; PadTick(); Wait(0.3);
    CGSize z = gPdView.bounds.size;
    [gRes appendFormat:@"man hinh %.0fx%.0f, tai tho %.0f/%.0f\n", z.width, z.height, gPdView.safeAreaInsets.left, gPdView.safeAreaInsets.right];
    CHECK(z.width > z.height && !gPdView.hidden && gGot.count == 1 && gGot[0] == PdController(), @"tay cam hien, game thay dung mot tay cam ngay luc khoi dong");
    Shot(@"1_choi.png");
    CHECK(Hit(CGPointMake(z.width * 0.42, z.height * 0.6)) == gPdView, @"dang hien: cham vao giua khong lot xuong game");
    id f1 = [NSObject new], f2 = [NSObject new], f3 = [NSObject new];
    CGPoint s = At(PC_LS); [gPdView down:f1 at:s]; [gPdView move:f1 at:CGPointMake(s.x + 60, s.y - 60)];
    [gPdView down:f2 at:At(PC_A)]; [gPdView down:f3 at:At(PC_RT)];
    CHECK(PdAxisRead(PX_LX) > 0.6 && PdAxisRead(PX_LY) > 0.6 && gPdDown[PB_A] && gPdDown[PB_RT], @"ba ngon tay cung luc: can trai + A + RT");
    id f4 = [NSObject new]; [gPdView down:f4 at:At(PC_UP)]; Wait(0.6);
    CHECK(gPdDown[PB_UP] && !gPdDown[PB_DOWN] && !gPdDown[PB_LEFT] && !gPdDown[PB_RIGHT], @"giu nut len: game thay giu suot, ba huong kia khong dinh");
    Shot(@"2_dang_bam.png");
    for (id f in @[f1, f2, f3, f4]) [gPdView up:f at:s cancelled:NO];
    int still = 0; for (int i = 0; i < PB_N; i++) still += gPdDown[i];
    CHECK(!still && PdAxisRead(PX_LX) == 0, @"nha tay thi het bam");
    Tap(PC_MENU); Tap(PC_VIEW); CHECK(gMenu == 1 && gView == 11, @"Menu va View");
    Tap(PC_LS); id f5 = [NSObject new]; [gPdView down:f5 at:At(PC_LS)]; CHECK(gPdDown[PB_L3], @"cham dup can trai = L3"); [gPdView up:f5 at:s cancelled:NO]; CHECK(!gPdDown[PB_L3], @"nha L3");
    [gPdView down:f5 at:At(PC_R3)]; CHECK(gPdDown[PB_R3], @"nut R3"); [gPdView up:f5 at:s cancelled:NO];
    CGPoint o = CGPointMake(z.width * 0.6, z.height * 0.6); id f6 = [NSObject new];
    [gPdView down:f1 at:At(PC_LS)]; [gPdView move:f1 at:CGPointMake(s.x, s.y - 60)];
    [gPdView down:f5 at:o]; [gPdView down:f6 at:CGPointMake(o.x - 60, o.y)]; [gPdView move:f5 at:CGPointMake(o.x + 10, o.y)]; [gPdView move:f5 at:CGPointMake(o.x + 50, o.y + 5)]; [gPdView move:f6 at:o];
    CHECK(gPdOwe[0] == 40 && gPdOwe[1] == 0 && PdAxisRead(PX_LY) > 0.9, @"vua di vua vuot xoay camera; ngon thu ba khong chen vao");
    Wait(0.05); D2PadStick *rs = PdController()->pad->rs; CHECK([(D2PadAxis *)rs->x value] > gPdDead && [(D2PadAxis *)rs->y value] == 0, @"game thay can phai gat sang phai");
    int quay = 0; for (int i = 0; i < 40; i++) { Wait(0.033); quay += [(D2PadAxis *)rs->x value] > gPdDead; }
    CHECK(quay == 40, ([NSString stringWithFormat:@"giu yen ngon tay 1,3 giay: camera van quay (%d/40 lan doc)", quay]));
    [gPdView up:f5 at:CGPointMake(o.x + 50, o.y) cancelled:NO]; CHECK(!gPdView->lookFinger && gPdOwe[0] <= PdFull(0) * 0.08 + 0.01, @"nha tay thi thoi xoay"); [gPdView up:f1 at:s cancelled:NO]; [gPdView up:f6 at:o cancelled:NO];
    for (int i = 0; i < 12; i++) { Wait(0.033); [(D2PadAxis *)rs->x value]; } CHECK([(D2PadAxis *)rs->x value] == 0, @"tha tay: camera dung han");
    [gPdView down:f1 at:At(PC_B)]; [[NSNotificationCenter defaultCenter] postNotificationName:UIApplicationWillResignActiveNotification object:nil];
    CHECK(!gPdDown[PB_B], @"roi game thi nha het nut");
    Tap(PC_GUIDE); CHECK(!gPdView->editing && !gPdView.hidden, @"cham nhanh nut tron: khong mo bang chinh, khong an tay cam");
    [gPdView down:f1 at:At(PC_GUIDE)]; Wait(0.8); [gPdView up:f1 at:At(PC_GUIDE) cancelled:NO];
    CHECK(gPdView->editing, @"giu nut tron: vao che do chinh");
    CGPoint a = At(PC_A); [gPdView down:f1 at:a]; [gPdView move:f1 at:CGPointMake(a.x - 30, a.y + 40)]; [gPdView up:f1 at:a cancelled:NO];
    CHECK(fabs(At(PC_A).x - a.x + 30) < 1 && fabs(At(PC_A).y - a.y - 40) < 1 && !gPdDown[PB_A], @"keo nut A, khong bam nham vao game");
    gPdView->sSize.value = 1.5; [gPdView onSize]; CHECK(fabs(gPdPos[PC_A].s - 1.5) < 0.01 && gPdPos[PC_B].s < 1.2, @"doi co rieng nut A");
    Shot(@"3_chinh.png"); Tap(PC_VIEW); [gPdView onHide]; Wait(0.2); Shot(@"4_an_mot_nut.png");
    CHECK([gPdView->bHide.titleLabel.text isEqualToString:@"Hiện nút"] && gPdView->bHide.titleLabel.bounds.size.width > 20, @"nut an/hien co chu");
    gPdView->panelOff = CGPointMake(-120, 40); [gPdView place]; CHECK(fabs(gPdView->panel.center.x - z.width / 2 + 120) < 1, @"doi bang chinh sang cho khac");
    gPdView->sLook.value = 2; [gPdView onLook]; [gPdView onBuzz]; CHECK(gPdBuzz == 2 && [NSUserDefaults.standardUserDefaults floatForKey:@"pad_look"] == 2, @"doi muc rung, luu toc xoay"); [gPdView onDone];
    CHECK(!gPdView->editing && PdHit(At(PC_VIEW).x, At(PC_VIEW).y, z.width, z.height, NO) != PC_VIEW, @"nut View da an");
    float ax = gPdPos[PC_A].x; [gPdView loadLayout]; CHECK(fabsf(gPdPos[PC_A].x - ax) < 0.001 && gPdPos[PC_VIEW].hidden, @"mo lai van con bo cuc da chinh");
    [gPdView setEditing:YES]; [gPdView onReset]; CHECK(gPdPos[PC_VIEW].hidden, @"dat lai phai bam hai lan"); [gPdView onReset]; CHECK(!gPdPos[PC_VIEW].hidden && fabs(gPdPos[PC_A].s - 1) < 0.2, @"dat lai ve mac dinh"); [gPdView onDone];
    UIAlertController *al = [UIAlertController alertControllerWithTitle:@"thu" message:nil preferredStyle:UIAlertControllerStyleAlert];
    [self.window.rootViewController presentViewController:al animated:NO completion:nil]; Wait(0.5); PadTick();
    UIView *top = Hit(CGPointMake(z.width / 2, z.height / 2)); BOOL under = ![top isDescendantOfView:gPdView];
    CHECK(under, @"hop thoai cua iOS nam tren tay cam"); [al dismissViewControllerAnimated:NO completion:nil];
    for (int i = 0; i < 50 && self.window.rootViewController.presentedViewController; i++) Wait(0.1);
    Wait(0.5); CHECK(!self.window.rootViewController.presentedViewController, @"hop thoai thu da dong");
    // ---------- tay cam that ----------
    AppDelegate *ad = self; NSNotification *(^nt)(id) = ^(id c) { return [NSNotification notificationWithName:@"x" object:c]; };
    TCtl *t1 = [TCtl new], *t2 = [TCtl new]; TPad *g1 = t1.extendedGamepad;
    [gPdView down:f1 at:At(PC_B)]; [ad gameControllerDidConnect:nt(t1)]; PadTick();
    CHECK(gGot.count == 1 && gPdView.hidden && !gPdDown[PB_B], @"noi tay cam that: nut bien mat, game van chi thay mot tay cam");
    [gPdView up:f1 at:s cancelled:NO]; Wait(0.2); Shot(@"5_tay_that.png");
    UIView *h = Hit(CGPointMake(100, 100)); for (UIView *q = h; q; q = q.superview) [gRes appendFormat:@"  cham (100,100): %@ %@\n", NSStringFromClass([q class]), NSStringFromCGRect(q.frame)];
    CHECK([h isKindOfClass:[Game class]], @"dang dung tay cam that: lop phu khong chan man hinh");
    g1.buttonA.isPressed = YES; g1.dpad.left.isPressed = YES; g1.rightThumbstick.xAxis.value = -0.5; g1.leftThumbstick.yAxis.value = 0.9; g1.valueChangedHandler(g1, nil);
    CHECK([gPdCtl->pad->b[PB_A] isPressed] && [gPdCtl->pad->b[PB_LEFT] isPressed] && PdAxisRead(PX_LY) > 0.89 && [(D2PadAxis *)gPdCtl->pad->rs->x value] == -0.5f, @"nut va can cua tay that toi game qua tay ao");
    int m0 = gMenu, v0 = gView; g1.buttonMenu.pressedChangedHandler(nil, 1, YES); g1.buttonMenu.pressedChangedHandler(nil, 0, NO); g1.buttonOptions.pressedChangedHandler(nil, 1, YES); g1.buttonOptions.pressedChangedHandler(nil, 0, NO);
    CHECK(gMenu == m0 + 1 && gView == v0 + 11, @"Menu va View cua tay that");
    [ad gameControllerDidConnect:nt(t1)]; CHECK(gGot.count == 1, @"bao noi hai lan khong tao them tay");
    [ad gameControllerDidConnect:nt(t2)]; CHECK(gGot.count == 2, @"tay that thu hai: vao game nhu nguoi choi hai"); [ad gameControllerDidDisconnect:nt(t2)]; CHECK(gGot.count == 1, @"rut tay thu hai");
    [ad gameControllerDidDisconnect:nt(t1)]; PadTick();
    CHECK(gGot.count == 1 && !gPdView.hidden && !gPdDown[PB_A] && PdAxisRead(PX_LY) == 0 && !g1.valueChangedHandler, @"rut tay that: nut hien lai, khong ket nut nao, game khong thay mat tay cam");
    [gPdView down:f1 at:At(PC_A)]; CHECK(gPdDown[PB_A], @"nut tren man hinh lai dung duoc"); [gPdView up:f1 at:s cancelled:NO];
    // ---------- nut an khung thoai ----------
    [NSUserDefaults.standardUserDefaults removeObjectForKey:@"eye_pos"];
    PdEyeInstall(TDlg, &gTOff); Wait(1.6); CHECK(!gPdEye || gPdEye.hidden, @"khong co thoai: khong co nut an khung");
    gTDlg = YES; Wait(0.5); CHECK(gPdEye && !gPdEye.hidden, @"dang thoai: nut an khung hien ra");
    CGPoint ec = gPdEye.center; UIView *eh = Hit(ec); CHECK([eh isDescendantOfView:gPdEye], @"ngon tay cham trung nut an khung");
    BOOL clear = YES; for (int i = 0; i < PC_N; i++) if (CGRectIntersectsRect(gPdView->ctl[i].frame, gPdEye.frame)) clear = NO;
    CHECK(clear, @"nut an khung khong de len nut tay cam nao"); Shot(@"6_khung_thoai.png");
    [gPdEye sendActionsForControlEvents:UIControlEventTouchUpInside]; CHECK(gTOff, @"bam lan dau: an khung"); Wait(0.3); Shot(@"7_da_an_khung.png");
    [gPdEye sendActionsForControlEvents:UIControlEventTouchUpInside]; CHECK(!gTOff, @"bam lan hai: hien lai khung");
    [ad gameControllerDidConnect:nt(t1)]; PadTick(); CHECK(gPdView.hidden && !gPdEye.hidden, @"dang dung tay cam that van an duoc khung"); [ad gameControllerDidDisconnect:nt(t1)]; PadTick();
    [NSUserDefaults.standardUserDefaults setObject:@[@0.5, @0.5] forKey:@"eye_pos"]; gTDlg = NO; Wait(0.5); CHECK(gPdEye.hidden, @"het thoai: nut bien mat");
    gTDlg = YES; Wait(0.5); CHECK(fabs(gPdEye.center.x - z.width / 2) < 1, @"nho cho nut da keo toi"); gTDlg = NO;
    PdToast(@"Đã lưu. Độ phân giải và texture sẽ đổi ở lần mở game sau."); Wait(0.3); UIView *tl = nil; for (UIView *q in self.window.subviews) if ([q.accessibilityIdentifier isEqualToString:@"DOS2Toast"]) tl = q;
    CHECK(tl && tl.frame.origin.x > 0 && CGRectGetMaxX(tl.frame) < z.width, @"dong bao vua man hinh"); Shot(@"8_dong_bao.png");
    PdRumble(0, 0.8f); PdRumble(1, 0); Wait(0.2);
}
@end
int main(int argc, char **argv) {
    @autoreleasepool {
        gRes = [NSMutableString string]; gGot = [NSMutableArray array]; gDir = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
        for (NSString *k in @[@"pad_layout", @"pad_alpha", @"pad_buzz", @"pad_look"]) [NSUserDefaults.standardUserDefaults removeObjectForKey:k];
        PadInstall();
        return UIApplicationMain(argc, argv, nil, @"AppDelegate");
    }
}
