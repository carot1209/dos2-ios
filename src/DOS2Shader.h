#pragma once
// Giu lai cac shader game phai dich trong luc choi (muc "gfx_shader_cache").
//
// v3.24 gom tat ca vao MOT MTLBinaryArchive roi ghi de len file cu. Tren may that, ba phien deu hong: them mot shader dung chung
// mot nua (vertex hoac fragment) voi shader da co trong kho thi serializeToURL bao "missing 'vertex' stage in pipeline no. N",
// cac muc cu mat theo, va lan luu ke tiep ghi de file tot bang file gan rong (0.89 -> 0.05 MB).
// Ban nay: MOI SHADER MOT FILE trong <Documents>/dos2_pso, khong bao gio ghi them vao file da co. Mot shader luu loi thi chi mat
// chinh no. Chi luu shader ton tu gPsoMinMs tro len (cac shader 2-7 ms khong gay khung, luu chi ton cong).
//
// Khi tao shader: game goi newRenderPipelineStateWithDescriptor:error: cho shader khong co trong kho goc cua no. Neu ta co file
// cung ten hai nua thi thu truoc voi rieng kho cua ta va co FailOnBinaryArchiveMiss: co ket qua = TRUNG that su (iOS so ma may),
// khong co = dich binh thuong nhu cu. Nho vay log do duoc trung/truot va thoi gian lan dau so voi bay gio.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <os/lock.h>
#include <stdio.h>
#include <unistd.h>

#define kPsoFailMiss (1UL << 2)   // MTLPipelineOptionFailOnBinaryArchiveMiss
#define kPsoMaxFiles 300
#define kPsoVariants 8            // cung ten, cung cau hinh nhung khac ma may

@interface D2PsoGroup : NSObject { @public NSMutableArray *arch; unsigned firstMs; } @end
@implementation D2PsoGroup @end

static id<MTLDevice> gPsoDev;
static NSString *gPsoDir;
static dispatch_queue_t gPsoQ;
static NSDictionary<NSNumber *, D2PsoGroup *> *gPsoTab;   // bam ten hai nua -> cac kho; khong doi nua sau khi gPsoReady = 1
static int gPsoReady = 0;
static NSMutableSet<NSString *> *gPsoHave;                // ten file (bo phan ms) dang co; chi dung tren gPsoQ
static NSMutableSet<NSString *> *gPsoSeen;                // da xu ly trong phien nay
static os_unfair_lock gPsoLock = OS_UNFAIR_LOCK_INIT;
static IMP o_pso, o_psoOpt;
static BOOL gPsoOn = NO;
static double gPsoMinMs = 8.0;
static uint32_t gPsoHit = 0, gPsoMiss = 0, gPsoCompiled = 0, gPsoSaved = 0, gPsoBad = 0, gPsoLogged = 0, gPsoLast = 0;
static uint64_t gPsoHitUs = 0, gPsoCompileUs = 0;
static __thread int tPsoIn = 0;

