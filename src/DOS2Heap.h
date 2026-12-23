#pragma once
// v3.14 + v3.24 (Dot 1 - muc 1.4): giam RAM do hoa engine xin du nhung khong dung het.
//
//  1. gfx_heap_grow (v3.14): kho 245 MB private (0xf500000, 0x100b1e780) -> DOS2HeapPool xin tung khoi 16 MB.
//  2. gfx_heap_slim (v3.24):
//     - Kho placement anh dich 90,3 MB (0x5a4ccd0, 0x100b1ce88, chi dung o 0x100b24738 voi newTextureWithDescriptor:offset:):
//       boc quanh kho that 40 MB; neu vuot 40 MB (vd 100% / ShadowQuality 0) thi tao texture thuong tu device.
//     - Kho shared 54 MB (0x3600000, 0x100b1e348, chi dung usedSize / maxAvailableSizeWithAlignment: / newBufferWithLength:options:):
//       dung DOS2HeapPool xin tung khoi 8 MB, bo khoi da trong.
//     - Kho texture nho 48 MB (0x3000000, 0x100b23e6c): ha con 24 MB (engine tu hoi maxAvailableSize va dung duong khac khi day).
//     - Kho GDraw 8 MB (0x800000, 0x1006705dc, chi dung o 0x100673150 va tu du phong sang device): ha con 2 MB.
#import "DOS2Engine.h"
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <dlfcn.h>

#define kEngineHeapSize  0xf500000u
#define kPoolChunk       (16u << 20)
#define kPoolBig         (4u << 20)       // buffer lon hon muc nay xin rieng, khong lam phi khoi

#define kPlaceHeapSize   0x5a4ccd0u       // 90,3 MB kho placement anh dich
#define kPlaceRealSize   (40u << 20)      // 40 MB kho that (tiet kiem ~50 MB)
#define kSmallTexSize    0x3000000u       // 48 MB kho texture nho
#define kSmallTexNewSize (24u << 20)      // -> 24 MB (tiet kiem 24 MB)
#define kSharedHeapSize  0x3600000u       // 54 MB kho shared
#define kSharedChunk     (8u << 20)       // -> tung khoi 8 MB
#define kGDrawHeapSize   0x800000u        // 8 MB kho GDraw UI
#define kGDrawNewSize    (2u << 20)       // -> 2 MB (tiet kiem 6 MB)
#define kVA_PlacePtr     0x101eee3f0ULL   // con tro cap phat kho placement cua engine

static __thread int tInGrowHeap = 0;      // tranh de quy khi chinh pool/place tao khoi ben trong

@interface DOS2HeapPool : NSObject
- (instancetype)initWithDevice:(id<MTLDevice>)dev descriptor:(MTLHeapDescriptor *)desc;
- (instancetype)initWithDevice:(id<MTLDevice>)dev descriptor:(MTLHeapDescriptor *)desc chunkSize:(NSUInteger)chunk;
- (id<MTLBuffer>)newBufferWithLength:(NSUInteger)n options:(MTLResourceOptions)opt;
- (NSUInteger)maxAvailableSizeWithAlignment:(NSUInteger)alignment;
- (NSUInteger)usedSize;
- (NSUInteger)currentAllocatedSize;
- (NSUInteger)size;
- (MTLStorageMode)storageMode;
- (NSUInteger)chunkCount;
- (void)trim;
@end

