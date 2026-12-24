// DOS2ODR - vá On-Demand Resources cho Divinity: Original Sin 2 (bản iPad chạy trên iPhone)
//  1. Tag ODR co thu muc <Documents>/ODR/<tag> thi bao thanh cong; game tu chuyen noi dung sang Documents/Data.
//  2. Chuyển hướng file: nếu game mở <app>/Data/... mà file không có trong app,
//     thì lấy từ <Documents>/Data/... (bạn chép dữ liệu vào đó qua app Tệp).
//  3. Báo dung lượng trống giả (để qua bước kiểm tra "needs at least X GB").
//  4. Do hoa, do phan giai, khoa FPS: xem DOS2Engine.h (v3.11).
//  5. Ghi log ra <Documents>/dos2odr.log và syslog (tiền tố [DOS2ODR]).
// Các công tắc nằm trong Cài đặt iOS -> Divinity 2.

#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <os/lock.h>
#include <os/log.h>
#include <math.h>
#include "fishhook.h"
#include <CoreGraphics/CGGeometry.h>
#include <objc/message.h>
#import "DOS2Engine.h"

static char gBD[1024];   // <bundle>/Data
static size_t gBDlen = 0;
static char gDD[1024];   // <Documents>/Data
static FILE *gLog = NULL;
static dispatch_queue_t gLogQ;
static BOOL gFakeFree = YES;
static BOOL gLogFiles = NO;    // ghi tung file game mo (rat nhieu dong, chi bat khi go loi)
static NSMutableSet *gSeen;
static os_unfair_lock gSeenLock = OS_UNFAIR_LOCK_INIT;

static int (*orig_open)(const char *, int, ...);
static FILE *(*orig_fopen)(const char *, const char *);
static int (*orig_stat)(const char *, struct stat *);
static int (*orig_lstat)(const char *, struct stat *);
static int (*orig_access)(const char *, int);
static DIR *(*orig_opendir)(const char *);
static int (*orig_statfs)(const char *, struct statfs *);

static void LogLine(NSString *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    NSString *s = [[NSString alloc] initWithFormat:fmt arguments:ap];
    va_end(ap);
    os_log(OS_LOG_DEFAULT, "[DOS2ODR] %{public}s", s.UTF8String);
    if (gLog) {
        const char *c = strdup(s.UTF8String);
        dispatch_async(gLogQ, ^{ fprintf(gLog, "%s\n", c); fflush(gLog); free((void *)c); });
    }
}

// Trả về đường dẫn thật cần mở (có thể là bản trong Documents)
// Độ dài phần tiền tố <bundle>/Data khớp với path (chấp nhận khác nhau ở "/private"), 0 nếu không khớp
static size_t BundlePrefix(const char *path) {
    if (!path || gBDlen == 0) return 0;
    if (strncmp(path, gBD, gBDlen) == 0) return gBDlen;
    if (strncmp(path, "/private", 8) == 0 && strncmp(path + 8, gBD, gBDlen) == 0) return gBDlen + 8;
    if (strncmp(gBD, "/private", 8) == 0 && strncmp(path, gBD + 8, gBDlen - 8) == 0) return gBDlen - 8;
    return 0;
}

static const char *Redirect(const char *path, char *buf, size_t n, int *redirected) {
    *redirected = 0;
    size_t pl = BundlePrefix(path);
    if (pl == 0) return path;
    struct stat st;
    if (orig_stat(path, &st) == 0) return path;               // có sẵn trong app
    snprintf(buf, n, "%s%s", gDD, path + pl);
    if (orig_stat(buf, &st) == 0) { *redirected = 1; return buf; }
    return path;                                                // thiếu ở cả hai nơi
}

static void Note(const char *op, const char *path, const char *real, int redirected) {
    if (!gLogFiles || !path) return;
    size_t len = strlen(path);
    BOOL interesting = (strstr(path, ".pak") != NULL) || BundlePrefix(path) > 0;
    if (!interesting || len > 900) return;
    NSString *key = [NSString stringWithFormat:@"%s|%s", op, path];
    BOOL first;
    os_unfair_lock_lock(&gSeenLock);
    first = ![gSeen containsObject:key];
    if (first) [gSeen addObject:key];
    os_unfair_lock_unlock(&gSeenLock);
    if (!first) return;
    struct stat st;
    BOOL exists = orig_stat(real, &st) == 0;
    LogLine(@"%s %s%s%s", op, path,
            redirected ? " -> DOCUMENTS" : "",
            exists ? "" : "  [THIEU]");
}

static int my_open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) { va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap); }
    char buf[1024]; int r;
    const char *p = Redirect(path, buf, sizeof buf, &r);
    Note("open", path, p, r);
    return orig_open(p, flags, mode);
}
static FILE *my_fopen(const char *path, const char *mode) {
    char buf[1024]; int r;
    const char *p = Redirect(path, buf, sizeof buf, &r);
    Note("fopen", path, p, r);
    return orig_fopen(p, mode);
}
static int my_stat(const char *path, struct stat *st) {
    // Engine stat hang chuc nghin file roi truoc khi tim trong .pak -> hoi app truoc, chi hoi Documents khi thieu
    int ret = orig_stat(path, st), r = 0;
    char buf[1024]; const char *p = path;
    if (ret != 0) {
        size_t pl = BundlePrefix(path);
        if (pl) {
            int e = errno;
            snprintf(buf, sizeof buf, "%s%s", gDD, path + pl);
            if (orig_stat(buf, st) == 0) { ret = 0; r = 1; p = buf; } else errno = e;
        }
    }
    if (gLogFiles) { int e = errno; Note("stat", path, p, r); errno = e; }
    return ret;
}
static int my_lstat(const char *path, struct stat *st) {
    char buf[1024]; int r;
    const char *p = Redirect(path, buf, sizeof buf, &r);
    return orig_lstat(p, st);
}
static int my_access(const char *path, int mode) {
    char buf[1024]; int r;
    const char *p = Redirect(path, buf, sizeof buf, &r);
    Note("access", path, p, r);
    return orig_access(p, mode);
}
static DIR *my_opendir(const char *path) {
    Note("opendir", path, path, 0);
    return orig_opendir(path);
}
static int my_statfs(const char *path, struct statfs *buf) {
    int ret = orig_statfs(path, buf);
    if (ret == 0 && gFakeFree && buf->f_bsize > 0) {
        uint64_t want = 200ULL * 1024 * 1024 * 1024 / buf->f_bsize;   // 200 GB
        if (buf->f_bavail < want) buf->f_bavail = want;
        if (buf->f_bfree < want) buf->f_bfree = want;
        if (buf->f_blocks < want) buf->f_blocks = want * 2;
    }
    return ret;
}

