// Chay tren macOS cua GitHub Actions: thu Dot 1 (v3.24) bang Metal that:
//  - 1.4: thu nho kho placement (90,3 -> 40 MB + du phong device), kho shared (54 MB -> khoi 8 MB), kho texture nho (48 -> 24 MB), kho GDraw (8 -> 2 MB).
//  - 1.5: giu lai shader bi miss trong MTLBinaryArchive bo sung (phien 1 miss + luu nen; phien 2 nap lai va HIT voi FailOnBinaryArchiveMiss).
//  - 1.7: bat co 0x2 cho goi thuong, khong dung goi nen lien khoi, va khong xung dot voi DOS2Movie.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <os/proc.h>
#include <sys/mman.h>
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

static int gBad = 0;
#define CHECK(c, ...) do { BOOL ok_ = (c); printf("%s ", ok_ ? "DAT " : "HONG"); printf(__VA_ARGS__); puts(""); fflush(stdout); if (!ok_) gBad++; } while (0)

static void *EHeap(void *dev, void *desc) { return ((void *(*)(void *, SEL, void *))(void *)objc_msgSend)(dev, sel_registerName("newHeapWithDescriptor:"), desc); }
static void *EBuf(void *heap, size_t n, size_t opt) { return ((void *(*)(void *, SEL, size_t, size_t))(void *)objc_msgSend)(heap, sel_registerName("newBufferWithLength:options:"), n, opt); }
static void *ETexOff(void *heap, void *desc, size_t off) { return ((void *(*)(void *, SEL, void *, size_t))(void *)objc_msgSend)(heap, sel_registerName("newTextureWithDescriptor:offset:"), desc, off); }
static void ERel(void *o) { ((void (*)(void *, SEL))(void *)objc_msgSend)(o, sel_registerName("release")); }