@implementation DOS2HeapPool {
    id<MTLDevice> _dev;
    MTLHeapDescriptor *_desc;
    NSMutableArray<id<MTLHeap>> *_chunks;
    NSLock *_lock;
    unsigned _calls;
}
- (instancetype)initWithDevice:(id<MTLDevice>)dev descriptor:(MTLHeapDescriptor *)desc {
    return [self initWithDevice:dev descriptor:desc chunkSize:kPoolChunk];
}
- (instancetype)initWithDevice:(id<MTLDevice>)dev descriptor:(MTLHeapDescriptor *)desc chunkSize:(NSUInteger)chunk {
    if ((self = [super init])) {
        _dev = dev;
        _desc = [desc copy];                      // giu nguyen moi thuoc tinh cua engine, chi doi kich thuoc
        _desc.size = chunk;
        _chunks = [NSMutableArray array];
        _lock = [NSLock new];
    }
    return self;
}
- (void)trimLocked {                              // buffer dang duoc GPU dung van tinh trong usedSize nen khong bi bo nham
    for (NSUInteger i = _chunks.count; i-- > 0;)
        if (_chunks[i].usedSize == 0) [_chunks removeObjectAtIndex:i];
}
- (void)trim { [_lock lock]; [self trimLocked]; [_lock unlock]; }
- (id<MTLBuffer>)newBufferWithLength:(NSUInteger)n options:(MTLResourceOptions)opt {
    MTLSizeAndAlign sa = [_dev heapBufferSizeAndAlignWithLength:n options:opt];
    if (sa.size > kPoolBig || sa.size > _desc.size) return [_dev newBufferWithLength:n options:opt];
    id<MTLBuffer> b = nil;
    [_lock lock];
    @autoreleasepool {
        if ((++_calls & 255) == 0) [self trimLocked];
        for (id<MTLHeap> h in _chunks) {          // khoi cu truoc, de khoi moi co dip trong han
            if ([h maxAvailableSizeWithAlignment:sa.align] < sa.size) continue;
            if ((b = [h newBufferWithLength:n options:opt])) break;
        }
        if (!b) {
            tInGrowHeap++;
            id<MTLHeap> h = [_dev newHeapWithDescriptor:_desc];
            tInGrowHeap--;
            if (h) { [_chunks addObject:h]; b = [h newBufferWithLength:n options:opt]; }
        }
    }
    [_lock unlock];
    return b ?: [_dev newBufferWithLength:n options:opt];
}
- (NSUInteger)maxAvailableSizeWithAlignment:(NSUInteger)alignment {
    (void)alignment;
    return kPoolBig;                              // kho shared (0x100b1e734) kiem truoc khi xin; lon hon kPoolBig thi di thang device
}
- (NSUInteger)usedSize {
    NSUInteger s = 0;
    [_lock lock];
    for (id<MTLHeap> h in _chunks) s += h.usedSize;
    [_lock unlock];
    return s;
}
- (NSUInteger)currentAllocatedSize {
    NSUInteger s = 0;
    [_lock lock];
    for (id<MTLHeap> h in _chunks) s += h.currentAllocatedSize;
    [_lock unlock];
    return s;
}
- (NSUInteger)size {
    NSUInteger s = 0;
    [_lock lock];
    for (id<MTLHeap> h in _chunks) s += h.size;
    [_lock unlock];
    return s;
}
- (MTLStorageMode)storageMode { return _desc.storageMode; }
- (NSUInteger)chunkCount { [_lock lock]; NSUInteger n = _chunks.count; [_lock unlock]; return n; }
@end

@interface DOS2PlaceHeap : NSObject
- (instancetype)initWithDevice:(id<MTLDevice>)dev descriptor:(MTLHeapDescriptor *)desc realSize:(NSUInteger)realSize;
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)desc offset:(NSUInteger)offset;
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)desc;
- (NSUInteger)size;
- (NSUInteger)usedSize;
- (NSUInteger)currentAllocatedSize;
- (NSUInteger)maxAvailableSizeWithAlignment:(NSUInteger)alignment;
- (MTLStorageMode)storageMode;
- (MTLCPUCacheMode)cpuCacheMode;
- (MTLHazardTrackingMode)hazardTrackingMode;
- (MTLHeapType)type;
- (id<MTLDevice>)device;
- (void)statsHigh:(NSUInteger *)high inHeap:(unsigned *)inHeap fallback:(unsigned *)fb fbBytes:(NSUInteger *)fbBytes realSize:(NSUInteger *)rs;
@end