// ---------- NSBundleResourceRequest ----------
static NSArray *TagsOf(id req) {
    NSSet *t = [(NSBundleResourceRequest *)req tags];
    return t ? [[t allObjects] sortedArrayUsingSelector:@selector(compare:)] : @[];
}
static NSString *gOdrDir;   // <Documents>/ODR
static IMP orig_begin, orig_cond, orig_pathfor, orig_copyurl, orig_copypath;
static BOOL gAutoEmpty = NO;

static BOOL IsTagName(NSString *n) {
    if (n.length == 0 || n.length > 16) return NO;
    static NSRegularExpression *re;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ re = [NSRegularExpression regularExpressionWithPattern:@"^(extra|origins|shared|sounds|textures|video|voice)_[0-9]+$" options:0 error:nil]; });
    return [re numberOfMatchesInString:n options:0 range:NSMakeRange(0, n.length)] == 1;
}
static NSString *TagDir(NSString *tag) { return [gOdrDir stringByAppendingPathComponent:tag]; }
static BOOL TagReady(NSString *tag) {
    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *dir = TagDir(tag);
    BOOL isDir = NO;
    BOOL exists = [fm fileExistsAtPath:dir isDirectory:&isDir] && isDir;
    if (!exists && !gAutoEmpty) return NO;
    if (gAutoEmpty && [[fm contentsOfDirectoryAtPath:dir error:nil] count] == 0) {
        // Che do thu nghiem: tao 1 file giu cho de game ghi nhan tag da tai
        [fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
        NSString *ph = [dir stringByAppendingPathComponent:[NSString stringWithFormat:@"_placeholder_%@.txt", tag]];
        [[tag dataUsingEncoding:NSUTF8StringEncoding] writeToFile:ph atomically:YES];
        LogLine(@"ODR tao file giu cho cho tag %@ (che do thu nghiem)", tag);
    }
    return YES;
}
static NSArray *MissingTags(id req) {
    NSMutableArray *m = [NSMutableArray array];
    for (NSString *t in TagsOf(req)) if (!TagReady(t)) [m addObject:t];
    return m;
}
static void h_begin(id self, SEL _cmd, void (^handler)(NSError *)) {
    NSArray *miss = MissingTags(self);
    LogLine(@"ODR beginAccessing %@ -> %@", [TagsOf(self) componentsJoinedByString:@","],
            miss.count ? [NSString stringWithFormat:@"THIEU %@", [miss componentsJoinedByString:@","]] : @"OK (Documents/ODR)");
    if (miss.count == 0) {
        if (handler) dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{ handler(nil); });
    } else {
        ((void (*)(id, SEL, id))orig_begin)(self, _cmd, handler);
    }
}
static void h_cond(id self, SEL _cmd, void (^handler)(BOOL)) {
    NSArray *miss = MissingTags(self);
    LogLine(@"ODR conditionallyBegin %@ -> %@", [TagsOf(self) componentsJoinedByString:@","], miss.count ? @"thieu" : @"OK");
    if (miss.count == 0) {
        if (handler) dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{ handler(YES); });
    } else {
        ((void (*)(id, SEL, id))orig_cond)(self, _cmd, handler);
    }
}
static void h_end(id self, SEL _cmd) { }
static NSProgress *h_progress(id self, SEL _cmd) {
    NSProgress *p = [NSProgress progressWithTotalUnitCount:1];
    p.completedUnitCount = 1;
    return p;
}
// [bundle pathForResource:@"extra_1" ofType:nil] -> <Documents>/ODR/extra_1
static NSString *h_pathfor(id self, SEL _cmd, NSString *name, NSString *ext) {
    NSString *r = ((NSString *(*)(id, SEL, NSString *, NSString *))orig_pathfor)(self, _cmd, name, ext);
    if (!r && ext.length == 0 && IsTagName(name) && TagReady(name)) {
        r = TagDir(name);
        LogLine(@"pathForResource %@ -> %@", name, r);
    }
    return r;
}
// Chep tu Documents/ODR -> Documents/Data: doi thanh DI CHUYEN de khong ton gap doi dung luong
static BOOL UnderOdr(NSString *p) { return p && gOdrDir && [p hasPrefix:gOdrDir]; }
static BOOL h_copyurl(id self, SEL _cmd, NSURL *src, NSURL *dst, NSError **err) {
    if (UnderOdr(src.path)) {
        BOOL ok = [self moveItemAtURL:src toURL:dst error:err];
        LogLine(@"move %@ -> %@ : %d", src.path.lastPathComponent, dst.path, ok);
        return ok;
    }
    return ((BOOL (*)(id, SEL, NSURL *, NSURL *, NSError **))orig_copyurl)(self, _cmd, src, dst, err);
}
static BOOL h_copypath(id self, SEL _cmd, NSString *src, NSString *dst, NSError **err) {
    if (UnderOdr(src)) {
        BOOL ok = [self moveItemAtPath:src toPath:dst error:err];
        LogLine(@"move %@ -> %@ : %d", src.lastPathComponent, dst, ok);
        return ok;
    }
    return ((BOOL (*)(id, SEL, NSString *, NSString *, NSError **))orig_copypath)(self, _cmd, src, dst, err);
}
static IMP Swz(Class c, SEL s, IMP imp) {
    Method m = class_getInstanceMethod(c, s);
    if (m) return method_setImplementation(m, imp);
    LogLine(@"Khong tim thay method %@", NSStringFromSelector(s));
    return NULL;
}