static uint8_t *At(uint64_t va) { return (uint8_t *)(va + gSlide); }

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

        // ==================== 1.5: SHADER CACHE (MTLBinaryArchive) ====================
        NSString *tmpDir = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"dos2_pso_test_%d", getpid()]];
        [[NSFileManager defaultManager] createDirectoryAtPath:tmpDir withIntermediateDirectories:YES attributes:nil error:nil];
        gPsoFlushDelay = 0.2;
        InstallShaderCache(tmpDir);
        CHECK(gPsoOn && gPsoRead == nil, "1.5: phien 1 bat dau khong co cache bo sung");

        NSString *src = @"#include <metal_stdlib>\nusing namespace metal;\n"
                         "struct VIn { float3 p [[attribute(0)]]; };\n"
                         "vertex float4 v_test(VIn in [[stage_in]]) { return float4(in.p, 1); }\n"
                         "fragment float4 f_test() { return float4(1,0,0,1); }\n";
        NSError *err = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:src options:nil error:&err];
        CHECK(lib != nil, "1.5: bien dich thu vien shader mau (%s)", (err.localizedDescription ?: @"OK").UTF8String);
        MTLVertexDescriptor *vd1 = [MTLVertexDescriptor vertexDescriptor];
        vd1.attributes[0].format = MTLVertexFormatFloat3; vd1.attributes[0].offset = 0; vd1.attributes[0].bufferIndex = 0;
        vd1.layouts[0].stride = 16; vd1.layouts[0].stepFunction = MTLVertexStepFunctionPerVertex;
        MTLRenderPipelineDescriptor *rpd = [MTLRenderPipelineDescriptor new];
        rpd.vertexFunction = [lib newFunctionWithName:@"v_test"];
        rpd.fragmentFunction = [lib newFunctionWithName:@"f_test"];
        rpd.vertexDescriptor = vd1;
        rpd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;

        // Tao 1 archive rong gia lap archive goc cua game
        id<MTLBinaryArchive> gameArch = [dev newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:&err];
        rpd.binaryArchives = gameArch ? @[gameArch] : nil;

        // Phien 1: lan 1 voi FailOnBinaryArchiveMiss -> MISS (nil)
        NSError *e1 = nil;
        id<MTLRenderPipelineState> ps1 = [dev newRenderPipelineStateWithDescriptor:rpd options:kPsoFailMiss reflection:nil error:&e1];
        CHECK(ps1 == nil && gPsoMiss == 1, "1.5: phien 1 lan 1 miss dung nhu game (miss=%u)", gPsoMiss);

        // Phien 1: lan 2 fallback khong co co 4 -> dich tu dau va tu luu nen
        NSError *e2 = nil;
        id<MTLRenderPipelineState> ps2 = [dev newRenderPipelineStateWithDescriptor:rpd error:&e2];
        CHECK(ps2 != nil, "1.5: phien 1 lan 2 dich thanh cong");
        // Them 1 pipeline cung ten ham nhung khac vertexDescriptor -> khong duoc bi trung khoa
        MTLRenderPipelineDescriptor *rpd2 = [rpd copy];
        MTLVertexDescriptor *vd2 = [MTLVertexDescriptor vertexDescriptor];
        vd2.attributes[0].format = MTLVertexFormatHalf4; vd2.attributes[0].offset = 0; vd2.attributes[0].bufferIndex = 0;
        vd2.layouts[0].stride = 8; vd2.layouts[0].stepFunction = MTLVertexStepFunctionPerVertex;
        rpd2.vertexDescriptor = vd2;
        id<MTLRenderPipelineState> ps2m = [dev newRenderPipelineStateWithDescriptor:rpd2 options:kPsoFailMiss reflection:nil error:nil];
        id<MTLRenderPipelineState> ps2b = [dev newRenderPipelineStateWithDescriptor:rpd2 error:&e2];
        CHECK(ps2m == nil && ps2b != nil, "1.5: phien 1 pipeline khac vertexDescriptor miss roi dich ok");
        usleep(400000);
        ShaderFlushNow();
        NSString *cacheFile = [tmpDir stringByAppendingPathComponent:@"dos2_pso_cache.metallib"];
        unsigned long long csz = [[[NSFileManager defaultManager] attributesOfItemAtPath:cacheFile error:nil][NSFileSize] unsignedLongLongValue];
        CHECK(csz > 0 && gPsoSaved == 2, "1.5: da luu du 2 pipeline khac nhau xuong dia (%llu byte, saved=%u)", csz, gPsoSaved);

        // Phien 2: mo lai game, nap lai cache bo sung -> ca 2 pipeline voi FailOnBinaryArchiveMiss phai HIT
        InstallShaderCache(tmpDir);
        CHECK(gPsoRead != nil, "1.5: phien 2 da nap lai cache bo sung");
        rpd.binaryArchives = gameArch ? @[gameArch] : nil;
        rpd2.binaryArchives = gameArch ? @[gameArch] : nil;
        NSError *e3 = nil;
        id<MTLRenderPipelineState> ps3 = [dev newRenderPipelineStateWithDescriptor:rpd options:kPsoFailMiss reflection:nil error:&e3];
        id<MTLRenderPipelineState> ps3b = [dev newRenderPipelineStateWithDescriptor:rpd2 options:kPsoFailMiss reflection:nil error:&e3];
        CHECK(ps3 != nil && ps3b != nil && gPsoHitExtra >= 2 && gPsoMiss == 0, "1.5: phien 2 HIT ca 2 pipeline voi FailOnBinaryArchiveMiss (hit=%u, miss=%u)", gPsoHitExtra, gPsoMiss);
        CHECK(rpd.binaryArchives.count == (gameArch ? 1 : 0), "1.5: tra lai binaryArchives goc cua descriptor sau khi goi");

        // Doi phien ban OS trong .ver -> phai tu bo cache cu an toan
        [@"old_ios_version" writeToFile:[tmpDir stringByAppendingPathComponent:@"dos2_pso_cache.ver"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
        InstallShaderCache(tmpDir);
        CHECK(gPsoRead == nil && ![[NSFileManager defaultManager] fileExistsAtPath:cacheFile], "1.5: doi OS tu dong xoa cache cu an toan");
        [[NSFileManager defaultManager] removeItemAtPath:tmpDir error:nil];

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

        puts(gBad ? "CO LOI" : "TAT CA DAT");
        fflush(stdout);
        _exit(gBad ? 1 : 0);
    }
}
