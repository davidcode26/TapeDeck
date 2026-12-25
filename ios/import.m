/* A whole folder of songs from the Files app: iCloud Drive, OneDrive, Google Drive, a drive in the plug, whatever shows up there.
 * iOS hands over the folder, not its files; they are fetched here one by one and copied below the app's own folder, under the
 * picked folder's name, so nothing has to fit anywhere twice for long and a big library doesn't hang in a share sheet.
 *
 * It goes on by itself: the folder is remembered (a bookmark) until all of it has been gone through, so after the app was closed,
 * or the network was away, it starts again where files are still missing. A file that is there already with the same size is
 * passed over. Only what the deck plays is taken, with the covers and lyrics beside it. */
#define CARD_C                                          /* fopen and the others are iOS's here */
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <BackgroundTasks/BackgroundTasks.h>
#include <stdatomic.h>
#include <os/lock.h>
#include "ios.h"
#include "chip.h"
#include "mac.h"
#include "audiofiles/media_read.h"
#include "ui/ui.h"
#include "work/printer.h"

#define MARK @"import.folder"                           /* the bookmark of the folder that is being taken in */
#define LATER @"local.tapedeck.ios.import"                /* the work iOS lets the app do by itself, at night on the charger; also in Info.plist */
#define SPARE (500ull << 20)                            /* so much stays free on the iPhone */
static const char *TAG = "import";
static dispatch_queue_t s_q;
static _Atomic bool s_runs, s_stop;
static uint32_t s_songs, s_failed, s_row;               /* s_row: failures one after another */
static uint64_t s_bytes;
static CFAbsoluteTime s_said;
static void (^s_done)(bool all);                        /* told when a run ends */

static void note(const char *m) { if (mac_ready) ui_note(m); }       /* started by iOS in the background, the deck may not be up */
static CFAbsoluteTime s_scanned;
static void scan(void) { if (mac_ready) { s_scanned = CFAbsoluteTimeGetCurrent(); ios_scan_now(); } }      /* not ios_scan_soon: the folder isn't quiet while this runs */
/* Asks iOS to start the app again for this when the iPhone is on the charger and has a network: when, and for how long, is its choice */
static bool unprinted(void) { uint32_t done, all; return mac_ready && printer_count(&done, &all) && done < all; }      /* songs wait for their AudioPrint */
static void later(void)
{
    if (![NSUserDefaults.standardUserDefaults dataForKey:MARK] && !unprinted()) return;
    BGProcessingTaskRequest *r = [[BGProcessingTaskRequest alloc] initWithIdentifier:LATER];
    r.requiresNetworkConnectivity = YES;
    r.requiresExternalPower = YES;
    NSError *e = nil;
    if (![BGTaskScheduler.sharedScheduler submitTaskRequest:r error:&e]) ESP_LOGW(TAG, "no work for later: %s", e.localizedDescription.UTF8String);
}

static bool wanted(NSString *name)
{
    if ([name hasPrefix:@"."]) return false;
    if (media_fmt_from_path(name.fileSystemRepresentation) != MF_UNKNOWN) return true;
    NSString *x = name.pathExtension.lowercaseString;
    return [x isEqualToString:@"lrc"] || [x isEqualToString:@"jpg"] || [x isEqualToString:@"jpeg"] || [x isEqualToString:@"png"];
}

/* What iOS itself calls free: with what it clears away when room is wanted (caches, what can be fetched again), which the plain
 * count of free blocks leaves out. Asked at most every 5 s; 0: it doesn't say */
uint64_t ios_room(void)
{
    static uint64_t was;
    static CFAbsoluteTime when;
    static os_unfair_lock lock = OS_UNFAIR_LOCK_INIT;
    os_unfair_lock_lock(&lock);
    const CFAbsoluteTime t = CFAbsoluteTimeGetCurrent();
    if (!when || t - when > 5) {
        NSURL *u = [NSURL fileURLWithPath:@(ios_docs)];
        NSNumber *n = nil;
        [u removeCachedResourceValueForKey:NSURLVolumeAvailableCapacityForImportantUsageKey];
        was = [u getResourceValue:&n forKey:NSURLVolumeAvailableCapacityForImportantUsageKey error:nil] ? n.unsignedLongLongValue : 0;
        when = t;
    }
    const uint64_t r = was;
    os_unfair_lock_unlock(&lock);
    return r;
}
static uint64_t room(void)
{
    const uint64_t r = ios_room();
    if (r) return r;
    NSDictionary *a = [NSFileManager.defaultManager attributesOfFileSystemForPath:@(ios_docs) error:nil];
    return [a[NSFileSystemFreeSize] unsignedLongLongValue];
}