static uint64_t PsoFnv(uint64_t h, const char *s) {
    for (; s && *s; s++) h = (h ^ (uint8_t)*s) * 0x100000001b3ULL;
    return (h ^ 0xff) * 0x100000001b3ULL;
}
static uint64_t PsoNames(MTLRenderPipelineDescriptor *d) {   // giong nhau giua cac phien; 0 = khong co ten
    NSString *vn = d.vertexFunction.name, *fn = d.fragmentFunction.name;
    if (!vn.length && !fn.length) return 0;
    return PsoFnv(PsoFnv(0xcbf29ce484222325ULL, vn.UTF8String), fn.UTF8String);
}
static NSString *PsoState(MTLRenderPipelineDescriptor *d) {
    NSMutableString *k = [NSMutableString stringWithFormat:@"d%lu|s%lu|sc%lu|a%d%d%d|t%lu",
                          (unsigned long)d.depthAttachmentPixelFormat, (unsigned long)d.stencilAttachmentPixelFormat,
                          (unsigned long)d.rasterSampleCount, d.alphaToCoverageEnabled ? 1 : 0, d.alphaToOneEnabled ? 1 : 0,
                          d.rasterizationEnabled ? 1 : 0, (unsigned long)d.inputPrimitiveTopology];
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
// Chay tren gPsoQ. Kho rieng, chi co dung mot shader; ghi ra .tmp roi doi ten nen game tat giua chung cung khong co file do dang.
static void PsoWriteOne(MTLRenderPipelineDescriptor *cp, uint64_t names, uint64_t state, unsigned ms) {
    if (gPsoHave.count >= kPsoMaxFiles) return;
    NSString *id0 = nil;
    for (unsigned v = 0; v < kPsoVariants && !id0; v++) {
        NSString *s = [NSString stringWithFormat:@"%016llx_%016llx_%u", names, state, v];
        if (![gPsoHave containsObject:s]) id0 = s;
    }
    if (!id0) return;
    NSString *path = [gPsoDir stringByAppendingPathComponent:[NSString stringWithFormat:@"%@_%u.metallib", id0, ms]];
    NSString *tmp = [path stringByAppendingString:@".tmp"];
    NSError *err = nil;
    tPsoIn++;
    id<MTLBinaryArchive> a = [gPsoDev newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:&err];
    BOOL ok = a && [a addRenderPipelineFunctionsWithDescriptor:cp error:&err] && [a serializeToURL:[NSURL fileURLWithPath:tmp] error:&err];
    tPsoIn--;
    if (ok && rename(tmp.fileSystemRepresentation, path.fileSystemRepresentation) == 0) {
        [gPsoHave addObject:id0];
        __atomic_add_fetch(&gPsoSaved, 1, __ATOMIC_RELAXED);
    } else {
        unlink(tmp.fileSystemRepresentation);
        if (__atomic_add_fetch(&gPsoBad, 1, __ATOMIC_RELAXED) <= 10)
            LogLine(@"SHADER: khong luu duoc %@ (cac shader khac khong anh huong): %@", cp.vertexFunction.name ?: @"-", err.localizedDescription ?: @"rename");
    }
}
static void PsoSave(MTLRenderPipelineDescriptor *pd, double ms) {
    uint64_t names = PsoNames(pd);
    if (!names || !gPsoQ) return;
    NSString *state = PsoState(pd);
    NSString *key = [NSString stringWithFormat:@"%p|%p|%@", (__bridge void *)pd.vertexFunction, (__bridge void *)pd.fragmentFunction, state];
    os_unfair_lock_lock(&gPsoLock);
    BOOL isNew = ![gPsoSeen containsObject:key];
    if (isNew) [gPsoSeen addObject:key];
    os_unfair_lock_unlock(&gPsoLock);
    if (!isNew) return;
    if (__atomic_add_fetch(&gPsoLogged, 1, __ATOMIC_RELAXED) <= 200)
        LogLine(@"SHADER: moi %@ / %@ (%.1f ms)", pd.vertexFunction.name ?: @"-", pd.fragmentFunction.name ?: @"-", ms);
    MTLRenderPipelineDescriptor *cp = [pd copy];
    cp.binaryArchives = nil;
    uint64_t sh = PsoFnv(0xcbf29ce484222325ULL, state.UTF8String);
    dispatch_async(gPsoQ, ^{
        @autoreleasepool { @try { PsoWriteOne(cp, names, sh, (unsigned)(ms + 0.5)); } @catch (NSException *ex) { tPsoIn = 0; __atomic_add_fetch(&gPsoBad, 1, __ATOMIC_RELAXED); LogLine(@"SHADER: loi luu: %@", ex.reason); } }
    });
}
typedef void *(*PsoOptFn)(void *, SEL, void *, NSUInteger, void **, void **);
typedef void *(*PsoFn)(void *, SEL, void *, void **);
static void *PsoFromStore(void *d, void *desc, NSUInteger opt, void **refl) {
    if (!o_psoOpt || !__atomic_load_n(&gPsoReady, __ATOMIC_ACQUIRE) || !gPsoTab.count) return NULL;
    MTLRenderPipelineDescriptor *pd = (__bridge MTLRenderPipelineDescriptor *)desc;
    D2PsoGroup *g = gPsoTab[@(PsoNames(pd))];
    if (!g) return NULL;
    NSArray *old = pd.binaryArchives;
    pd.binaryArchives = g->arch;
    double t0 = CACurrentMediaTime();
    tPsoIn++;
    void *res = ((PsoOptFn)o_psoOpt)(d, sel_registerName("newRenderPipelineStateWithDescriptor:options:reflection:error:"), desc, opt | kPsoFailMiss, refl, NULL);
    tPsoIn--;
    double ms = (CACurrentMediaTime() - t0) * 1000.0;
    pd.binaryArchives = old;
    if (!res) { __atomic_add_fetch(&gPsoMiss, 1, __ATOMIC_RELAXED); return NULL; }
    __atomic_add_fetch(&gPsoHitUs, (uint64_t)(ms * 1000.0), __ATOMIC_RELAXED);
    if (__atomic_add_fetch(&gPsoHit, 1, __ATOMIC_RELAXED) <= 60)
        LogLine(@"SHADER: lay tu kho %@ (lan dau %u ms, nay %.1f ms)", pd.vertexFunction.name ?: @"-", g->firstMs, ms);
    return res;
}
static void *PsoMake(void *d, SEL s, void *desc, NSUInteger opt, void **refl, void **err, BOOL hasOpt) {
    if (hasOpt && (opt & kPsoFailMiss)) {                 // game chi hoi kho goc cua no: hoi kho goc truoc, khong co moi den kho cua ta
        tPsoIn++;
        void *r = ((PsoOptFn)o_psoOpt)(d, s, desc, opt, refl, err);
        tPsoIn--;
        if (r) return r;
        r = PsoFromStore(d, desc, opt, refl);
        if (r && err) *err = NULL;                        // game coi "co loi" la hong du da co ket qua
        return r;
    }
    void *res = PsoFromStore(d, desc, opt, refl);
    if (res) return res;
    double t0 = CACurrentMediaTime();
    tPsoIn++;
    res = hasOpt ? ((PsoOptFn)o_psoOpt)(d, s, desc, opt, refl, err) : ((PsoFn)o_pso)(d, s, desc, err);
    tPsoIn--;
    double ms = (CACurrentMediaTime() - t0) * 1000.0;
    if (res && ms >= gPsoMinMs) {
        __atomic_add_fetch(&gPsoCompiled, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&gPsoCompileUs, (uint64_t)(ms * 1000.0), __ATOMIC_RELAXED);
        PsoSave((__bridge MTLRenderPipelineDescriptor *)desc, ms);
    }
    return res;
}
static void *h_psoOpt(void *d, SEL s, void *desc, NSUInteger opt, void **refl, void **err) {
    if (!gPsoOn || tPsoIn > 0 || !desc) return ((PsoOptFn)o_psoOpt)(d, s, desc, opt, refl, err);
    return PsoMake(d, s, desc, opt, refl, err, YES);
}
static void *h_pso(void *d, SEL s, void *desc, void **err) {
    if (!gPsoOn || tPsoIn > 0 || !desc) return ((PsoFn)o_pso)(d, s, desc, err);
    return PsoMake(d, s, desc, 0, NULL, err, NO);
}
static void ShaderFlushNow(void) { if (gPsoQ) dispatch_sync(gPsoQ, ^{ }); }   // cho het viec nen (dung trong bai thu)
static void ShaderTick10(void) {
    if (!gPsoOn) return;
    uint32_t h = __atomic_load_n(&gPsoHit, __ATOMIC_RELAXED), m = __atomic_load_n(&gPsoMiss, __ATOMIC_RELAXED);
    uint32_t c = __atomic_load_n(&gPsoCompiled, __ATOMIC_RELAXED), s = __atomic_load_n(&gPsoSaved, __ATOMIC_RELAXED);
    if (h + m + c + s == gPsoLast) return;
    gPsoLast = h + m + c + s;
    LogLine(@"SHADER 10s: tu dau phien: lay tu kho %u (%.0f ms), kho khong khop %u, dich moi %u (%.0f ms), da luu %u, luu loi %u", h,
            (double)__atomic_load_n(&gPsoHitUs, __ATOMIC_RELAXED) / 1000.0, m, c, (double)__atomic_load_n(&gPsoCompileUs, __ATOMIC_RELAXED) / 1000.0, s, gPsoBad);
}
static void PsoLoadDir(BOOL keep) {                       // tren gPsoQ; keep = NO: iOS hoac game da doi ban, bo het
    NSFileManager *fm = [NSFileManager defaultManager];
    NSMutableDictionary<NSNumber *, D2PsoGroup *> *tab = [NSMutableDictionary dictionary];
    unsigned n = 0, bad = 0; unsigned long long bytes = 0;
    double t0 = CACurrentMediaTime();
    for (NSString *f in [fm contentsOfDirectoryAtPath:gPsoDir error:nil]) {
        if ([f isEqualToString:@"ver.txt"]) continue;
        NSString *p = [gPsoDir stringByAppendingPathComponent:f];
        unsigned long long names = 0, state = 0; unsigned v = 0, ms = 0;
        id a = nil;
        if (keep && [f hasSuffix:@".metallib"] && sscanf(f.UTF8String, "%16llx_%16llx_%u_%u", &names, &state, &v, &ms) == 4) {
            MTLBinaryArchiveDescriptor *ad = [MTLBinaryArchiveDescriptor new];
            ad.url = [NSURL fileURLWithPath:p];
            tPsoIn++;
            a = [gPsoDev newBinaryArchiveWithDescriptor:ad error:nil];
            tPsoIn--;
        }
        if (!a) { unlink(p.fileSystemRepresentation); bad++; continue; }
        D2PsoGroup *g = tab[@(names)];
        if (!g) { g = [D2PsoGroup new]; g->arch = [NSMutableArray array]; tab[@(names)] = g; }
        [g->arch addObject:a];
        g->firstMs = MAX(g->firstMs, ms);
        [gPsoHave addObject:[NSString stringWithFormat:@"%016llx_%016llx_%u", names, state, v]];
        bytes += [[fm attributesOfItemAtPath:p error:nil][NSFileSize] unsignedLongLongValue];
        n++;
    }
    gPsoTab = tab;
    __atomic_store_n(&gPsoReady, 1, __ATOMIC_RELEASE);
    LogLine(@"SHADER: kho co %u shader (%.2f MB, mo mat %.0f ms), bo %u file", n, bytes / 1048576.0, (CACurrentMediaTime() - t0) * 1000.0, bad);
}
static void InstallShaderCache(NSString *docs) {
    if (!docs) return;
    id (*mk)(void) = (id (*)(void))dlsym(RTLD_DEFAULT, "MTLCreateSystemDefaultDevice");
    if (!gPsoDev) gPsoDev = mk ? mk() : nil;
    if (!gPsoDev) { LogLine(@"SHADER: khong co thiet bi Metal"); return; }
    if (!gPsoQ) gPsoQ = dispatch_queue_create("dos2odr.pso", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    ShaderFlushNow();
    __atomic_store_n(&gPsoReady, 0, __ATOMIC_RELEASE);
    gPsoHave = [NSMutableSet set]; gPsoSeen = [NSMutableSet set];
    gPsoHit = gPsoMiss = gPsoCompiled = gPsoSaved = gPsoBad = gPsoLogged = gPsoLast = 0;
    gPsoHitUs = gPsoCompileUs = 0;

    NSFileManager *fm = [NSFileManager defaultManager];
    for (NSString *f in @[@"dos2_pso_cache.metallib", @"dos2_pso_cache.metallib.tmp", @"dos2_pso_cache.ver"])   // kho gop cua v3.24
        unlink([docs stringByAppendingPathComponent:f].fileSystemRepresentation);
    gPsoDir = [docs stringByAppendingPathComponent:@"dos2_pso"];
    if (![fm createDirectoryAtPath:gPsoDir withIntermediateDirectories:YES attributes:nil error:nil]) { LogLine(@"SHADER: khong tao duoc thu muc kho"); return; }
    NSString *vp = [gPsoDir stringByAppendingPathComponent:@"ver.txt"];
    NSString *ver = [NSString stringWithFormat:@"%@|%@|%@", [NSProcessInfo processInfo].operatingSystemVersionString ?: @"os",
                     [NSBundle mainBundle].infoDictionary[@"CFBundleVersion"] ?: @"0", gPsoDev.name ?: @"gpu"];
    BOOL keep = [[NSString stringWithContentsOfFile:vp encoding:NSUTF8StringEncoding error:nil] isEqualToString:ver];
    if (!keep) [ver writeToFile:vp atomically:YES encoding:NSUTF8StringEncoding error:nil];
    dispatch_async(gPsoQ, ^{ @autoreleasepool { @try { PsoLoadDir(keep); } @catch (NSException *ex) { LogLine(@"SHADER: loi mo kho: %@", ex.reason); } } });

    if (!o_pso) {
        Class c = object_getClass(gPsoDev);
        Method m1 = class_getInstanceMethod(c, sel_registerName("newRenderPipelineStateWithDescriptor:error:"));
        Method m2 = class_getInstanceMethod(c, sel_registerName("newRenderPipelineStateWithDescriptor:options:reflection:error:"));
        if (m1 && m2) {
            o_psoOpt = method_getImplementation(m2);      // truoc: h_pso can san ham nay
            o_pso = method_getImplementation(m1);
            method_setImplementation(m2, (IMP)h_psoOpt);
            method_setImplementation(m1, (IMP)h_pso);
        }
    }
    gPsoOn = o_pso != NULL;
}
