#pragma once
// v3.14: khong giu san 245 MB RAM do hoa (bat/tat bang muc "gfx_heap_grow").
//
// Engine (0x100b1e780) tao mot MTLHeap private 0xf500000 byte cho moi buffer dinh/chi so. iOS tinh du ca vung vao RAM cua game
// du chua dung toi. Bien giu heap (0x101eee428) chi duoc dung o dung ham do, va chi de goi newBufferWithLength:options:,
// nen tra ve mot doi tuong thay the: no xin tung khoi 16 MB khi can, bo khoi da trong, va khi het cho van cap them duoc
// (ban goc tra nil roi ghi vao nil).
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <dlfcn.h>

#define kEngineHeapSize 0xf500000u
#define kPoolChunk      (16u << 20)
#define kPoolBig        (4u << 20)       // buffer lon hon muc nay xin rieng, khong lam phi khoi

@interface DOS2HeapPool : NSObject
- (instancetype)initWithDevice:(id<MTLDevice>)dev descriptor:(MTLHeapDescriptor *)desc;
- (id<MTLBuffer>)newBufferWithLength:(NSUInteger)n options:(MTLResourceOptions)opt;
- (NSUInteger)usedSize;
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
    if ((self = [super init])) {
        _dev = dev;
        _desc = [desc copy];                      // giu nguyen moi thuoc tinh cua engine, chi doi kich thuoc
        _desc.size = kPoolChunk;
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
    if (sa.size > kPoolBig) return [_dev newBufferWithLength:n options:opt];
    id<MTLBuffer> b = nil;
    [_lock lock];
    @autoreleasepool {
        if ((++_calls & 255) == 0) [self trimLocked];
        for (id<MTLHeap> h in _chunks) {          // khoi cu truoc, de khoi moi co dip trong han
            if ([h maxAvailableSizeWithAlignment:sa.align] < sa.size) continue;
            if ((b = [h newBufferWithLength:n options:opt])) break;
        }
        if (!b) {
            id<MTLHeap> h = [_dev newHeapWithDescriptor:_desc];
            if (h) { [_chunks addObject:h]; b = [h newBufferWithLength:n options:opt]; }
        }
    }
    [_lock unlock];
    return b ?: [_dev newBufferWithLength:n options:opt];
}
- (NSUInteger)usedSize {
    NSUInteger s = 0;
    [_lock lock];
    for (id<MTLHeap> h in _chunks) s += h.usedSize;
    [_lock unlock];
    return s;
}
- (NSUInteger)chunkCount { [_lock lock]; NSUInteger n = _chunks.count; [_lock unlock]; return n; }
@end

static IMP o_growheap;
static __weak DOS2HeapPool *gPool;
static void *h_growheap(void *d, SEL s, void *desc) {
    MTLHeapDescriptor *hd = (__bridge MTLHeapDescriptor *)desc;
    if (hd.size != kEngineHeapSize || hd.storageMode != MTLStorageModePrivate)
        return ((void *(*)(void *, SEL, void *))o_growheap)(d, s, desc);
    DOS2HeapPool *p = [[DOS2HeapPool alloc] initWithDevice:(__bridge id<MTLDevice>)d descriptor:hd];
    gPool = p;
    LogLine(@"HEAP: khong giu san %u MB, cap tung khoi %u MB khi can", kEngineHeapSize >> 20, kPoolChunk >> 20);
    return (__bridge_retained void *)p;           // ham "new...": nguoi goi giu
}
// Phai goi TRUOC StartMemTrace de phan do nam ngoai cung
static void InstallHeapGrow(void) {
    if (!gEngineOK) return;
    id (*mk)(void) = (id (*)(void))dlsym(RTLD_DEFAULT, "MTLCreateSystemDefaultDevice");
    id dev = mk ? mk() : nil;
    Method m = dev ? class_getInstanceMethod(object_getClass(dev), sel_registerName("newHeapWithDescriptor:")) : NULL;
    if (!m) { LogLine(@"HEAP: khong thay newHeapWithDescriptor:, giu nhu cu"); return; }
    o_growheap = method_getImplementation(m);
    method_setImplementation(m, (IMP)h_growheap);
}