static void say(NSString *name, bool now)
{
    const CFAbsoluteTime t = CFAbsoluteTimeGetCurrent();
    if (!now && t - s_said < 15) return;
    s_said = t;
    char m[160];
    snprintf(m, sizeof m, "Importing \"%.40s\": %u songs so far, %.1f GB", name.UTF8String, (unsigned)s_songs, (double)s_bytes / 1e9);
    note(m);
}

/* One file. False: it makes no sense to go on (no room, or nothing can be fetched any more) */
static bool fetch(NSURL *u, NSString *to, NSString *name)
{
    NSFileManager *m = NSFileManager.defaultManager;
    NSNumber *size = nil;
    [u getResourceValue:&size forKey:NSURLFileSizeKey error:nil];
    NSDictionary *have = [m attributesOfItemAtPath:to error:nil];
    if (have && (!size || [have[NSFileSize] unsignedLongLongValue] == size.unsignedLongLongValue)) return true;      /* it is here already */
    if (size && room() < size.unsignedLongLongValue + SPARE) { note("The import stopped: the iPhone is full"); return false; }
    NSString *part = [[to stringByDeletingLastPathComponent] stringByAppendingPathComponent:[@".import-" stringByAppendingString:NSUUID.UUID.UUIDString]];
    __block NSError *e = nil;
    NSError *none = nil;
    [[NSFileCoordinator new] coordinateReadingItemAtURL:u options:NSFileCoordinatorReadingWithoutChanges error:&none byAccessor:^(NSURL *now) {      /* waits until its provider has fetched it */
        NSError *x = nil;
        if (![m copyItemAtURL:now toURL:[NSURL fileURLWithPath:part] error:&x]) e = x;
    }];
    if (!none && !e) {
        [m removeItemAtPath:to error:nil];              /* an older one of another size */
        NSError *x = nil;
        if (![m moveItemAtPath:part toPath:to error:&x]) e = x;
    }
    if (none || e) {
        [m removeItemAtPath:part error:nil];
        ESP_LOGW(TAG, "%s: %s", u.lastPathComponent.UTF8String, (none ?: e).localizedDescription.UTF8String);
        s_failed++;
        if (++s_row >= 8) { note("The import waits: the files can't be fetched now. It goes on when Tape Deck is opened again"); return false; }
        return true;
    }
    s_row = 0;
    if (media_fmt_from_path(to.fileSystemRepresentation) != MF_UNKNOWN) { s_songs++; if (CFAbsoluteTimeGetCurrent() - s_scanned > 120) scan(); }       /* what has come is in the library within two minutes */
    s_bytes += size.unsignedLongLongValue;
    say(name, false);
    return true;
}

/* A folder and those in it. Its provider is asked for the list, which may have to come over the network. False: stop */
static bool walk(NSURL *dir, NSString *to, NSString *name, int depth)
{
    NSFileManager *m = NSFileManager.defaultManager;
    __block NSArray<NSURL *> *in = nil;
    NSError *none = nil;
    [[NSFileCoordinator new] coordinateReadingItemAtURL:dir options:NSFileCoordinatorReadingWithoutChanges error:&none byAccessor:^(NSURL *now) {
        in = [m contentsOfDirectoryAtURL:now includingPropertiesForKeys:@[NSURLIsDirectoryKey, NSURLFileSizeKey] options:0 error:nil];
    }];
    if (!in) { ESP_LOGW(TAG, "%s can't be read", dir.lastPathComponent.UTF8String); s_failed++; return ++s_row < 8; }
    in = [in sortedArrayUsingComparator:^(NSURL *a, NSURL *b) { return [a.lastPathComponent compare:b.lastPathComponent]; }];
    bool made = false;
    for (NSURL *u in in) {
        if (s_stop) return false;
        NSNumber *is = nil;
        [u getResourceValue:&is forKey:NSURLIsDirectoryKey error:nil];
        NSString *n = u.lastPathComponent.precomposedStringWithCanonicalMapping, *p = [to stringByAppendingPathComponent:n];
        if (is.boolValue) { if (depth < 16 && ![n hasPrefix:@"."] && !walk(u, p, name, depth + 1)) return false; continue; }
        if (!wanted(n)) continue;
        if (!made) { [m createDirectoryAtPath:to withIntermediateDirectories:YES attributes:nil error:nil]; made = true; }
        @autoreleasepool { if (!fetch(u, p, name)) return false; }
    }
    return true;
}