@implementation DOS2PlaceHeap {
    id<MTLDevice> _dev;
    MTLHeapDescriptor *_desc;
    id<MTLHeap> _real;
    BOOL _realTried;
    NSUInteger _realSize, _highWater, _fbBytes;
    unsigned _inCount, _fbCount;
    NSLock *_lock;
}
- (instancetype)initWithDevice:(id<MTLDevice>)dev descriptor:(MTLHeapDescriptor *)desc realSize:(NSUInteger)realSize {
    if ((self = [super init])) {
        _dev = dev;
        _desc = [desc copy];
        _desc.size = realSize;
        _realSize = realSize;                     // cap kho that khi tao texture dau tien (luc tMemInMetal=0 de MemHeaps theo doi duoc)
        _lock = [NSLock new];
    }
    return self;
}
- (id<MTLHeap>)ensureReal {
    [_lock lock];
    if (!_realTried) {
        _realTried = YES;
        tInGrowHeap++;
        _real = [_dev newHeapWithDescriptor:_desc];
        tInGrowHeap--;
        _realSize = _real ? _real.size : 0;
    }
    id<MTLHeap> r = _real;
    [_lock unlock];
    return r;
}
- (id<MTLTexture>)fallbackTexture:(MTLTextureDescriptor *)desc size:(NSUInteger)sz {
    MTLTextureDescriptor *td = desc;
    if (td.hazardTrackingMode == MTLHazardTrackingModeUntracked) {
        td = [desc copy];
        td.hazardTrackingMode = MTLHazardTrackingModeTracked;
    }
    id<MTLTexture> t = [_dev newTextureWithDescriptor:td];
    [_lock lock];
    _fbCount++;
    _fbBytes += t ? t.allocatedSize : sz;
    [_lock unlock];
    return t;
}
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)desc offset:(NSUInteger)offset {
    id<MTLHeap> real = [self ensureReal];
    MTLSizeAndAlign sa = [_dev heapTextureSizeAndAlignWithDescriptor:desc];
    NSUInteger end = offset + sa.size;
    [_lock lock];
    if (end > _highWater) _highWater = end;
    NSUInteger rs = _realSize;
    [_lock unlock];
    BOOL fits = real && end >= offset && end <= rs && (sa.align == 0 || (offset % sa.align) == 0);
    if (fits) {
        id<MTLTexture> t = [real newTextureWithDescriptor:desc offset:offset];
        if (t) {
            [_lock lock]; _inCount++; [_lock unlock];
            return t;
        }
    }
    return [self fallbackTexture:desc size:sa.size];
}
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)desc {
    return [self fallbackTexture:desc size:[_dev heapTextureSizeAndAlignWithDescriptor:desc].size];
}
- (NSUInteger)size { return _real ? _real.size : _realSize; }
- (NSUInteger)usedSize { return _real ? _real.usedSize : 0; }
- (NSUInteger)currentAllocatedSize { return _real ? _real.currentAllocatedSize : 0; }
- (NSUInteger)maxAvailableSizeWithAlignment:(NSUInteger)alignment { return _real ? [_real maxAvailableSizeWithAlignment:alignment] : _realSize; }
- (MTLStorageMode)storageMode { return _real ? _real.storageMode : _desc.storageMode; }
- (MTLCPUCacheMode)cpuCacheMode { return _real ? _real.cpuCacheMode : _desc.cpuCacheMode; }
- (MTLHazardTrackingMode)hazardTrackingMode { return _real ? _real.hazardTrackingMode : _desc.hazardTrackingMode; }
- (MTLHeapType)type { return _real ? _real.type : _desc.type; }
- (id<MTLDevice>)device { return _dev; }
- (void)statsHigh:(NSUInteger *)high inHeap:(unsigned *)inHeap fallback:(unsigned *)fb fbBytes:(NSUInteger *)fbBytes realSize:(NSUInteger *)rs {
    [_lock lock];
    if (high) *high = _highWater;
    if (inHeap) *inHeap = _inCount;
    if (fb) *fb = _fbCount;
    if (fbBytes) *fbBytes = _fbBytes;
    if (rs) *rs = _realSize;
    [_lock unlock];
}
@end

static IMP o_growheap;
static BOOL gHeapGrow = NO, gHeapSlim = NO;
static const uint64_t *volatile gPlacePtrAddr = NULL;   // chi gan khi DetectEngine() xac nhan dung file chay 3.6.72 (hoac vung gia trong bai thu)
static __weak DOS2HeapPool *gPool;
static __weak DOS2HeapPool *gSharedPool;
static __weak DOS2PlaceHeap *gPlaceHeap;

static void LogPlaceHeapStat(void) {
    uint64_t engPtr = gPlacePtrAddr ? *gPlacePtrAddr : 0;
    DOS2PlaceHeap *ph = gPlaceHeap;
    if (ph) {
        NSUInteger hi = 0, fbB = 0, rs = 0; unsigned inC = 0, fbC = 0;
        [ph statsHigh:&hi inHeap:&inC fallback:&fbC fbBytes:&fbB realSize:&rs];
        LogLine(@"HEAP placement: con tro engine %.1f MB, cao nhat %.1f/%.0f MB (%u trong kho, %u du phong / %.1f MB)",
                engPtr / 1048576.0, hi / 1048576.0, rs / 1048576.0, inC, fbC, fbB / 1048576.0);
    } else if (engPtr > 0) {
        LogLine(@"HEAP placement: con tro engine %.1f MB (chua thu nho)", engPtr / 1048576.0);
    }
    DOS2HeapPool *sp = gSharedPool;
    if (sp) LogLine(@"HEAP shared: dang dung %.1f/%.0f MB (%lu khoi)", sp.usedSize / 1048576.0, sp.size / 1048576.0, (unsigned long)sp.chunkCount);
}