// ---------- Dung lượng trống (NSFileManager) ----------
static IMP orig_fsattr;
static NSDictionary *h_fsattr(id self, SEL _cmd, NSString *path, NSError **err) {
    NSDictionary *d = ((NSDictionary *(*)(id, SEL, NSString *, NSError **))orig_fsattr)(self, _cmd, path, err);
    if (!gFakeFree || !d) return d;
    NSMutableDictionary *m = [d mutableCopy];
    unsigned long long big = 200ULL * 1024 * 1024 * 1024;
    m[NSFileSystemFreeSize] = @(big);
    if ([d[NSFileSystemSize] unsignedLongLongValue] < big) m[NSFileSystemSize] = @(big * 2);
    return m;
}
static IMP orig_urlres;
static BOOL h_urlres(id self, SEL _cmd, id *value, NSURLResourceKey key, NSError **err) {
    NSURL *target = self;
    // v3.5: KHONG chuyen huong cac khoa ve ten/duong dan (_NSURLPathKey, NSURLNameKey, ...)
    // vi engine doc .path tu day; tra ve duong dan Documents lam engine loai goi pak.
    BOOL pathKey = [key rangeOfString:@"Path"].location != NSNotFound ||
                   [key rangeOfString:@"Name"].location != NSNotFound ||
                   [key rangeOfString:@"Parent"].location != NSNotFound;
    if (!pathKey && gBDlen && [(NSURL *)self isFileURL]) {
        const char *fs = ((NSURL *)self).fileSystemRepresentation;
        if (fs && BundlePrefix(fs) > 0) {
            char buf[1024]; int r = 0;
            Redirect(fs, buf, sizeof buf, &r);
            if (r) target = [NSURL fileURLWithFileSystemRepresentation:buf isDirectory:NO relativeToURL:nil];
        }
    }
    if (value && gBDlen && [(NSURL *)self isFileURL] && pathKey) {
        const char *fs2 = ((NSURL *)self).fileSystemRepresentation;
        if (fs2 && BundlePrefix(fs2) > 0) {
            char b2[1024]; int r2 = 0; Redirect(fs2, b2, sizeof b2, &r2);
            if (r2) {
                if ([key isEqualToString:NSURLPathKey]) { *value = ((NSURL *)self).path; return YES; }
                if ([key isEqualToString:NSURLNameKey]) { *value = ((NSURL *)self).lastPathComponent; return YES; }
            }
        }
    }
    BOOL ok = ((BOOL (*)(id, SEL, id *, NSURLResourceKey, NSError **))orig_urlres)(target, _cmd, value, key, err);
    if (target != self && [((NSURL *)self).path hasSuffix:@".pak"]) LogLine(@"getResourceValue %@ %@ -> DOCUMENTS ok=%d val=%@", ((NSURL *)self).lastPathComponent, key, ok, value ? *value : nil);
    if (gFakeFree && ok && value &&
        ([key isEqualToString:NSURLVolumeAvailableCapacityKey] ||
         [key isEqualToString:NSURLVolumeAvailableCapacityForImportantUsageKey] ||
         [key isEqualToString:NSURLVolumeAvailableCapacityForOpportunisticUsageKey])) {
        *value = @(200LL * 1024 * 1024 * 1024);
    }
    return ok;
}

// ---------- v3.3: cho engine "thay" cac goi pak trong Documents/Data ----------
// Engine quet <app>/Data bang NSFileManager enumeratorAtURL + getResourceValue(NSURLIsDirectoryKey).
// Ta tron them file trong Documents/Data vao ket qua (duoi dang duong dan <app>/Data/...),
// roi open/fopen/stat da duoc chuyen huong sang Documents/Data.
static NSString *gBDs, *gDDs;
static IMP orig_contents, orig_enum;
static NSString *StripPriv(NSString *p) { return [p hasPrefix:@"/private/"] ? [p substringFromIndex:8] : p; }
static NSString *MapToDocs(NSString *p) {
    if (!p || !gBDs) return nil;
    NSString *q = StripPriv(p), *b = StripPriv(gBDs);
    if ([q isEqualToString:b]) return gDDs;
    if ([q hasPrefix:[b stringByAppendingString:@"/"]]) return [gDDs stringByAppendingString:[q substringFromIndex:b.length]];
    return nil;
}
static BOOL SkipName(NSString *n) {
    return [n hasPrefix:@"tmp__placeholder"] || [n hasPrefix:@"_placeholder"] || [n isEqualToString:@".DS_Store"];
}
@interface D2Enum : NSDirectoryEnumerator { NSArray *_a; NSArray *_lv; NSUInteger _i; NSUInteger _cur; }
- (instancetype)initWithArray:(NSArray *)a levels:(NSArray *)lv;
@end
@implementation D2Enum
- (instancetype)initWithArray:(NSArray *)a levels:(NSArray *)lv { if ((self = [super init])) { _a = a; _lv = lv; } return self; }
- (id)nextObject {
    if (_i >= _a.count) return nil;
    _cur = [_lv[_i] unsignedIntegerValue];
    return _a[_i++];
}
// Engine dung fast enumeration roi goi [enumerator level] cho tung muc -> tra tung muc mot
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)st objects:(id __unsafe_unretained [])buf count:(NSUInteger)len {
    if (st->state == 0) { st->mutationsPtr = &st->extra[0]; st->state = 1; }
    id o = [self nextObject];
    if (!o) return 0;
    st->itemsPtr = buf; buf[0] = o;
    return 1;
}
- (NSDictionary *)fileAttributes { return nil; }
- (NSDictionary *)directoryAttributes { return nil; }
- (void)skipDescendants { }
- (NSUInteger)level { return _cur; }
- (BOOL)isEnumeratingDirectoryPostOrder { return NO; }
@end

// v3.4: NSFileManager fileExistsAtPath / attributesOfItemAtPath cung chuyen huong (engine dung de kiem tra pak)
static IMP orig_fexists, orig_fexistsdir, orig_itemattr;
static NSString *RedirPath(NSString *path, BOOL *did) {
    if (did) *did = NO;
    if (!path || !gBDlen) return path;
    const char *fs = path.fileSystemRepresentation;
    if (!fs || BundlePrefix(fs) == 0) return path;
    char buf[1024]; int r = 0;
    Redirect(fs, buf, sizeof buf, &r);
    if (!r) return path;
    if (did) *did = YES;
    return [NSString stringWithUTF8String:buf];
}
static BOOL h_fexists(id self, SEL _cmd, NSString *path) {
    BOOL did; NSString *p = RedirPath(path, &did);
    BOOL ok = ((BOOL (*)(id, SEL, NSString *))orig_fexists)(self, _cmd, p);
    if ([path hasSuffix:@".pak"] && did) LogLine(@"fileExists %@ -> DOCUMENTS %d", path.lastPathComponent, ok);
    return ok;
}
static BOOL h_fexistsdir(id self, SEL _cmd, NSString *path, BOOL *isDir) {
    BOOL did; NSString *p = RedirPath(path, &did);
    return ((BOOL (*)(id, SEL, NSString *, BOOL *))orig_fexistsdir)(self, _cmd, p, isDir);
}
static NSDictionary *h_itemattr(id self, SEL _cmd, NSString *path, NSError **err) {
    BOOL did; NSString *p = RedirPath(path, &did);
    NSDictionary *d = ((NSDictionary *(*)(id, SEL, NSString *, NSError **))orig_itemattr)(self, _cmd, p, err);
    if ([path hasSuffix:@".pak"] && did) LogLine(@"attributesOfItem %@ -> DOCUMENTS size=%@", path.lastPathComponent, d[NSFileSize]);
    return d;
}

