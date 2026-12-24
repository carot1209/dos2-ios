// Chay tren macOS cua GitHub Actions: thu Dot 1 (v3.24) bang Metal that:
//  - 1.4: thu nho kho placement (90,3 -> 40 MB + du phong device), kho shared (54 MB -> khoi 8 MB), kho texture nho (48 -> 24 MB), kho GDraw (8 -> 2 MB).
//  - 1.5: kho shader, moi shader mot file (shader dung chung mot nua, luu loi, file hong, doi ban iOS).
//  - Hop huong dan: con tro cu sau khi mang thong diep doi cho (loi vang 24/12/2026).
//  - 1.7: bat co 0x2 cho goi thuong, khong dung goi nen lien khoi, va khong xung dot voi DOS2Movie.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <os/proc.h>
#include <sys/mman.h>
#include <sys/stat.h>
#define os_proc_available_memory() ((size_t)1 << 30)
static NSMutableString *gOut;
static void LogLine(NSString *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    NSString *s = [[NSString alloc] initWithFormat:fmt arguments:ap];
    va_end(ap);
    @synchronized (gOut) { [gOut appendFormat:@"%@\n", s]; }
    printf("  log: %s\n", s.UTF8String); fflush(stdout);
}
#pragma clang diagnostic ignored "-Wunused-function"
#include "DOS2Mem.h"
#include "DOS2Shader.h"
#include "DOS2Movie.h"
#include "DOS2Tutorial.h"
#include "DOS2Stable.h"

static int gBad = 0;
#define CHECK(c, ...) do { BOOL ok_ = (c); printf("%s ", ok_ ? "DAT " : "HONG"); printf(__VA_ARGS__); puts(""); fflush(stdout); if (!ok_) gBad++; } while (0)

static void *EHeap(void *dev, void *desc) { return ((void *(*)(void *, SEL, void *))(void *)objc_msgSend)(dev, sel_registerName("newHeapWithDescriptor:"), desc); }
static void *EBuf(void *heap, size_t n, size_t opt) { return ((void *(*)(void *, SEL, size_t, size_t))(void *)objc_msgSend)(heap, sel_registerName("newBufferWithLength:options:"), n, opt); }
static void *ETexOff(void *heap, void *desc, size_t off) { return ((void *(*)(void *, SEL, void *, size_t))(void *)objc_msgSend)(heap, sel_registerName("newTextureWithDescriptor:offset:"), desc, off); }
static void ERel(void *o) { ((void (*)(void *, SEL))(void *)objc_msgSend)(o, sel_registerName("release")); }

static uint8_t *At(uint64_t va) { return (uint8_t *)(va + gSlide); }

static void *tObj; static float tDt;
static void t_tick(void *o, float dt) { tObj = o; tDt = dt; }
static void *t_player(void *o, void *a, void *b, void *c) { (void)o; return (void *)((uintptr_t)a + (uintptr_t)b + (uintptr_t)c); }

