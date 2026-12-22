#pragma once
// v3.13: khong cho game cho Game Center luc khoi dong (muc "gc_skip").
//
// Engine dat authenticateHandler (0x1008d92e4) roi doi; neu may da dang nhap ma mang toi Game Center hong thi no doi
// ca phut (getProfilesForPlayerIDs, getAchievementDescriptions). Ham xu ly cua engine (0x1008d9374) co san nhanh
// "chua dang nhap" (isAuthenticated = NO -> 0x1008da630), nen ta tra loi ngay la chua dang nhap. Mat: thanh tich Game Center.
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#import <objc/message.h>

static id gGcHandler;
static BOOL gc_isauth(id self, SEL _cmd) { (void)self; (void)_cmd; return NO; }
static id gc_get(id self, SEL _cmd) { (void)self; (void)_cmd; return gGcHandler; }
static void gc_set(id self, SEL _cmd, id handler) {
    (void)self; (void)_cmd;
    id h = [handler copy];
    gGcHandler = h;
    if (!h) return;
    dispatch_async(dispatch_get_main_queue(), ^{
        if (gGcHandler != h) return;                                          // game da thay ham khac (luc thoat)
        LogLine(@"GC: bo qua Game Center, bao game la chua dang nhap");
        ((void (^)(id, NSError *))h)(nil, [NSError errorWithDomain:@"GKErrorDomain" code:2 userInfo:nil]);
    });
}
static void InstallGameCenterSkip(void) {
    Class c = objc_getClass("GKLocalPlayer");
    struct { const char *sel; IMP imp; } h[] = {
        {"isAuthenticated", (IMP)gc_isauth}, {"authenticateHandler", (IMP)gc_get}, {"setAuthenticateHandler:", (IMP)gc_set},
    };
    for (int i = 0; i < 3; i++)
        if (!c || !class_getInstanceMethod(c, sel_registerName(h[i].sel))) { LogLine(@"GC: khong thay GKLocalPlayer %s, de nguyen", h[i].sel); return; }
    for (int i = 0; i < 3; i++) {
        SEL s = sel_registerName(h[i].sel);
        class_replaceMethod(c, s, h[i].imp, method_getTypeEncoding(class_getInstanceMethod(c, s)));
    }
    LogLine(@"GC: da gan bo qua Game Center");
}
