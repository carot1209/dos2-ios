// DOS2ODR - vá On-Demand Resources cho Divinity: Original Sin 2 (bản iPad chạy trên iPhone)
//  1. Ép NSBundleResourceRequest luôn báo "đã có dữ liệu" (không xin App Store).
//  2. Chuyển hướng file: nếu game mở <app>/Data/... mà file không có trong app,
//     thì lấy từ <Documents>/Data/... (bạn chép dữ liệu vào đó qua app Tệp).
//  3. Báo dung lượng trống giả (để qua bước kiểm tra "needs at least X GB").
//  4. Ghi log ra <Documents>/dos2odr.log và syslog (tiền tố [DOS2ODR]).
// Các công tắc nằm trong Cài đặt iOS -> Divinity 2.

#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <os/lock.h>
#include "fishhook.h"

static char gBD[1024];   // <bundle>/Data
static size_t gBDlen = 0;
static char gDD[1024];   // <Documents>/Data
static FILE *gLog = NULL;
static dispatch_queue_t gLogQ;
static BOOL gFakeFree = YES;
static BOOL gLogFiles = YES;
static NSMutableSet *gSeen;
static os_unfair_lock gSeenLock = OS_UNFAIR_LOCK_INIT;

static int (*orig_open)(const char *, int, ...);
static FILE *(*orig_fopen)(const char *, const char *);
static int (*orig_stat)(const char *, struct stat *);
static int (*orig_lstat)(const char *, struct stat *);
static int (*orig_access)(const char *, int);
static DIR *(*orig_opendir)(const char *);
static int (*orig_statfs)(const char *, struct statfs *);

static void LogLine(NSString *fmt, ...) NS_FORMAT_FUNCTION(1, 2);
static void LogLine(NSString *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    NSString *s = [[NSString alloc] initWithFormat:fmt arguments:ap];
    va_end(ap);
    NSLog(@"[DOS2ODR] %@", s);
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
    char buf[1024]; int r;
    const char *p = Redirect(path, buf, sizeof buf, &r);
    Note("stat", path, p, r);
    return orig_stat(p, st);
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
static void h_begin(id self, SEL _cmd, void (^handler)(NSError *)) {
    LogLine(@"ODR beginAccessing %@", [TagsOf(self) componentsJoinedByString:@","]);
    if (handler) dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{ handler(nil); });
}
static void h_cond(id self, SEL _cmd, void (^handler)(BOOL)) {
    LogLine(@"ODR conditionallyBegin %@", [TagsOf(self) componentsJoinedByString:@","]);
    if (handler) dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{ handler(YES); });
}
static void h_end(id self, SEL _cmd) { }
static NSProgress *h_progress(id self, SEL _cmd) {
    NSProgress *p = [NSProgress progressWithTotalUnitCount:1];
    p.completedUnitCount = 1;
    return p;
}
static void Swz(Class c, SEL s, IMP imp) {
    Method m = class_getInstanceMethod(c, s);
    if (m) method_setImplementation(m, imp);
    else LogLine(@"Khong tim thay method %@", NSStringFromSelector(s));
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
    BOOL ok = ((BOOL (*)(id, SEL, id *, NSURLResourceKey, NSError **))orig_urlres)(self, _cmd, value, key, err);
    if (gFakeFree && ok && value &&
        ([key isEqualToString:NSURLVolumeAvailableCapacityKey] ||
         [key isEqualToString:NSURLVolumeAvailableCapacityForImportantUsageKey] ||
         [key isEqualToString:NSURLVolumeAvailableCapacityForOpportunisticUsageKey])) {
        *value = @(200LL * 1024 * 1024 * 1024);
    }
    return ok;
}

__attribute__((constructor)) static void DOS2ODRInit(void) {
    @autoreleasepool {
        NSUserDefaults *ud = [NSUserDefaults standardUserDefaults];
        [ud registerDefaults:@{ @"odr_bypass": @YES, @"fake_free_space": @YES, @"odr_log": @YES }];
        gFakeFree = [ud boolForKey:@"fake_free_space"];
        gLogFiles = [ud boolForKey:@"odr_log"];
        gSeen = [NSMutableSet set];
        gLogQ = dispatch_queue_create("dos2odr.log", DISPATCH_QUEUE_SERIAL);

        NSString *docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
        NSString *docData = [docs stringByAppendingPathComponent:@"Data"];
        [[NSFileManager defaultManager] createDirectoryAtPath:docData withIntermediateDirectories:YES attributes:nil error:nil];
        if (gLogFiles) gLog = fopen([docs stringByAppendingPathComponent:@"dos2odr.log"].fileSystemRepresentation, "w");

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

        if ([ud boolForKey:@"odr_bypass"]) {
            Class c = NSClassFromString(@"NSBundleResourceRequest");
            Swz(c, @selector(beginAccessingResourcesWithCompletionHandler:), (IMP)h_begin);
            Swz(c, @selector(conditionallyBeginAccessingResourcesWithCompletionHandler:), (IMP)h_cond);
            Swz(c, @selector(endAccessingResources), (IMP)h_end);
            Swz(c, @selector(progress), (IMP)h_progress);
        }
        if (gFakeFree) {
            Method m1 = class_getInstanceMethod([NSFileManager class], @selector(attributesOfFileSystemForPath:error:));
            if (m1) orig_fsattr = method_setImplementation(m1, (IMP)h_fsattr);
            Method m2 = class_getInstanceMethod([NSURL class], @selector(getResourceValue:forKey:error:));
            if (m2) orig_urlres = method_setImplementation(m2, (IMP)h_urlres);
        }
        LogLine(@"Loaded. odr_bypass=%d fake_free=%d log=%d", [ud boolForKey:@"odr_bypass"], gFakeFree, gLogFiles);
        LogLine(@"bundle Data = %s", gBD);
        LogLine(@"docs   Data = %s", gDD);
    }
}
