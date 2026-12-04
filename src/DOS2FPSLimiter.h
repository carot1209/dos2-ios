#pragma once
#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>
#import <unistd.h>

// Cấu hình v3.10 (có thể cập nhật động từ menu hoặc cấu hình của DOS2ODR)
static int  gDOS2TargetFPS       = 30;   // Các mức đề xuất: 30, 25, 24, 20
static BOOL gDOS2AutoThermalCap  = YES;  // Tự động hạ trần FPS khi nhiệt độ tăng

// Danh sách Resolution Scale (bổ sung thêm 40% và 33%)
static const float kDOS2ResScales[] = { 1.00f, 0.75f, 0.60f, 0.50f, 0.40f, 0.33f };
static const int   kDOS2ResScaleCount = 6;

static IMP gOrigNextDrawable = NULL;
static CFTimeInterval gLastFrameTS = 0;
static NSProcessInfoThermalState gLastThermalState = (NSProcessInfoThermalState)-1;

static void DOS2V310Log(NSString *msg) {
    NSString *docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    if (!docs) return;
    NSString *logPath = [docs stringByAppendingPathComponent:@"dos2odr.log"];
    NSString *line = [NSString stringWithFormat:@"[DOS2ODR v3.10] %@\n", msg];
    NSFileHandle *fh = [NSFileHandle fileHandleForWritingAtPath:logPath];
    if (!fh) {
        [line writeToFile:logPath atomically:YES encoding:NSUTF8StringEncoding error:nil];
    } else {
        [fh seekToEndOfFile];
        [fh writeData:[line dataUsingEncoding:NSUTF8StringEncoding]];
        [fh closeFile];
    }
}

static int DOS2GetEffectiveFPS(void) {
    int target = (gDOS2TargetFPS > 0) ? gDOS2TargetFPS : 30;
    if (!gDOS2AutoThermalCap) return target;

    NSProcessInfoThermalState state = [[NSProcessInfo processInfo] thermalState];
    if (state != gLastThermalState) {
        gLastThermalState = state;
        const char *name = "Unknown";
        switch (state) {
            case NSProcessInfoThermalStateNominal:  name = "Nominal";  break;
            case NSProcessInfoThermalStateFair:     name = "Fair";     break;
            case NSProcessInfoThermalStateSerious:  name = "Serious";  break;
            case NSProcessInfoThermalStateCritical: name = "Critical"; break;
        }
        DOS2V310Log([NSString stringWithFormat:@"ThermalState -> %s (target=%d)", name, target]);
    }

    if (state == NSProcessInfoThermalStateCritical) {
        return (target > 20) ? 20 : target;
    }
    if (state == NSProcessInfoThermalStateSerious) {
        return (target > 24) ? 24 : target;
    }
    return target;
}

static id DOS2HookedNextDrawable(id self, SEL _cmd) {
    int fps = DOS2GetEffectiveFPS();
    if (fps > 0 && fps < 60) {
        CFTimeInterval targetDelta = 1.0 / (double)fps;
        CFTimeInterval now = CACurrentMediaTime();
        if (gLastFrameTS > 0) {
            CFTimeInterval elapsed = now - gLastFrameTS;
            if (elapsed < targetDelta) {
                CFTimeInterval sleepSec = targetDelta - elapsed;
                if (sleepSec > 0.060) sleepSec = 0.060; // Chặn trần 60ms tránh khựng lúc load
                usleep((useconds_t)(sleepSec * 1000000.0));
                now = CACurrentMediaTime();
            }
        }
        gLastFrameTS = now;
    }
    return ((id (*)(id, SEL))gOrigNextDrawable)(self, _cmd);
}

static void DOS2InstallV310Hooks(void) {
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        Class cls = [CAMetalLayer class];
        Method m = class_getInstanceMethod(cls, @selector(nextDrawable));
        if (m) {
            gOrigNextDrawable = method_setImplementation(m, (IMP)DOS2HookedNextDrawable);
            DOS2V310Log(@"Installed CAMetalLayer nextDrawable FPS limiter + thermalState cap");
        } else {
            DOS2V310Log(@"ERROR: CAMetalLayer nextDrawable not found");
        }
    });
}
