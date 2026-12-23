#pragma once
// v3.24 (Dot 1 - muc 1.5): giu lai cac shader/pipeline bi miss trong luc choi (bat/tat bang muc "gfx_shader_cache").
//
// Dich nguoc 0x100b2f4ac:
//  - Game dung san MTLBinaryArchive ([device+0x958]) cho 3.970 .pso luc khoi dong, goi newRenderPipelineState... voi
//    options=4 (MTLPipelineOptionFailOnBinaryArchiveMiss). Khi miss, game goi lai lan 2 khong co co 4 de dich tu dau
//    (ton 50-500 ms gay khung) nhung KHONG them vao archive va KHONG luu lai xuong dia.
// Cach lam:
//  - Mo mot MTLBinaryArchive bo sung rieng tai <Documents>/dos2_pso_cache.metallib (khong dung vao archive goc cua game,
//    khong lam cham buoc "Metal Shader Cache" luc mo game).
//  - gPsoRead chi DOC trong suot phien (khong khoa luong ve). Gan them gPsoRead vao desc.binaryArchives truoc khi tao pipeline.
//  - Khi co pipeline dich moi (sau miss hoac >= 2 ms), copy descriptor day sang hang doi nen (QOS_CLASS_UTILITY) them vao
//    gPsoWrite roi gom dot serializeToURL: ra file .tmp va rename() atomic.
//  - Kem file .ver (OS version + app build): neu nang cap iOS thi tu bo cache cu, khong bao gio crash.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <os/lock.h>
#include <stdio.h>

#define kPsoFailMiss (1UL << 2)   // MTLPipelineOptionFailOnBinaryArchiveMiss

static id<MTLDevice> gPsoDev;
static id gPsoRead;               // id<MTLBinaryArchive> chi doc (ios 14+ / macos 11+)
static id gPsoWrite;              // id<MTLBinaryArchive> chi dung tren gPsoQ
static NSString *gPsoPath, *gPsoVerPath, *gPsoVerStr;
static dispatch_queue_t gPsoQ;
static NSMutableSet<NSString *> *gPsoSeen;
static os_unfair_lock gPsoLock = OS_UNFAIR_LOCK_INIT;
static IMP o_pso, o_psoOpt;
static BOOL gPsoOn = NO, gPsoDirty = NO;
static double gPsoFlushDelay = 3.0;
static uint32_t gPsoFlushGen = 0;
static uint32_t gPsoMiss = 0, gPsoCompiled = 0, gPsoSaved = 0, gPsoHitExtra = 0, gPsoLogged = 0;
static uint32_t gPsoLastH = 0, gPsoLastM = 0, gPsoLastS = 0;
static uint64_t gPsoCompileUs = 0;
static __thread int tPsoIn = 0;
static __thread BOOL tPsoMissed = NO;