int main(void) {
    @autoreleasepool {
        gOut = [NSMutableString string];
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        if (!dev) { puts("HONG may thu khong co Metal"); return 1; }
        id<MTLCommandQueue> q = [dev newCommandQueue];

        // Vung nho gia cho con tro placement 0x101eee3f0 va PakMgr 0x101d98678
        void *vm = mmap(NULL, 0x2000000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        intptr_t fakeSlide = (intptr_t)vm - 0x100000000L;
        gSlide = _dyld_get_image_vmaddr_slide(0);
        gEngineOK = YES;

        // ==================== 1.4: THU NHO 4 KHO RAM GPU ====================
        InstallHeapHooks(YES, YES);
        InstallMetalHooks();
        gMemOn = YES;
        double baseMB = MB(dev.currentAllocatedSize);

        // (a) Kho Placement 90,3 MB -> 40 MB + du phong sang device khi vuot
        MTLHeapDescriptor *pd = [MTLHeapDescriptor new];
        pd.size = kPlaceHeapSize;
        pd.storageMode = MTLStorageModePrivate;
        pd.type = MTLHeapTypePlacement;
        void *pHeap = EHeap((__bridge void *)dev, (__bridge void *)pd);
        CHECK(pHeap && object_getClass((__bridge id)pHeap) == [DOS2PlaceHeap class], "1.4a: kho placement 90,3 MB da duoc boc");
        DOS2PlaceHeap *ph = gPlaceHeap;
        CHECK(ph && ph.size <= (42u << 20) && ph.size >= (38u << 20), "1.4a: kho placement that chi %.1f MB (ban goc 90,3)", MB(ph.size));

        // Dat 12 anh dich 1024x1024 BGRA8 (~4 MB moi anh = 48 MB > 40 MB -> 10 trong kho, 2+ du phong)
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:1024 height:1024 mipmapped:NO];
        td.storageMode = MTLStorageModePrivate;
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        MTLSizeAndAlign tsa = [dev heapTextureSizeAndAlignWithDescriptor:td];
        void *texs[14] = {0};
        NSUInteger off = 0;
        int texOk = 0;
        for (int i = 0; i < 14; i++) {
            off = (off + tsa.align - 1) & ~(tsa.align - 1);
            texs[i] = ETexOff(pHeap, (__bridge void *)td, off);
            if (texs[i]) texOk++;
            off += tsa.size;
        }
        uint64_t fakePtr = off;
        gPlacePtrAddr = &fakePtr;
        NSUInteger hi = 0, fbB = 0, rs = 0; unsigned inC = 0, fbC = 0;
        [ph statsHigh:&hi inHeap:&inC fallback:&fbC fbBytes:&fbB realSize:&rs];
        CHECK(texOk == 14 && inC >= 6 && fbC >= 2, "1.4a: tao du 14 anh dich (%u trong kho, %u du phong sang device)", inC, fbC);

        // Ve thu vao ca anh trong kho lan anh du phong (cuoi cung) de kiem khong loi Metal
        for (int idx = 0; idx < 2; idx++) {
            id<MTLTexture> rt = (__bridge id<MTLTexture>)texs[idx == 0 ? 0 : 13];
            MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
            rp.colorAttachments[0].texture = rt;
            rp.colorAttachments[0].loadAction = MTLLoadActionClear;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            rp.colorAttachments[0].clearColor = MTLClearColorMake(0.25, 0.5, 0.75, 1.0);
            id<MTLCommandBuffer> cb = [q commandBuffer];
            id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
            [enc endEncoding];
            id<MTLBuffer> readback = [dev newBufferWithLength:4 options:MTLResourceStorageModeShared];
            id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
            [blit copyFromTexture:rt sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(1, 1, 1) toBuffer:readback destinationOffset:0 destinationBytesPerRow:4 destinationBytesPerImage:4];
            [blit endEncoding];
            [cb commit]; [cb waitUntilCompleted];
            uint8_t *px = (uint8_t *)readback.contents;
            CHECK(cb.status == MTLCommandBufferStatusCompleted && px[2] > 50 && px[1] > 110 && px[0] > 170,
                  "1.4a: ve + doc lai anh %s dung mau (BGRA=%u,%u,%u,%u)", idx == 0 ? "trong kho" : "du phong", px[0], px[1], px[2], px[3]);
        }
        LogPlaceHeapStat();
        CHECK(gMemKindLive[MK_HEAP] >= (38u << 20), "1.4a: kho placement that da duoc DOS2Mem theo doi (%.1f MB)", MB(gMemKindLive[MK_HEAP]));
        for (int i = 0; i < 14; i++) if (texs[i]) ERel(texs[i]);
        ERel(pHeap);

        // (b) Kho Texture nho 48 MB -> 24 MB
        MTLHeapDescriptor *sd = [MTLHeapDescriptor new];
        sd.size = kSmallTexSize; sd.storageMode = MTLStorageModePrivate; sd.type = MTLHeapTypeAutomatic;
        void *sHeap = EHeap((__bridge void *)dev, (__bridge void *)sd);
        CHECK(sHeap && object_getClass((__bridge id)sHeap) != [DOS2HeapPool class] && ((__bridge id<MTLHeap>)sHeap).size <= (26u << 20),
              "1.4b: kho texture nho thu con %.1f MB (ban goc 48)", MB(((__bridge id<MTLHeap>)sHeap).size));
        ERel(sHeap);

        // (c) Kho Shared 54 MB -> DOS2HeapPool tung khoi 8 MB (khong bi thu nham thanh 2 MB!)
        MTLHeapDescriptor *shd = [MTLHeapDescriptor new];
        shd.size = kSharedHeapSize; shd.storageMode = MTLStorageModeShared; shd.cpuCacheMode = MTLCPUCacheModeWriteCombined;
        void *shHeap = EHeap((__bridge void *)dev, (__bridge void *)shd);
        CHECK(shHeap && object_getClass((__bridge id)shHeap) == [DOS2HeapPool class], "1.4c: kho shared 54 MB da chuyen sang pool dong");
        DOS2HeapPool *sp = gSharedPool;
        CHECK([sp maxAvailableSizeWithAlignment:16] == kPoolBig, "1.4c: maxAvailableSizeWithAlignment tra ve kPoolBig");
        void *sbufs[20] = {0};
        int sok = 0;
        @autoreleasepool {
            for (int i = 0; i < 20; i++) {
                sbufs[i] = EBuf(shHeap, 512 << 10, MTLResourceStorageModeShared | MTLResourceCPUCacheModeWriteCombined);
                if (sbufs[i]) {
                    uint32_t *w = ((__bridge id<MTLBuffer>)sbufs[i]).contents;
                    w[0] = 0xCAFE0000u + (uint32_t)i;
                    sok++;
                }
            }
        }
        CHECK(sok == 20 && sp.chunkCount == 2 && sp.size >= (16u << 20) && sp.size <= (18u << 20),
              "1.4c: 20 buffer 512 KB (~10 MB) dung %lu khoi 8 MB (tong %.1f MB, khong bi thu thanh 2 MB)", (unsigned long)sp.chunkCount, MB(sp.size));
        int sbad = 0;
        long rc0 = sbufs[0] ? (long)CFGetRetainCount((CFTypeRef)sbufs[0]) : -1;
        @autoreleasepool {
            for (int i = 0; i < 20; i++) {
                uint32_t *w = ((__bridge id<MTLBuffer>)sbufs[i]).contents;
                if (w[0] != 0xCAFE0000u + (uint32_t)i) sbad++;
                ERel(sbufs[i]);
                sbufs[i] = NULL;
            }
        }
        id<MTLCommandBuffer> ssync = [q commandBuffer]; [ssync commit]; [ssync waitUntilCompleted];
        for (int tries = 0; tries < 10; tries++) {
            [sp trim];
            if (sp.chunkCount == 0) break;
            usleep(100000);
        }
        CHECK(sbad == 0 && sp.chunkCount == 0, "1.4c: du lieu shared dung, tra het thi con %lu khoi (used=%.1f MB, rc0=%ld)", (unsigned long)sp.chunkCount, MB(sp.usedSize), rc0);
        ERel(shHeap);

        // (d) Kho GDraw 8 MB -> 2 MB
        MTLHeapDescriptor *gd = [MTLHeapDescriptor new];
        gd.size = kGDrawHeapSize; gd.storageMode = MTLStorageModeShared; gd.cpuCacheMode = MTLCPUCacheModeWriteCombined;
        void *gHeap = EHeap((__bridge void *)dev, (__bridge void *)gd);
        CHECK(gHeap && ((__bridge id<MTLHeap>)gHeap).size <= (3u << 20), "1.4d: kho GDraw 8 MB thu con %.1f MB", MB(((__bridge id<MTLHeap>)gHeap).size));
        ERel(gHeap);
        (void)baseMB;

        // ==================== 1.5: KHO SHADER, MOI SHADER MOT FILE ====================
        NSFileManager *fm = [NSFileManager defaultManager];
        NSString *tmpDir = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"dos2_pso_test_%d", getpid()]];
        [fm createDirectoryAtPath:tmpDir withIntermediateDirectories:YES attributes:nil error:nil];
        NSString *oldKho = [tmpDir stringByAppendingPathComponent:@"dos2_pso_cache.metallib"], *kho = [tmpDir stringByAppendingPathComponent:@"dos2_pso"];
        [@"kho gop v3.24" writeToFile:oldKho atomically:YES encoding:NSUTF8StringEncoding error:nil];
        NSDictionary<NSString *, NSData *> *(^files)(void) = ^{
            NSMutableDictionary *d = [NSMutableDictionary dictionary];
            for (NSString *f in [fm contentsOfDirectoryAtPath:kho error:nil])
                if ([f hasSuffix:@".metallib"]) d[f] = [NSData dataWithContentsOfFile:[kho stringByAppendingPathComponent:f]];
            return [d copy];
        };
        gPsoMinMs = 0;                                    // may thu dich nhanh, luu het
        InstallShaderCache(tmpDir); ShaderFlushNow();
        CHECK(gPsoOn && gPsoTab.count == 0 && ![fm fileExistsAtPath:oldKho], "1.5: phien 1 kho rong, da bo kho gop cua v3.24");

        NSString *src = @"#include <metal_stdlib>\nusing namespace metal;\n"
                         "struct VIn { float3 p [[attribute(0)]]; };\n"
                         "vertex float4 v_a(VIn in [[stage_in]]) { return float4(in.p, 1); }\n"
                         "vertex float4 v_b(VIn in [[stage_in]]) { return float4(in.p * 2, 1); }\n"
                         "fragment float4 f_a() { return float4(1,0,0,1); }\n"
                         "fragment float4 f_b() { return float4(0,1,0,1); }\n";
        NSError *err = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:src options:nil error:&err];
        CHECK(lib != nil, "1.5: bien dich thu vien shader mau (%s)", (err.localizedDescription ?: @"OK").UTF8String);
        MTLRenderPipelineDescriptor *(^mk)(NSString *, NSString *, BOOL) = ^(NSString *v, NSString *f, BOOL half) {
            MTLVertexDescriptor *vd = [MTLVertexDescriptor vertexDescriptor];
            vd.attributes[0].format = half ? MTLVertexFormatHalf4 : MTLVertexFormatFloat3; vd.attributes[0].bufferIndex = 0;
            vd.layouts[0].stride = half ? 8 : 16;
            MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
            d.vertexFunction = [lib newFunctionWithName:v]; d.fragmentFunction = [lib newFunctionWithName:f];
            d.vertexDescriptor = vd; d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
            return d;
        };
        // a/a; a/a khac dinh dang dinh; b/a dung chung nua fragment; a/b dung chung nua vertex (hai kieu da lam hong kho tren may that)
        NSArray *four = @[mk(@"v_a", @"f_a", NO), mk(@"v_a", @"f_a", YES), mk(@"v_b", @"f_a", NO), mk(@"v_a", @"f_b", NO)];
        BOOL made = YES;
        for (MTLRenderPipelineDescriptor *d in four) made &= [dev newRenderPipelineStateWithDescriptor:d error:&err] != nil;
        ShaderFlushNow();
        NSDictionary *f1 = files();
        CHECK(made && gPsoSaved == 4 && gPsoBad == 0 && f1.count == 4, "1.5: luu du 4 shader dung chung nua, moi cai mot file (luu %u, loi %u, file %lu)", gPsoSaved, gPsoBad, (unsigned long)f1.count);
        [dev newRenderPipelineStateWithDescriptor:four[0] error:nil]; ShaderFlushNow();
        CHECK(gPsoSaved == 4 && files().count == 4, "1.5: tao lai trong cung phien khong luu trung");

        // Phien 2: ca 4 phai lay tu kho; them shader moi khong duoc dung vao file cu
        InstallShaderCache(tmpDir); ShaderFlushNow();
        made = YES;
        for (MTLRenderPipelineDescriptor *d in four) made &= [dev newRenderPipelineStateWithDescriptor:d error:&err] != nil;
        CHECK(made && gPsoHit == 4 && gPsoMiss == 0 && gPsoCompiled == 0, "1.5: phien 2 lay ca 4 tu kho (trung %u, truot %u, dich %u)", gPsoHit, gPsoMiss, gPsoCompiled);
        CHECK(((MTLRenderPipelineDescriptor *)four[0]).binaryArchives.count == 0, "1.5: tra lai binaryArchives goc cua game");
        id<MTLRenderPipelineState> p5 = [dev newRenderPipelineStateWithDescriptor:mk(@"v_b", @"f_b", NO) error:&err];
        ShaderFlushNow();
        NSDictionary *f2 = files();
        BOOL same = YES;
        for (NSString *k in f1) same &= [f2[k] isEqual:f1[k]];
        CHECK(p5 && f2.count == 5 && same, "1.5: them shader o phien sau, 4 file cu nguyen tung byte (%lu file)", (unsigned long)f2.count);

        // Luu loi: chi mat shader do
        chmod(kho.fileSystemRepresentation, 0555);
        id<MTLRenderPipelineState> p6 = [dev newRenderPipelineStateWithDescriptor:mk(@"v_b", @"f_b", YES) error:&err];
        ShaderFlushNow();
        chmod(kho.fileSystemRepresentation, 0755);
        CHECK(p6 && gPsoBad == 1 && [files() isEqual:f2], "1.5: luu loi thi game van co shader va 5 file cu con nguyen (loi %u)", gPsoBad);

        // Game hoi kho goc voi co 4: kho goc khong co thi lay tu kho cua ta, va khong de lai bao loi
        id<MTLBinaryArchive> gameArch = [dev newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:nil];
        MTLRenderPipelineDescriptor *g4 = mk(@"v_a", @"f_a", NO);
        g4.binaryArchives = gameArch ? @[gameArch] : nil;
        NSError *e4 = nil;
        id<MTLRenderPipelineState> p4 = [dev newRenderPipelineStateWithDescriptor:g4 options:kPsoFailMiss reflection:nil error:&e4];
        CHECK(p4 && !e4 && g4.binaryArchives.count == (gameArch ? 1 : 0), "1.5: loi goi co co 4 cung lay duoc tu kho");

        // File hong va file .tmp bo do: xoa rieng chung, cac file khac van dung
        [@"rac" writeToFile:[kho stringByAppendingPathComponent:@"0000000000000001_0000000000000001_0_5.metallib"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
        [@"rac" writeToFile:[kho stringByAppendingPathComponent:@"0000000000000002_0000000000000001_0_5.metallib.tmp"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
        InstallShaderCache(tmpDir); ShaderFlushNow();
        CHECK([files() isEqual:f2] && [fm contentsOfDirectoryAtPath:kho error:nil].count == 6, "1.5: bo file hong va file do dang, giu 5 file tot");

        [@"ban iOS cu" writeToFile:[kho stringByAppendingPathComponent:@"ver.txt"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
        InstallShaderCache(tmpDir); ShaderFlushNow();
        CHECK(gPsoTab.count == 0 && files().count == 0, "1.5: doi ban iOS thi bo kho cu");
        gPsoMinMs = 1e9;
        id<MTLRenderPipelineState> p7 = [dev newRenderPipelineStateWithDescriptor:four[0] error:&err];
        ShaderFlushNow();
        CHECK(p7 && files().count == 0, "1.5: shader dich nhanh hon nguong thi khong luu");
        [fm removeItemAtPath:tmpDir error:nil];

        // ==================== HOP HUONG DAN: CON TRO CU SAU KHI MANG DOI CHO ====================
        gSlide = fakeSlide;
        *(uint32_t *)At(kVA_TutTick) = 0xd102c3ff; *(uint32_t *)At(kVA_TutPlayer) = 0xd10383ff;
        uint64_t *sTick = (uint64_t *)At(kVA_TutVt + 0x88), *sPl = (uint64_t *)At(kVA_TutVt + 0x78);
        *sTick = kVA_TutTick + gSlide; *sPl = 123;        // o thu hai khong khop -> khong duoc dung vao
        InstallTutorialFix();
        CHECK(*sTick == (uint64_t)h_tutTick && *sPl == 123, "huong dan: chi doi o khop voi ban game da biet");
        *sTick = kVA_TutTick + gSlide; *sPl = kVA_TutPlayer + gSlide;
        InstallTutorialFix();
        CHECK(*sTick == (uint64_t)h_tutTick && *sPl == (uint64_t)h_tutPlayer && (uint64_t)gTutTick == kVA_TutTick + gSlide, "huong dan: da dat ca hai o");
        gTutTick = t_tick; gTutPlayer = t_player;
        _Alignas(16) static uint8_t obj[0x200], oldA[0x10 + 2 * 0x50], newA[0x10 + 4 * 0x50];
        uint8_t **cur = (uint8_t **)(obj + 0x180), **arr = (uint8_t **)(obj + 0x158);
        uint64_t *cnt = (uint64_t *)(obj + 0x160);
        void (*tick)(void *, float) = (void (*)(void *, float))*sTick;
        *arr = *cur = oldA + 0x10; *cnt = 0x800002ULL | (2ULL << 24); oldA[0x11] = 1;
        tick(obj, 0.25f);
        CHECK(*cur == oldA + 0x10 && gTutFixed == 0 && tObj == obj && tDt == 0.25f, "huong dan: con tro con dung thi giu nguyen, goi ham goc du tham so");
        // Them thong diep thu ba: mang doi cho, khoi cu thanh duong dan cai game nhu trong bao cao vang
        memcpy(newA + 0x10, oldA + 0x10, 2 * 0x50);
        strcpy((char *)oldA, "/var/containers/Bundle/Application/00000000");
        *arr = newA + 0x10; *cnt = 0x800004ULL | (3ULL << 24);
        CHECK(!memcmp(oldA + 0x10 + 0xc, "cation/0", 8), "huong dan: dung canh trong bao cao vang");
        tick(obj, 0.25f);
        CHECK(*cur == newA + 0x10 && gTutFixed == 1, "huong dan: con tro cu duoc chinh ve mang moi truoc khi ham goc doc");
        *cur = oldA + 0x10;
        void *(*pl)(void *, void *, void *, void *) = (void *(*)(void *, void *, void *, void *))*sPl;
        CHECK(pl(obj, (void *)1, (void *)2, (void *)3) == (void *)6 && *cur == newA + 0x10, "huong dan: loi doi nguoi choi cung duoc chinh");
        *cur = oldA + 0x10; newA[0x11] = 0;
        CHECK(TutSync(obj) == 2 && !*cur, "huong dan: phan tu dau chua nap thi bo con tro");
        *cur = oldA + 0x10; newA[0x11] = 1; *cnt = 0x800004ULL;
        CHECK(TutSync(obj) == 2 && !*cur && TutSync(obj) == 0, "huong dan: mang rong thi bo con tro, khong co con tro thi khong lam gi");

        // ==================== 1.7: CO GOI 0x2 (pak_direct) ====================
        gSlide = fakeSlide;
        static uint8_t mgr[0x40], paks[4][0x60], *plist[4], *phold;
        for (int i = 0; i < 4; i++) { memset(paks[i], 0, 0x60); plist[i] = paks[i]; paks[i][0x1f] = 5; }
        paks[0][0x1e] = 0;   // goi DOS2iOS* -> phai duoc bat len 2
        paks[1][0x1e] = 2;   // goi goc da co co 2 -> giu nguyen
        paks[2][0x1e] = 6;   // goi nen lien khoi (4 | 2) -> giu nguyen
        paks[3][0x1e] = 4;   // goi nen lien khoi (4) -> KHONG duoc bat 2
        *(uint8_t ***)(mgr + 0x20) = plist;
        *(uint64_t *)(mgr + 0x28) = (4ULL << 24) | 8;
        phold = mgr;
        *(uint8_t ***)At(kVA_PakMgr) = &phold;
        unsigned ch1 = PakDirectApply();
        CHECK(ch1 == 1 && paks[0][0x1e] == 2 && paks[1][0x1e] == 2 && paks[2][0x1e] == 6 && paks[3][0x1e] == 4 && paks[0][0x1f] == 5,
              "1.7: chi bat co 0x2 cho goi khong nen lien khoi (%u goi), khong dung uu tien", ch1);
        CHECK(PakDirectApply() == 0, "1.7: goi lai khong bat trung");

        // ==================== CONG TAC "CHAY NHU v3.23" ====================
        NSUserDefaults *ud = [[NSUserDefaults alloc] initWithSuiteName:@"dos2.thu.stable"];
        NSArray<NSString *> *keys = @[@"gfx_heap_slim", @"gfx_shader_cache", @"pak_direct"];
        for (NSString *k in keys) [ud setBool:YES forKey:k];
        int on = 0, onStable = 0;
        for (NSString *k in keys) on += NewOn(ud, k);
        gStable = YES;
        for (NSString *k in keys) onStable += NewOn(ud, k);
        CHECK(on == 3 && onStable == 0, "v3.23: binh thuong bat %d/3 phan moi, bat cong tac thi con %d", on, onStable);
        MTLHeapDescriptor *st = [MTLHeapDescriptor new];
        st.size = kPlaceHeapSize; st.storageMode = MTLStorageModePrivate; st.type = MTLHeapTypePlacement;
        InstallHeapHooks(YES, NewOn(ud, @"gfx_heap_slim"));
        void *h1 = EHeap((__bridge void *)dev, (__bridge void *)st);
        CHECK(h1 && object_getClass((__bridge id)h1) != [DOS2PlaceHeap class] && ((__bridge id<MTLHeap>)h1).size >= kPlaceHeapSize, "v3.23: kho placement la kho that du co nhu ban goc");
        gStable = NO;
        InstallHeapHooks(YES, NewOn(ud, @"gfx_heap_slim"));
        void *h2 = EHeap((__bridge void *)dev, (__bridge void *)st);
        CHECK(h2 && object_getClass((__bridge id)h2) == [DOS2PlaceHeap class], "v3.23: tat cong tac thi kho duoc thu nho lai");
        ERel(h1); ERel(h2);
        [ud removePersistentDomainForName:@"dos2.thu.stable"];

        puts(gBad ? "CO LOI" : "TAT CA DAT");
        fflush(stdout);
        _exit(gBad ? 1 : 0);
    }
}