static NSArray *h_contents(id self, SEL _cmd, NSString *path, NSError **err) {
    NSArray *(*f)(id, SEL, NSString *, NSError **) = (NSArray *(*)(id, SEL, NSString *, NSError **))orig_contents;
    NSArray *a = f(self, _cmd, path, err);
    NSString *d = MapToDocs(path);
    if (!d) return a;
    NSArray *b = f(self, _cmd, d, NULL);
    if (!b.count) return a;
    NSMutableOrderedSet *s = a ? [NSMutableOrderedSet orderedSetWithArray:a] : [NSMutableOrderedSet orderedSet];
    NSUInteger before = s.count;
    for (NSString *n in b) if (!SkipName(n)) [s addObject:n];
    if (!a && err) *err = nil;
    LogLine(@"contentsOfDirectory %@: +%lu muc tu Documents/Data", path, (unsigned long)(s.count - before));
    return s.array;
}

static id h_enum(id self, SEL _cmd, NSURL *url, NSArray *keys, NSUInteger opts, id handler) {
    id (*f)(id, SEL, NSURL *, NSArray *, NSUInteger, id) = (id (*)(id, SEL, NSURL *, NSArray *, NSUInteger, id))orig_enum;
    id e = f(self, _cmd, url, keys, opts, handler);
    NSString *d = url.isFileURL ? MapToDocs(url.path) : nil;
    if (!d) return e;
    @try {
        NSString *base = StripPriv(url.path), *dbase = StripPriv(d);
        NSMutableArray *out = [NSMutableArray array];
        NSMutableArray *lv = [NSMutableArray array];
        NSMutableSet *have = [NSMutableSet set];
        NSString *outBase = nil;   // tien to duong dan ma enumerator goc tra ve (thuong la /private/var/...)
        for (NSURL *u in e) {
            [out addObject:u];
            {   NSString *pp = StripPriv(u.path);
                NSString *r = pp.length > base.length ? [pp substringFromIndex:base.length] : @"";
                [lv addObject:@([r componentsSeparatedByString:@"/"].count - 1)]; }
            if (!outBase) {
                NSString *up = u.path;
                outBase = [up hasPrefix:@"/private/"] && ![url.path hasPrefix:@"/private/"]
                          ? [@"/private" stringByAppendingString:url.path] : url.path;
            }
            NSString *p = StripPriv(u.path);
            if (p.length > base.length) [have addObject:[p substringFromIndex:base.length]];
        }
        if (out.count) LogLine(@"ENUM mau goc: %@", ((NSURL *)out.firstObject).path);
        NSUInteger added = 0;
        id de = f(self, _cmd, [NSURL fileURLWithPath:d isDirectory:YES], @[NSURLIsDirectoryKey], opts, nil);
        for (NSURL *u in de) {
            NSString *p = StripPriv(u.path);
            if (p.length <= dbase.length) continue;
            NSString *rel = [p substringFromIndex:dbase.length];      // dang "/abc/def.pak"
            if (SkipName(rel.lastPathComponent) || [have containsObject:rel]) continue;
            NSNumber *isDir = nil;
            [u getResourceValue:&isDir forKey:NSURLIsDirectoryKey error:nil];
            if (!outBase) outBase = [url.path hasPrefix:@"/var/"] ? [@"/private" stringByAppendingString:url.path] : url.path;
            NSURL *fake = [NSURL fileURLWithPath:[outBase stringByAppendingString:rel] isDirectory:isDir.boolValue];
            [out addObject:fake];
            [lv addObject:@([rel componentsSeparatedByString:@"/"].count - 1)];
            added++;
            if ([rel hasSuffix:@".pak"]) LogLine(@"ENUM them goi: %@", fake.path);
        }
        LogLine(@"enumeratorAtURL %@: %lu muc goc + %lu tu Documents/Data", url.path, (unsigned long)(out.count - added), (unsigned long)added);
        return [[D2Enum alloc] initWithArray:out levels:lv];
    } @catch (NSException *ex) {
        LogLine(@"h_enum loi: %@", ex.reason);
        return f(self, _cmd, url, keys, opts, handler);
    }
}