static NSString *PsoBuildVersion(void) {
    NSString *osv = [NSProcessInfo processInfo].operatingSystemVersionString ?: @"os";
    NSString *app = [NSBundle mainBundle].infoDictionary[@"CFBundleVersion"] ?: @"0";
    NSString *gpu = gPsoDev.name ?: @"gpu";
    return [NSString stringWithFormat:@"%@|%@|%@", osv, app, gpu];
}
static NSString *PsoDescKey(MTLRenderPipelineDescriptor *d) {
    NSString *vn = d.vertexFunction.name, *fn = d.fragmentFunction.name;
    if (!vn.length && !fn.length) return nil;
    NSMutableString *k = [NSMutableString stringWithFormat:@"%@:%p|%@:%p|d%lu|s%lu|sc%lu|a%d%d%d|t%lu",
                          vn ?: @"", (__bridge void *)d.vertexFunction,
                          fn ?: @"", (__bridge void *)d.fragmentFunction,
                          (unsigned long)d.depthAttachmentPixelFormat,
                          (unsigned long)d.stencilAttachmentPixelFormat,
                          (unsigned long)d.rasterSampleCount,
                          d.alphaToCoverageEnabled ? 1 : 0, d.alphaToOneEnabled ? 1 : 0, d.rasterizationEnabled ? 1 : 0,
                          (unsigned long)d.inputPrimitiveTopology];
    for (NSUInteger i = 0; i < 8; i++) {
        MTLRenderPipelineColorAttachmentDescriptor *c = d.colorAttachments[i];
        if (!c || c.pixelFormat == MTLPixelFormatInvalid) continue;
        [k appendFormat:@"|c%lu:%lu:%d:%lu:%lu:%lu:%lu:%lu:%lu:%lu",
         (unsigned long)i, (unsigned long)c.pixelFormat, c.blendingEnabled ? 1 : 0,
         (unsigned long)c.sourceRGBBlendFactor, (unsigned long)c.destinationRGBBlendFactor,
         (unsigned long)c.rgbBlendOperation, (unsigned long)c.sourceAlphaBlendFactor,
         (unsigned long)c.destinationAlphaBlendFactor, (unsigned long)c.alphaBlendOperation,
         (unsigned long)c.writeMask];
    }
    MTLVertexDescriptor *vd = d.vertexDescriptor;
    if (vd) {
        for (NSUInteger i = 0; i < 31; i++) {
            MTLVertexAttributeDescriptor *a = vd.attributes[i];
            if (a && a.format != MTLVertexFormatInvalid)
                [k appendFormat:@"|va%lu:%lu:%lu:%lu", (unsigned long)i, (unsigned long)a.format, (unsigned long)a.offset, (unsigned long)a.bufferIndex];
        }
        for (NSUInteger i = 0; i < 31; i++) {
            MTLVertexBufferLayoutDescriptor *l = vd.layouts[i];
            if (l && l.stride > 0)
                [k appendFormat:@"|vl%lu:%lu:%lu:%lu", (unsigned long)i, (unsigned long)l.stride, (unsigned long)l.stepFunction, (unsigned long)l.stepRate];
        }
    }
    return k;
}
static void PsoSerializeLocked(void) {
    if (@available(iOS 14.0, macOS 11.0, *)) {
        if (!gPsoWrite || !gPsoPath || !gPsoDirty) return;
        NSString *tmp = [gPsoPath stringByAppendingString:@".tmp"];
        NSURL *u = [NSURL fileURLWithPath:tmp];
        NSError *err = nil;
        tPsoIn++;
        BOOL ok = [(id<MTLBinaryArchive>)gPsoWrite serializeToURL:u error:&err];
        tPsoIn--;
        if (ok && rename(tmp.fileSystemRepresentation, gPsoPath.fileSystemRepresentation) == 0) {
            gPsoDirty = NO;
            [gPsoVerStr writeToFile:gPsoVerPath atomically:YES encoding:NSUTF8StringEncoding error:nil];
            unsigned long long sz = [[[NSFileManager defaultManager] attributesOfItemAtPath:gPsoPath error:nil][NSFileSize] unsignedLongLongValue];
            LogLine(@"SHADER: da luu cache %.2f MB (tong them %u, miss %u, hit %u)", sz / 1048576.0, gPsoSaved, gPsoMiss, gPsoHitExtra);
        } else {
            unlink(tmp.fileSystemRepresentation);
            LogLine(@"SHADER: luu cache loi: %@", err.localizedDescription ?: @"rename");
        }
    }
}
static void PsoEnqueueSave(MTLRenderPipelineDescriptor *pd, double dtMs, BOOL afterMiss) {
    if (!gPsoOn || !gPsoQ) return;
    if (@available(iOS 14.0, macOS 11.0, *)) {
        NSString *key = PsoDescKey(pd);
        if (!key) return;
        BOOL isNew = NO;
        os_unfair_lock_lock(&gPsoLock);
        if (![gPsoSeen containsObject:key]) { [gPsoSeen addObject:key]; isNew = YES; }
        os_unfair_lock_unlock(&gPsoLock);
        if (!isNew) return;
        uint32_t lg = __atomic_add_fetch(&gPsoLogged, 1, __ATOMIC_RELAXED);
        if (lg <= 30 || dtMs >= 10.0) {
            LogLine(@"SHADER: moi %@ / %@ (%.1f ms%s)", pd.vertexFunction.name ?: @"-", pd.fragmentFunction.name ?: @"-", dtMs, afterMiss ? ", sau miss" : "");
        }
        MTLRenderPipelineDescriptor *cp = [pd copy];
        cp.binaryArchives = nil;
        dispatch_async(gPsoQ, ^{
            @autoreleasepool { @try {
                if (!gPsoWrite) {
                    Class cls = NSClassFromString(@"MTLBinaryArchiveDescriptor");
                    MTLBinaryArchiveDescriptor *ad = cls ? [cls new] : nil;
                    if (!ad) return;
                    if ([[NSFileManager defaultManager] fileExistsAtPath:gPsoPath])
                        ad.url = [NSURL fileURLWithPath:gPsoPath];
                    NSError *e = nil;
                    tPsoIn++;
                    gPsoWrite = [gPsoDev newBinaryArchiveWithDescriptor:ad error:&e];
                    if (!gPsoWrite && ad.url) { ad.url = nil; gPsoWrite = [gPsoDev newBinaryArchiveWithDescriptor:ad error:nil]; }
                    tPsoIn--;
                }
                if (!gPsoWrite) return;
                NSError *err = nil;
                tPsoIn++;
                BOOL added = [(id<MTLBinaryArchive>)gPsoWrite addRenderPipelineFunctionsWithDescriptor:cp error:&err];
                tPsoIn--;
                if (!added) return;
                __atomic_add_fetch(&gPsoSaved, 1, __ATOMIC_RELAXED);
                gPsoDirty = YES;
                uint32_t gen = ++gPsoFlushGen;
                int64_t ns = (int64_t)(gPsoFlushDelay * (double)NSEC_PER_SEC);
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, ns), gPsoQ, ^{
                    if (gPsoFlushGen == gen) PsoSerializeLocked();
                });
            } @catch (NSException *ex) { } }
        });
    }
}
static void ShaderFlushNow(void) {
    if (!gPsoOn || !gPsoQ) return;
    dispatch_sync(gPsoQ, ^{
        if (gPsoDirty) { gPsoFlushGen++; PsoSerializeLocked(); }
    });
}
static void ShaderFlushAsync(void) {
    if (!gPsoOn || !gPsoQ) return;
    dispatch_async(gPsoQ, ^{
        if (gPsoDirty) { gPsoFlushGen++; PsoSerializeLocked(); }
    });
}
static NSArray *PsoAttachArchive(MTLRenderPipelineDescriptor *pd, BOOL *attached) {
    *attached = NO;
    if (!gPsoRead) return nil;
    if (@available(iOS 14.0, macOS 11.0, *)) {
        NSArray *old = pd.binaryArchives;
        if (old && [old containsObject:gPsoRead]) return old;
        pd.binaryArchives = old.count ? [old arrayByAddingObject:gPsoRead] : @[gPsoRead];
        *attached = YES;
        return old;
    }
    return nil;
}
static void PsoRestoreArchive(MTLRenderPipelineDescriptor *pd, NSArray *old, BOOL attached) {
    if (!attached) return;
    if (@available(iOS 14.0, macOS 11.0, *)) pd.binaryArchives = old;
}
static void *h_psoOpt(void *d, SEL s, void *desc, NSUInteger opt, void **refl, void **err) {
    typedef void *(*Fn)(void *, SEL, void *, NSUInteger, void **, void **);
    if (!gPsoOn || tPsoIn > 0 || !desc) return ((Fn)o_psoOpt)(d, s, desc, opt, refl, err);
    MTLRenderPipelineDescriptor *pd = (__bridge MTLRenderPipelineDescriptor *)desc;
    BOOL att = NO;
    NSArray *old = PsoAttachArchive(pd, &att);
    double t0 = CACurrentMediaTime();
    tPsoIn++;
    void *res = ((Fn)o_psoOpt)(d, s, desc, opt, refl, err);
    tPsoIn--;
    double dtMs = (CACurrentMediaTime() - t0) * 1000.0;
    PsoRestoreArchive(pd, old, att);
    if (opt & kPsoFailMiss) {
        if (!res) {
            tPsoMissed = YES;
            __atomic_add_fetch(&gPsoMiss, 1, __ATOMIC_RELAXED);
        } else {
            tPsoMissed = NO;
            if (att) __atomic_add_fetch(&gPsoHitExtra, 1, __ATOMIC_RELAXED);
        }
    } else if (res) {
        BOOL am = tPsoMissed; tPsoMissed = NO;
        if (am || dtMs >= 2.0) {
            __atomic_add_fetch(&gPsoCompiled, 1, __ATOMIC_RELAXED);
            __atomic_add_fetch(&gPsoCompileUs, (uint64_t)(dtMs * 1000.0), __ATOMIC_RELAXED);
            PsoEnqueueSave(pd, dtMs, am);
        }
    }
    return res;
}
static void *h_pso(void *d, SEL s, void *desc, void **err) {
    typedef void *(*Fn)(void *, SEL, void *, void **);
    if (!gPsoOn || tPsoIn > 0 || !desc) return ((Fn)o_pso)(d, s, desc, err);
    MTLRenderPipelineDescriptor *pd = (__bridge MTLRenderPipelineDescriptor *)desc;
    BOOL att = NO;
    NSArray *old = PsoAttachArchive(pd, &att);
    double t0 = CACurrentMediaTime();
    tPsoIn++;
    void *res = ((Fn)o_pso)(d, s, desc, err);
    tPsoIn--;
    double dtMs = (CACurrentMediaTime() - t0) * 1000.0;
    PsoRestoreArchive(pd, old, att);
    if (res) {
        BOOL am = tPsoMissed; tPsoMissed = NO;
        if (am || dtMs >= 2.0) {
            __atomic_add_fetch(&gPsoCompiled, 1, __ATOMIC_RELAXED);
            __atomic_add_fetch(&gPsoCompileUs, (uint64_t)(dtMs * 1000.0), __ATOMIC_RELAXED);
            PsoEnqueueSave(pd, dtMs, am);
        }
    }
    return res;
}
static void ShaderTick10(void) {
    if (!gPsoOn) return;
    uint32_t h = __atomic_load_n(&gPsoHitExtra, __ATOMIC_RELAXED);
    uint32_t m = __atomic_load_n(&gPsoMiss, __ATOMIC_RELAXED);
    uint32_t s = __atomic_load_n(&gPsoSaved, __ATOMIC_RELAXED);
    if (h != gPsoLastH || m != gPsoLastM || s != gPsoLastS) {
        gPsoLastH = h; gPsoLastM = m; gPsoLastS = s;
        double ms = (double)__atomic_load_n(&gPsoCompileUs, __ATOMIC_RELAXED) / 1000.0;
        LogLine(@"SHADER 10s: hit_cache=%u miss=%u dich_moi=%u (%.0f ms) da_luu=%u", h, m, gPsoCompiled, ms, s);
    }
}
static void InstallShaderCache(NSString *docs) {
    if (!docs) return;
    if (@available(iOS 14.0, macOS 11.0, *)) {
        id (*mk)(void) = (id (*)(void))dlsym(RTLD_DEFAULT, "MTLCreateSystemDefaultDevice");
        gPsoDev = mk ? mk() : nil;
        if (!gPsoDev) { LogLine(@"SHADER: khong co thiet bi Metal"); return; }
        if (!gPsoQ) gPsoQ = dispatch_queue_create("dos2odr.pso", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
        dispatch_sync(gPsoQ, ^{ gPsoWrite = nil; gPsoDirty = NO; gPsoFlushGen++; });
        gPsoPath = [docs stringByAppendingPathComponent:@"dos2_pso_cache.metallib"];
        gPsoVerPath = [docs stringByAppendingPathComponent:@"dos2_pso_cache.ver"];
        gPsoVerStr = PsoBuildVersion();
        gPsoRead = nil;
        gPsoSeen = [NSMutableSet set];
        gPsoMiss = gPsoCompiled = gPsoSaved = gPsoHitExtra = gPsoLogged = 0;
        gPsoLastH = gPsoLastM = gPsoLastS = 0; gPsoCompileUs = 0;

        NSFileManager *fm = [NSFileManager defaultManager];
        if ([fm fileExistsAtPath:gPsoPath]) {
            NSString *oldVer = [NSString stringWithContentsOfFile:gPsoVerPath encoding:NSUTF8StringEncoding error:nil];
            if (![oldVer isEqualToString:gPsoVerStr]) {
                [fm removeItemAtPath:gPsoPath error:nil];
                [fm removeItemAtPath:gPsoVerPath error:nil];
                LogLine(@"SHADER: doi phien ban he thong, xoa cache cu");
            } else {
                Class cls = NSClassFromString(@"MTLBinaryArchiveDescriptor");
                MTLBinaryArchiveDescriptor *ad = cls ? [cls new] : nil;
                if (ad) ad.url = [NSURL fileURLWithPath:gPsoPath];
                NSError *err = nil;
                tPsoIn++;
                gPsoRead = ad ? [gPsoDev newBinaryArchiveWithDescriptor:ad error:&err] : nil;
                tPsoIn--;
                if (!gPsoRead) {
                    [fm removeItemAtPath:gPsoPath error:nil];
                    LogLine(@"SHADER: cache cu hong (%@), da xoa", err.localizedDescription);
                } else {
                    unsigned long long sz = [[fm attributesOfItemAtPath:gPsoPath error:nil][NSFileSize] unsignedLongLongValue];
                    LogLine(@"SHADER: da nap cache bo sung %.2f MB", sz / 1048576.0);
                }
            }
        } else {
            LogLine(@"SHADER: chua co cache bo sung, se luu dan cac shader moi");
        }
        if (!o_pso) {
            Class c = object_getClass(gPsoDev);
            Method m1 = class_getInstanceMethod(c, sel_registerName("newRenderPipelineStateWithDescriptor:error:"));
            Method m2 = class_getInstanceMethod(c, sel_registerName("newRenderPipelineStateWithDescriptor:options:reflection:error:"));
            if (m1) { o_pso = method_getImplementation(m1); method_setImplementation(m1, (IMP)h_pso); }
            if (m2) { o_psoOpt = method_getImplementation(m2); method_setImplementation(m2, (IMP)h_psoOpt); }
        }
        gPsoOn = (o_pso != NULL || o_psoOpt != NULL);
    }
}