static void *h_growheap(void *d, SEL s, void *desc) {
    if (tInGrowHeap > 0) return ((void *(*)(void *, SEL, void *))o_growheap)(d, s, desc);
    MTLHeapDescriptor *hd = (__bridge MTLHeapDescriptor *)desc;
    id<MTLDevice> dev = (__bridge id<MTLDevice>)d;
    if (gHeapGrow && hd.size == kEngineHeapSize && hd.storageMode == MTLStorageModePrivate) {
        DOS2HeapPool *p = [[DOS2HeapPool alloc] initWithDevice:dev descriptor:hd chunkSize:kPoolChunk];
        gPool = p;
        LogLine(@"HEAP: khong giu san %u MB, cap tung khoi %u MB khi can", kEngineHeapSize >> 20, kPoolChunk >> 20);
        return (__bridge_retained void *)p;
    }
    if (gHeapSlim) {
        if (hd.size == kPlaceHeapSize && hd.storageMode == MTLStorageModePrivate && hd.type == MTLHeapTypePlacement) {
            DOS2PlaceHeap *ph = [[DOS2PlaceHeap alloc] initWithDevice:dev descriptor:hd realSize:kPlaceRealSize];
            gPlaceHeap = ph;
            LogLine(@"HEAP: thu kho placement %.1f MB -> %u MB (du phong sang device neu vuot)", kPlaceHeapSize / 1048576.0, kPlaceRealSize >> 20);
            return (__bridge_retained void *)ph;
        }
        if (hd.size == kSharedHeapSize && hd.storageMode == MTLStorageModeShared) {
            DOS2HeapPool *sp = [[DOS2HeapPool alloc] initWithDevice:dev descriptor:hd chunkSize:kSharedChunk];
            gSharedPool = sp;
            LogLine(@"HEAP: thu kho shared %u MB -> tung khoi %u MB khi can", kSharedHeapSize >> 20, kSharedChunk >> 20);
            return (__bridge_retained void *)sp;
        }
        if (hd.size == kSmallTexSize && hd.storageMode == MTLStorageModePrivate && hd.type == MTLHeapTypeAutomatic) {
            MTLHeapDescriptor *nd = [hd copy];
            nd.size = kSmallTexNewSize;
            LogLine(@"HEAP: thu kho texture nho %u MB -> %u MB", kSmallTexSize >> 20, kSmallTexNewSize >> 20);
            return ((void *(*)(void *, SEL, void *))o_growheap)(d, s, (__bridge void *)nd);
        }
        if (hd.size == kGDrawHeapSize && hd.storageMode == MTLStorageModeShared) {
            MTLHeapDescriptor *nd = [hd copy];
            nd.size = kGDrawNewSize;
            LogLine(@"HEAP: thu kho GDraw %u MB -> %u MB", kGDrawHeapSize >> 20, kGDrawNewSize >> 20);
            return ((void *(*)(void *, SEL, void *))o_growheap)(d, s, (__bridge void *)nd);
        }
    }
    return ((void *(*)(void *, SEL, void *))o_growheap)(d, s, desc);
}
// Phai goi TRUOC StartMemTrace de phan do nam ngoai cung
static void InstallHeapHooks(BOOL grow, BOOL slim) {
    if (!gEngineOK) return;
    gHeapGrow = grow;
    gHeapSlim = slim;
    if (!grow && !slim) return;
    if (o_growheap) return;
    id (*mk)(void) = (id (*)(void))dlsym(RTLD_DEFAULT, "MTLCreateSystemDefaultDevice");
    id dev = mk ? mk() : nil;
    Method m = dev ? class_getInstanceMethod(object_getClass(dev), sel_registerName("newHeapWithDescriptor:")) : NULL;
    if (!m) { LogLine(@"HEAP: khong thay newHeapWithDescriptor:, giu nhu cu"); return; }
    o_growheap = method_getImplementation(m);
    method_setImplementation(m, (IMP)h_growheap);
}
static void InstallHeapGrow(void) { InstallHeapHooks(YES, NO); }