static int gTicks = 0;
#import "DOS2Cpu.h"
#import "DOS2Gpu.h"
#import "DOS2Mem.h"
#import "DOS2GameCenter.h"
#import "DOS2Prof.h"
#import "DOS2Queue.h"
#import "DOS2Warm.h"
#import "DOS2Pad.h"
#import "DOS2Video.h"
#import "DOS2Movie.h"
#import "DOS2Tutorial.h"
#import "DOS2Shader.h"
#import "DOS2Stable.h"
#import "DOS2Net.h"
#import "DOS2Doll.h"
// ---------- v3.8: dem FPS (dem so lan CAMetalLayer nextDrawable) + nhan tren man hinh ----------
static volatile int gFrames = 0;
static IMP orig_nextDrawable;
static id gFpsLabel;
static double gWinTime = 0, gWinMin = 0;   // cua so 10 giay
static int gWinFrames = 0, gWinN = 0;
static id h_nextDrawable(id self, SEL _cmd) {
    __atomic_add_fetch(&gFrames, 1, __ATOMIC_RELAXED);
    return ((id (*)(id, SEL))orig_nextDrawable)(self, _cmd);
}
#define MSG(T, ...) ((T)objc_msgSend)(__VA_ARGS__)
static void FpsTick(BOOL show) {
    int f = __atomic_exchange_n(&gFrames, 0, __ATOMIC_RELAXED);
    gFrameTotal += (uint64_t)f;
    static CFTimeInterval last = 0;
    CFTimeInterval now = CACurrentMediaTime(), dt = now - last;
    last = now;
    NSProcessInfoThermalState heat = [NSProcessInfo processInfo].thermalState;
    UpdateFpsCap(heat);
    UpdateServerCap();
    if (++gTicks == 20) { LogGfxReadback(); LogPlaceHeapStat(); }
    else if (gTicks == 120) LogPlaceHeapStat();
    if (gPakDirect) PakDirectApply();
    BOOL valid = dt > 0.5 && dt < 3.0;
    if (gLog) CpuTick(f / dt, valid && gTicks > 20);
    os_unfair_lock_lock(&gGpuLock); double gpuBusy = gGpuBusy; os_unfair_lock_unlock(&gGpuLock);
    ProfTick(f / dt, valid && gTicks > 20, gpuBusy, (int)heat);
    WarmTick(f / dt, valid && gTicks > 20);
    LiveTick(valid);
    @try { PadTick(); } @catch (NSException *ex) { LogLine(@"TAYCAM loi: %@", ex.reason); }
    if (valid) {                                 // bo qua luc app bi treo nen / luong chinh ban nap man
        double fps = f / dt;
        if (gWinN == 0 || fps < gWinMin) gWinMin = fps;
        gWinFrames += f; gWinTime += dt; gWinN++;
    }
    if (gWinN >= 10) {
        LogLine(@"FPS 10s: tb=%.1f thap=%.0f khoa=%d nhiet=%s", gWinFrames / gWinTime, gWinMin, gCapNow, ThermalName(heat));
        if (gLog) { CpuTick10(); LoadTick10(); ProfTick10(gFrameTotal); QueueTick10(gFrameTotal); ShaderTick10(); }
        gWinN = 0; gWinFrames = 0; gWinTime = 0;
    }
    static BOOL wasBench = NO;
    BOOL bench = gBench >= 0;
    if (wasBench && !bench && !show) MSG(void (*)(id, SEL), gFpsLabel, sel_registerName("removeFromSuperview"));
    wasBench = bench;
    if (!show && !bench) return;
    id app = MSG(id (*)(id, SEL), (id)objc_getClass("UIApplication"), sel_registerName("sharedApplication"));
    NSArray *wins = app ? MSG(NSArray *(*)(id, SEL), app, sel_registerName("windows")) : nil;
    id win = wins.firstObject;
    if (!win) return;
    if (!gFpsLabel) {
        id lbl = MSG(id (*)(id, SEL), (id)objc_getClass("UILabel"), sel_registerName("alloc"));
        lbl = MSG(id (*)(id, SEL, CGRect), lbl, sel_registerName("initWithFrame:"), (CGRect){{190, 4}, {110, 18}});
        id yellow = MSG(id (*)(id, SEL), (id)objc_getClass("UIColor"), sel_registerName("yellowColor"));
        id bg = MSG(id (*)(id, SEL, CGFloat, CGFloat), (id)objc_getClass("UIColor"), sel_registerName("colorWithWhite:alpha:"), 0.0, 0.55);
        id font = MSG(id (*)(id, SEL, CGFloat), (id)objc_getClass("UIFont"), sel_registerName("boldSystemFontOfSize:"), 12.0);
        MSG(void (*)(id, SEL, id), lbl, sel_registerName("setTextColor:"), yellow);
        MSG(void (*)(id, SEL, id), lbl, sel_registerName("setBackgroundColor:"), bg);
        MSG(void (*)(id, SEL, id), lbl, sel_registerName("setFont:"), font);
        MSG(void (*)(id, SEL, long), lbl, sel_registerName("setTextAlignment:"), 1L);
        MSG(void (*)(id, SEL, BOOL), lbl, sel_registerName("setUserInteractionEnabled:"), NO);
        gFpsLabel = lbl;
    }
    if (MSG(id (*)(id, SEL), gFpsLabel, sel_registerName("superview")) != win)
        MSG(void (*)(id, SEL, id), win, sel_registerName("addSubview:"), gFpsLabel);
    MSG(void (*)(id, SEL, id), win, sel_registerName("bringSubviewToFront:"), gFpsLabel);
    MSG(void (*)(id, SEL, id), gFpsLabel, sel_registerName("setText:"), bench ? [NSString stringWithFormat:@"ĐANG ĐO %d/%d", gBench + 1, kBenchSteps] : [NSString stringWithFormat:@"%d FPS", f]);
}
static void StartFpsCounter(BOOL show) {
    Class ml = objc_getClass("CAMetalLayer");
    Method m = ml ? class_getInstanceMethod(ml, sel_registerName("nextDrawable")) : NULL;
    if (!m) { LogLine(@"FPS: khong tim thay CAMetalLayer"); return; }
    orig_nextDrawable = method_setImplementation(m, (IMP)h_nextDrawable);
    dispatch_source_t t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(t, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), NSEC_PER_SEC, NSEC_PER_SEC / 20);
    dispatch_source_set_event_handler(t, ^{ @try { FpsTick(show); } @catch (NSException *ex) { } });
    dispatch_resume(t);
    static dispatch_source_t keep; keep = t;
}
// ---------- v3: tu "cai" tag ngay luc khoi dong (khong can ODR) ----------
static NSArray *AllTags(void) {
    NSMutableArray *a = [NSMutableArray array];
    NSDictionary *n = @{ @"extra": @4, @"origins": @2, @"shared": @2, @"sounds": @4,
                         @"textures": @3, @"video": @10, @"voice": @9 };
    for (NSString *k in n) for (int i = 0; i < [n[k] intValue]; i++) [a addObject:[NSString stringWithFormat:@"%@_%d", k, i]];
    return a;
}
static NSString *PrivVar(NSString *p) {
    if ([p hasPrefix:@"/var/"]) return [@"/private" stringByAppendingString:p];
    return p;
}
static void PreinstallTags(NSString *docs) {
    NSFileManager *fm = [NSFileManager defaultManager];
    NSUserDefaults *suite = [[NSUserDefaults alloc] initWithSuiteName:@"DOS2_ODR"];
    NSString *dataDir = PrivVar([docs stringByAppendingPathComponent:@"Data"]);
    [fm createDirectoryAtPath:dataDir withIntermediateDirectories:YES attributes:nil error:nil];
    int installed = 0, placeholders = 0, kept = 0;
    for (NSString *tag in AllTags()) {
        NSString *key = [NSString stringWithFormat:@"tag_downloaded_path_set_%@", tag];
        NSString *src = TagDir(tag);
        NSMutableArray *urls = [NSMutableArray array];
        NSDirectoryEnumerator *en = [fm enumeratorAtPath:src];
        NSString *rel;
        while ((rel = [en nextObject])) {
            BOOL isDir = NO;
            NSString *from = [src stringByAppendingPathComponent:rel];
            if (![fm fileExistsAtPath:from isDirectory:&isDir] || isDir) continue;
            NSString *to = [dataDir stringByAppendingPathComponent:rel];
            [fm createDirectoryAtPath:[to stringByDeletingLastPathComponent] withIntermediateDirectories:YES attributes:nil error:nil];
            [fm removeItemAtPath:to error:nil];
            NSError *e = nil;
            if ([fm moveItemAtPath:from toPath:to error:&e]) [urls addObject:[NSURL fileURLWithPath:to]];
            else LogLine(@"LOI chuyen %@: %@", rel, e.localizedDescription);
        }
        if (urls.count == 0 && gAutoEmpty) {
            NSString *ph = [dataDir stringByAppendingPathComponent:[NSString stringWithFormat:@"_placeholder_%@.txt", tag]];
            [[tag dataUsingEncoding:NSUTF8StringEncoding] writeToFile:ph atomically:YES];
            [urls addObject:[NSURL fileURLWithPath:ph]];
            placeholders++;
        }
        // Doc ban ghi cu cua game (co the la NSString hoac NSURL) va bat chuoc dinh dang
        NSData *old = [suite objectForKey:key];
        NSArray *prevItems = @[];
        if (old) {
            NSSet *classes = [NSSet setWithObjects:[NSSet class], [NSArray class], [NSURL class], [NSString class], nil];
            id prev = [NSKeyedUnarchiver unarchivedObjectOfClasses:classes fromData:old error:nil];
            if ([prev isKindOfClass:[NSSet class]]) prevItems = [(NSSet *)prev allObjects];
            else if ([prev isKindOfClass:[NSArray class]]) prevItems = prev;
            if (prevItems.count && [tag isEqualToString:@"extra_0"])
                LogLine(@"MAU ban ghi game (%@): class=%@ value=%@", tag, NSStringFromClass([prevItems[0] class]), prevItems[0]);
        }
        if (urls.count == 0) { if (old) kept++; continue; }
        BOOL useString = YES, relative = NO;
        if (prevItems.count) {
            id f = prevItems[0];
            useString = [f isKindOfClass:[NSString class]];
            if (useString) relative = ![(NSString *)f hasPrefix:@"/"];
        }
        NSMutableSet *set = [NSMutableSet set];
        for (NSURL *u in urls) {
            NSString *pth = u.path;
            if (!useString) [set addObject:u];
            else if (relative && [pth hasPrefix:dataDir]) [set addObject:[pth substringFromIndex:dataDir.length + 1]];
            else [set addObject:pth];
        }
        for (id it in prevItems) {
            NSString *pp = [it isKindOfClass:[NSURL class]] ? [(NSURL *)it path] : ([it isKindOfClass:[NSString class]] ? it : nil);
            if (!pp) continue;
            NSString *abs = [pp hasPrefix:@"/"] ? pp : [dataDir stringByAppendingPathComponent:pp];
            if ([fm fileExistsAtPath:abs]) [set addObject:it];
        }
        NSData *d = [NSKeyedArchiver archivedDataWithRootObject:set requiringSecureCoding:NO error:nil];
        if (d) { [suite setObject:d forKey:key]; installed++; }
        LogLine(@"PREINSTALL %@: %lu file", tag, (unsigned long)set.count);
    }
    [suite synchronize];
    LogLine(@"PREINSTALL xong: %d tag ghi, %d placeholder, %d giu nguyen", installed, placeholders, kept);
}