static void run(NSURL *root)
{
    if (atomic_exchange(&s_runs, true)) return;
    s_stop = false;
    dispatch_async(s_q, ^{
        for (int i = 0; !mac_ready && i < 50; i++) usleep(100000);
        __block UIBackgroundTaskIdentifier bg = UIBackgroundTaskInvalid;
        dispatch_sync(dispatch_get_main_queue(), ^{
            UIApplication.sharedApplication.idleTimerDisabled = YES;         /* the screen stays on: iOS stops an app soon after it goes dark */
            bg = [UIApplication.sharedApplication beginBackgroundTaskWithName:@"import" expirationHandler:^{ s_stop = true; }];
        });
        NSString *name = root.lastPathComponent.precomposedStringWithCanonicalMapping;
        s_songs = s_failed = s_row = 0;
        s_bytes = 0;
        const bool lent = [root startAccessingSecurityScopedResource];
        say(name, true);
        const bool all = walk(root, [@(ios_docs) stringByAppendingPathComponent:name], name, 0);
        if (lent) [root stopAccessingSecurityScopedResource];
        const bool stopped = s_stop;
        if (all && !s_failed) [NSUserDefaults.standardUserDefaults removeObjectForKey:MARK];     /* else it is gone through again next time */
        scan();
        char msg[200];
        if (all) {
            if (s_failed) snprintf(msg, sizeof msg, "Imported %u songs; %u files couldn't be fetched. They are tried again when Tape Deck is opened", (unsigned)s_songs, (unsigned)s_failed);
            else snprintf(msg, sizeof msg, "Imported \"%.40s\": %u new songs, %.1f GB", name.UTF8String, (unsigned)s_songs, (double)s_bytes / 1e9);
            note(msg);
        } else if (stopped) note("The import stopped. It goes on when Tape Deck is opened again");
        ESP_LOGI(TAG, "%s: %u songs, %u failed, %s", name.UTF8String, (unsigned)s_songs, (unsigned)s_failed, all ? "all gone through" : "stopped");
        dispatch_sync(dispatch_get_main_queue(), ^{
            UIApplication.sharedApplication.idleTimerDisabled = NO;
            [UIApplication.sharedApplication endBackgroundTask:bg];
        });
        s_runs = false;
        void (^done)(bool) = s_done;
        s_done = nil;
        if (done) done(all && !s_failed);
        later();
    });
}

@interface Picked : NSObject <UIDocumentPickerDelegate>
@end
@implementation Picked
- (void)documentPicker:(UIDocumentPickerViewController *)c didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls
{
    NSURL *u = urls.firstObject;
    if (!u) return;
    const bool lent = [u startAccessingSecurityScopedResource];
    NSData *mark = [u bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nil];
    if (lent) [u stopAccessingSecurityScopedResource];
    if (mark) [NSUserDefaults.standardUserDefaults setObject:mark forKey:MARK];       /* without it: this once, and not again after a restart */
    later();
    run(u);
}
@end

/* The button: iOS's own list of places, to pick a folder in. While one is taken in, it stops that */
void ios_import_pick(void)
{
    if (s_runs) { s_stop = true; [NSUserDefaults.standardUserDefaults removeObjectForKey:MARK]; note("Stopping the import…"); return; }
    dispatch_async(dispatch_get_main_queue(), ^{
        static Picked *d;
        if (!d) d = [Picked new];
        UIViewController *top = nil;
        for (UIScene *s in UIApplication.sharedApplication.connectedScenes) if ([s isKindOfClass:UIWindowScene.class]) top = ((UIWindowScene *)s).windows.firstObject.rootViewController;
        if (!top || top.presentedViewController) return;
        UIDocumentPickerViewController *c = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypeFolder]];
        c.delegate = d;
        [top presentViewController:c animated:YES completion:nil];
    });
}
bool ios_importing(void) { return s_runs; }
void ios_import_later(void) { later(); }

static bool again(void (^done)(bool))
{
    NSData *mark = [NSUserDefaults.standardUserDefaults dataForKey:MARK];
    if (!mark) return false;
    BOOL stale = NO;
    NSURL *u = [NSURL URLByResolvingBookmarkData:mark options:0 relativeToURL:nil bookmarkDataIsStale:&stale error:nil];
    if (!u) { [NSUserDefaults.standardUserDefaults removeObjectForKey:MARK]; return false; }
    if (s_runs) return false;
    s_done = done;
    run(u);
    return true;
}

/* At the start: one that didn't get to its end goes on; and iOS is told what to call when it has time for it */
void ios_import_start(void)
{
    s_q = dispatch_queue_create("import", DISPATCH_QUEUE_SERIAL);
    [BGTaskScheduler.sharedScheduler registerForTaskWithIdentifier:LATER usingQueue:nil launchHandler:^(BGTask *t) {
        t.expirationHandler = ^{ s_stop = true; };           /* iOS wants the time back: the file in hand is finished, the rest is for the next time */
        /* after the copying, the songs are listed and get their AudioPrints: the deck does that by itself as long as the app runs */
        void (^then)(bool) = ^(bool all) {
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                for (int quiet = 0; !s_stop && quiet < 12; quiet = unprinted() ? 0 : quiet + 1) sleep(5);
                later();
                [t setTaskCompletedWithSuccess:all && !unprinted()];
            });
        };
        s_stop = false;
        ios_deck_start();
        if (s_runs) s_done = then;
        else if (!again(then)) then(true);
    }];
    again(nil);
}