// ---------- v3.2: file .pak chep vao goc Documents (Apple Devices / iTunes) -> Documents/Data ----------
static void MoveRootPaks(NSString *docs) {
    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *dataDir = [docs stringByAppendingPathComponent:@"Data"];
    [fm createDirectoryAtPath:dataDir withIntermediateDirectories:YES attributes:nil error:nil];
    int moved = 0;
    for (NSString *n in [fm contentsOfDirectoryAtPath:docs error:nil]) {
        if (![[n.pathExtension lowercaseString] isEqualToString:@"pak"]) continue;
        NSString *from = [docs stringByAppendingPathComponent:n], *to = [dataDir stringByAppendingPathComponent:n];
        [fm removeItemAtPath:to error:nil];
        NSError *e = nil;
        if ([fm moveItemAtPath:from toPath:to error:&e]) moved++;
        else LogLine(@"LOI chuyen %@ vao Data: %@", n, e.localizedDescription);
    }
    NSMutableArray *have = [NSMutableArray array];
    for (NSString *n in [fm contentsOfDirectoryAtPath:dataDir error:nil])
        if ([[n.pathExtension lowercaseString] isEqualToString:@"pak"]) [have addObject:n];
    LogLine(@"PAK: chuyen %d file tu goc Documents; Documents/Data co %lu goi: %@", moved, (unsigned long)have.count, [have componentsJoinedByString:@","]);
}

static int PadGameMode(void) {                    // hang don vi: che do; +10 = game da khoa, khong tu doi che do nua
    return gEngineOK ? *(int *volatile)(kVA_InputMode + gSlide) + (*(uint8_t *volatile)(kVA_InputMode + 4 + gSlide) ? 0 : 10) : -1;
}
static float PadGameDead(void) {
    uint8_t *c = gEngineOK ? *(uint8_t *volatile *)(kVA_InputCfg + gSlide) : NULL;
    int v = c ? *(int *volatile)(c + 0x50) : -1;
    return v >= 0 && v < 32767 ? v / 32767.0f : -1;
}

static void *(*gCamOld)(void *, void *, void *, void *);
static void *h_camUpdate(void *cam, void *a, void *b, void *c) {   // luong game, moi khung
    float *sp = (float *)((uint8_t *)cam + 0x420), want = PdCamSpeed(*sp, PadGameMode() % 10 == 1);
    if (*sp != want) *sp = want;
    return gCamOld(cam, a, b, c);
}
static void PadCamera(void) {                     // nang toc do xoay toi da khi vuot; khong khop thi thoi, van xoay duoc nhung cham hon
    uint64_t *slot = (uint64_t *)(kVA_CamVt + 0x30 + gSlide), fn = kVA_CamUpdate + gSlide;
    BOOL ok = gEngineOK && CodeAt(kVA_CamUpdate) == 0xd10703ff && *slot == fn;
    if (ok) { gCamOld = (void *(*)(void *, void *, void *, void *))fn; __atomic_store_n(slot, (uint64_t)h_camUpdate, __ATOMIC_RELEASE); }
    LogLine(@"TAYCAM: nang toc do xoay camera=%d", ok);
}

__attribute__((constructor)) static void DOS2ODRInit(void) {
    @autoreleasepool {
        NSUserDefaults *ud = [NSUserDefaults standardUserDefaults];
        [ud registerDefaults:@{ @"odr_bypass": @YES, @"fake_free_space": @YES, @"odr_log": @YES, @"odr_auto_empty": @YES, @"odr_preinstall": @YES, @"odr_log_files": @NO, @"gfx_preset": @NO, @"gfx_scale": @0, @"gfx_fps": @0, @"gfx_show_fps": @NO, @"gfx_thermal_cap": @YES, @"gfx_server_fps": @0, @"gfx_bench": @NO, @"mem_trace": @YES, @"gc_skip": @YES, @"gfx_heap_grow": @YES, @"gfx_heap_slim": @YES, @"gfx_shader_cache": @YES, @"mem_swap": @YES, @"swap_trace": @NO, @"net_fix": @YES, @"doll_probe": @YES, @"pak_direct": @NO, @"stable_v323": @NO, @"cpu_prof": @YES, @"gpu_queue": @0, @"pad_on": @YES, @"cpu_workers": @YES }];
        gStable = [ud boolForKey:@"stable_v323"];
        gFakeFree = [ud boolForKey:@"fake_free_space"];
        BOOL logOn = [ud boolForKey:@"odr_log"];
        gLogFiles = logOn && [ud boolForKey:@"odr_log_files"];
        gSeen = [NSMutableSet set];
        gLogQ = dispatch_queue_create("dos2odr.log", DISPATCH_QUEUE_SERIAL);

        NSString *docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
        NSString *docData = [docs stringByAppendingPathComponent:@"Data"];
        [[NSFileManager defaultManager] createDirectoryAtPath:docData withIntermediateDirectories:YES attributes:nil error:nil];
        if (logOn) gLog = fopen([docs stringByAppendingPathComponent:@"dos2odr.log"].fileSystemRepresentation, "w");

        NSString *bundleData = [[NSBundle mainBundle].bundlePath stringByAppendingPathComponent:@"Data"];
        strlcpy(gBD, bundleData.fileSystemRepresentation, sizeof gBD);
        gBDlen = strlen(gBD);
        strlcpy(gDD, docData.fileSystemRepresentation, sizeof gDD);

        struct rebinding rb[] = {
            {"open", (void *)my_open, (void **)&orig_open},
            {"fopen", (void *)my_fopen, (void **)&orig_fopen},
            {"stat", (void *)my_stat, (void **)&orig_stat},
            {"lstat", (void *)my_lstat, (void **)&orig_lstat},
            {"access", (void *)my_access, (void **)&orig_access},
            {"opendir", (void *)my_opendir, (void **)&orig_opendir},
            {"statfs", (void *)my_statfs, (void **)&orig_statfs},
        };
        rebind_symbols(rb, sizeof rb / sizeof rb[0]);

        gOdrDir = [docs stringByAppendingPathComponent:@"ODR"];
        [[NSFileManager defaultManager] createDirectoryAtPath:gOdrDir withIntermediateDirectories:YES attributes:nil error:nil];
        gAutoEmpty = [ud boolForKey:@"odr_auto_empty"];
        [ud setBool:NO forKey:@"clear_on_demand_resources_on_start"];   // v3.17: bo muc nay khoi Cai dat, luon tat de khong bao gio xoa Documents/Data
        @try { StartFpsCounter([ud boolForKey:@"gfx_show_fps"]); } @catch (NSException *ex) { }
        [ud setBool:NO forKey:@"gfx_bench"];         // chi do khi nguoi dung bat luc dang choi
        ReadServerConfig();
        ReadLiveConfig();
        [[NSNotificationCenter defaultCenter] addObserverForName:NSUserDefaultsDidChangeNotification object:nil queue:nil
                                                      usingBlock:^(NSNotification *n) { (void)n; ReadServerConfig(); ReadLiveConfig(); }];
        // v3.21: iOS khong bao cho game khi doi trong app Cai dat, nen tu doc lai moi lan quay lai game
        [[NSNotificationCenter defaultCenter] addObserverForName:@"UIApplicationDidBecomeActiveNotification" object:nil queue:nil
                                                      usingBlock:^(NSNotification *n) { (void)n; [[NSUserDefaults standardUserDefaults] synchronize]; ReadServerConfig(); ReadLiveConfig(); ReadFpsConfig(); }];
        @try { InstallEngineHooks(); } @catch (NSException *ex) { LogLine(@"ENGINE loi: %@", ex.reason); }
        if (gEngineOK) gPlacePtrAddr = (const uint64_t *)(kVA_PlacePtr + gSlide);
        if ([ud boolForKey:@"gc_skip"]) { @try { InstallGameCenterSkip(); } @catch (NSException *ex) { LogLine(@"GC loi: %@", ex.reason); } }
        if (logOn) { @try { InstallGpuTimer(); } @catch (NSException *ex) { LogLine(@"GPU loi: %@", ex.reason); } }
        @try { InstallHeapHooks([ud boolForKey:@"gfx_heap_grow"], NewOn(ud, @"gfx_heap_slim")); } @catch (NSException *ex) { LogLine(@"HEAP loi: %@", ex.reason); }
        if (NewOn(ud, @"gfx_shader_cache")) { @try { InstallShaderCache(docs); } @catch (NSException *ex) { LogLine(@"SHADER loi: %@", ex.reason); } }
        if ([ud boolForKey:@"mem_swap"]) { @try { InstallSwap(NSTemporaryDirectory()); } @catch (NSException *ex) { LogLine(@"SWAP loi: %@", ex.reason); } }
        if (logOn && [ud boolForKey:@"swap_trace"]) { @try { StartWarm(NO); }   // v3.24 (1.6): chi quet mincore khi bat do de bot ~1 ms CPU/khung
            @catch (NSException *ex) { LogLine(@"GIUNONG loi: %@", ex.reason); } }
        if (logOn && [ud boolForKey:@"mem_trace"]) { @try { StartMemTrace(); } @catch (NSException *ex) { LogLine(@"RAM loi: %@", ex.reason); } }
        { @try { InstallQueue((int)[ud integerForKey:@"gpu_queue"]); } @catch (NSException *ex) { LogLine(@"HANGDOI loi: %@", ex.reason); } }
        BOOL qosOn = NO;
        if ([ud boolForKey:@"cpu_workers"]) { @try { qosOn = InstallQos(); } @catch (NSException *ex) { LogLine(@"LUONGPHU loi: %@", ex.reason); } }
        if (logOn && [ud boolForKey:@"cpu_prof"]) { @try { StartProf(docs); } @catch (NSException *ex) { LogLine(@"PROF loi: %@", ex.reason); } }
        gPdMode = PadGameMode; gPdGameDead = PadGameDead;
        if ([ud boolForKey:@"pad_on"]) @try { PadInstall(); PadCamera(); } @catch (NSException *ex) { LogLine(@"TAYCAM loi: %@", ex.reason); }
        gToast = PdToast;
        @try { InstallVideo(); if ([ud boolForKey:@"pad_on"] && InstallDialogHide()) PdEyeInstall(DlgOnScreen, &gDlgOff); } @catch (NSException *ex) { LogLine(@"VIDEO loi: %@", ex.reason); }
        @try { InstallMovie(); } @catch (NSException *ex) { LogLine(@"PHIM loi: %@", ex.reason); }
        @try { InstallTutorialFix(); } @catch (NSException *ex) { LogLine(@"HUONGDAN loi: %@", ex.reason); }
        if (NewOn(ud, @"net_fix")) { @try { InstallNet(); } @catch (NSException *ex) { LogLine(@"MANG loi: %@", ex.reason); } }
        if (logOn && NewOn(ud, @"doll_probe")) { @try { InstallDollProbe(); } @catch (NSException *ex) { LogLine(@"BUPBE loi: %@", ex.reason); } }
        gPakDirect = NewOn(ud, @"pak_direct");
        @try { MoveRootPaks(docs); } @catch (NSException *ex) { LogLine(@"MoveRootPaks loi: %@", ex.reason); }
        if ([ud boolForKey:@"odr_preinstall"]) {
            @try { PreinstallTags(docs); }
            @catch (NSException *ex) { LogLine(@"PREINSTALL LOI (bo qua): %@", ex.reason); }
        }
        if ([ud boolForKey:@"odr_bypass"]) {
            Class c = NSClassFromString(@"NSBundleResourceRequest");
            orig_begin = Swz(c, @selector(beginAccessingResourcesWithCompletionHandler:), (IMP)h_begin);
            orig_cond = Swz(c, @selector(conditionallyBeginAccessingResourcesWithCompletionHandler:), (IMP)h_cond);
            Swz(c, @selector(endAccessingResources), (IMP)h_end);
            Swz(c, @selector(progress), (IMP)h_progress);
            orig_pathfor = Swz([NSBundle class], @selector(pathForResource:ofType:), (IMP)h_pathfor);
            orig_copyurl = Swz([NSFileManager class], @selector(copyItemAtURL:toURL:error:), (IMP)h_copyurl);
            orig_copypath = Swz([NSFileManager class], @selector(copyItemAtPath:toPath:error:), (IMP)h_copypath);
        }
        if (gFakeFree) {
            Method m1 = class_getInstanceMethod([NSFileManager class], @selector(attributesOfFileSystemForPath:error:));
            if (m1) orig_fsattr = method_setImplementation(m1, (IMP)h_fsattr);
        }
        {
            Method m2 = class_getInstanceMethod([NSURL class], @selector(getResourceValue:forKey:error:));
            if (m2) orig_urlres = method_setImplementation(m2, (IMP)h_urlres);
            gBDs = [NSString stringWithUTF8String:gBD];
            gDDs = [NSString stringWithUTF8String:gDD];
            orig_contents = Swz([NSFileManager class], @selector(contentsOfDirectoryAtPath:error:), (IMP)h_contents);
            orig_fexists = Swz([NSFileManager class], @selector(fileExistsAtPath:), (IMP)h_fexists);
            orig_fexistsdir = Swz([NSFileManager class], @selector(fileExistsAtPath:isDirectory:), (IMP)h_fexistsdir);
            orig_itemattr = Swz([NSFileManager class], @selector(attributesOfItemAtPath:error:), (IMP)h_itemattr);
            orig_enum = Swz([NSFileManager class], @selector(enumeratorAtURL:includingPropertiesForKeys:options:errorHandler:), (IMP)h_enum);
        }
        LogLine(@"Loaded v3.26. nhu_v323=%d odr_bypass=%d fake_free=%d log_tung_file=%d auto_empty=%d fps=%d ha_khi_nong=%d nhip_server=%d gc_skip=%d mem_trace=%d heap_grow=%d heap_slim=%d shader_cache=%d swap=%d swap_trace=%d pak_direct=%d cpu_prof=%d gpu_queue=%d cpu_workers=%d pad_on=%d", gStable, [ud boolForKey:@"odr_bypass"], gFakeFree, gLogFiles, gAutoEmpty, gFpsWant, gThermalCap, gServerWant, [ud boolForKey:@"gc_skip"], [ud boolForKey:@"mem_trace"], gHeapGrow, gHeapSlim, gPsoOn, gSwapOn, [ud boolForKey:@"swap_trace"], gPakDirect, gPfFd >= 0, gQueueOn ? gQueueSlots : 32, qosOn, [ud boolForKey:@"pad_on"]);
        LogLine(@"ODR dir   = %@", gOdrDir);
        LogLine(@"bundle Data = %s", gBD);
        LogLine(@"docs   Data = %s", gDD);
    }
}
