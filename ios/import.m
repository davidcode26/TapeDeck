/* A whole folder of songs from the Files app: iCloud Drive, OneDrive, Google Drive, a drive in the plug, whatever shows up there.
 * iOS hands over the folder, not its files; they are fetched here one by one and copied below the app's own folder, under the
 * picked folder's name, so nothing has to fit anywhere twice for long and a big library doesn't hang in a share sheet.
 *
 * It goes on by itself: the folder is remembered (a bookmark) until all of it has been gone through, so after the app was closed,
 * or the network was away, it starts again where files are still missing. A file that is there already with the same size is
 * passed over, and so is a song that lies in another place here already (have.h): the same folder may come under another name, or
 * another way. Only what the deck plays is taken, with the covers and lyrics beside it. */
#define CARD_C                                          /* fopen and the others are iOS's here */
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <BackgroundTasks/BackgroundTasks.h>
#include <stdatomic.h>
#include <os/lock.h>
#include "ios.h"
#include "have.h"
#include "chip.h"
#include "mac.h"
#include "audiofiles/media_read.h"
#include "ui/ui.h"
#include "work/listener.h"
#include "work/printer.h"

#define MARK @"import.folder"                           /* the bookmark of the folder that is being taken in */
#define LATER @"local.tapedeck.ios.import"                /* the work iOS lets the app do by itself, at night on the charger; also in Info.plist */
#define TWICE @"import-twice.plist"                      /* what turned out to be here already once it was fetched: not fetched again. Its place: where it is */
#define SPARE (500ull << 20)                            /* so much stays free on the iPhone */
static const char *TAG = "import";
static dispatch_queue_t s_q;
static _Atomic bool s_runs, s_stop;
static uint32_t s_songs, s_failed, s_row;               /* s_row: failures one after another */
static uint64_t s_bytes;
static uint32_t s_there;                                /* songs that are in their place here already */
static uint32_t s_twice;                                /* songs that are here already in another place */
static have_t *s_have;
static NSMutableDictionary<NSString *, NSString *> *s_was;       /* TWICE */
static CFAbsoluteTime s_said;
static void (^s_done)(bool all);                        /* told when a run ends */

/* What waits for a cloud drive to hand something over. That can take for ever: iCloud doesn't answer without a network, or for a file it has
 * lost. So stopping calls it off, or the import would never end, and no other could begin */
static NSFileCoordinator *s_waits;
static os_unfair_lock s_waits_lock = OS_UNFAIR_LOCK_INIT;
static NSFileCoordinator *waits(NSFileCoordinator *c)
{
    os_unfair_lock_lock(&s_waits_lock);
    s_waits = c;
    os_unfair_lock_unlock(&s_waits_lock);
    if (s_stop) [c cancel];                             /* asked to stop just before */
    return c;
}
static void stop(void)
{
    s_stop = true;
    os_unfair_lock_lock(&s_waits_lock);
    NSFileCoordinator *c = s_waits;
    os_unfair_lock_unlock(&s_waits_lock);
    [c cancel];
}

static void note(const char *m) { if (mac_ready) ui_flash(m); }       /* started by iOS in the background, the deck may not be up */
static CFAbsoluteTime s_scanned;
static bool s_new;                                      /* songs came since the library was told */
static void scan(void) { if (mac_ready) { s_new = false; s_scanned = CFAbsoluteTimeGetCurrent(); ios_scan_now(); } }      /* not ios_scan_soon: the folder isn't quiet while this runs */
/* Asks iOS to start the app again for this when the iPhone is on the charger and has a network: when, and for how long, is its choice */
static bool unprinted(void)                             /* songs wait for their AudioPrint, or to be listened to */
{
    uint32_t done, all;
    return mac_ready && ((printer_count(&done, &all) && done < all) || (listener_count(&done, &all) && done < all));
}
static void later(void)
{
    if (![NSUserDefaults.standardUserDefaults dataForKey:MARK] && !unprinted()) return;
    BGProcessingTaskRequest *r = [[BGProcessingTaskRequest alloc] initWithIdentifier:LATER];
    r.requiresNetworkConnectivity = YES;
    r.requiresExternalPower = YES;
    NSError *e = nil;
    if (![BGTaskScheduler.sharedScheduler submitTaskRequest:r error:&e]) ESP_LOGW(TAG, "no work for later: %s", e.localizedDescription.UTF8String);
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

static void stop(void);
static void stopped_by_hand(void)                      /* for good: the folder is forgotten */
{
    if (!s_runs || s_stop) return;
    [NSUserDefaults.standardUserDefaults removeObjectForKey:MARK];
    stop();
    note("Stopping the import…");
}

/* How far it is stays on the screen as long as it runs: what is new, what was here already, what is to be tried again, and for what it waits */
static _Atomic bool s_locked;
static NSMutableArray<NSArray *> *s_aside;              /* couldn't be fetched. A file: where it is and where it goes; a folder: and how deep it lies */
static unsigned s_nap;                                  /* s until the next try. 0: it doesn't wait */
static void say(bool now)
{
    const CFAbsoluteTime t = CFAbsoluteTimeGetCurrent();
    if (!mac_ready || (!now && t - s_said < 1)) return;
    s_said = t;
    char m[160], b[48], in[24];
    const unsigned here = s_there + s_twice, again = (unsigned)s_aside.count;
    if (s_nap < 120) snprintf(in, sizeof in, "%u s", s_nap); else snprintf(in, sizeof in, "%u min", (s_nap + 30) / 60);
    int n = s_locked ? snprintf(m, sizeof m, "Import waits: the iPhone is locked. ") : s_nap ? snprintf(m, sizeof m, "Import waits, next try in %s. ", in) : snprintf(m, sizeof m, "Import: ");
    n += snprintf(m + n, sizeof m - n, "%u new, %u here already", (unsigned)s_songs, here);
    if (again) snprintf(m + n, sizeof m - n, ", %u to retry", again);
    if (s_locked) snprintf(b, sizeof b, "Import waits: locked"); else if (s_nap) snprintf(b, sizeof b, "Import: retry in %s", in);
    else snprintf(b, sizeof b, "Import: %u new songs", (unsigned)s_songs);
    ui_progress(m, b, stopped_by_hand);
}

/* While the iPhone is locked the files of a cloud drive can't be opened: iOS has put the keys to them away, and gives an app no way to keep
 * them. So the import waits until it is unlocked, and counts none of that as a failure */
static bool wait_unlocked(void)
{
    if (!s_locked) return true;
    ESP_LOGI(TAG, "the iPhone is locked: waiting");
    say(true);
    while (s_locked && !s_stop) usleep(500000);
    if (!s_stop) ESP_LOGI(TAG, "unlocked: going on");
    return !s_stop;
}

/* What couldn't be fetched is set aside and the import goes on with other files: one file its drive has lost mustn't hold up the rest. When
 * nothing comes any more, 8 one after another, the drive itself is away (no network, its helper has stopped): then it waits, each time twice
 * as long, up to a quarter of an hour, and goes on with the next files. What was set aside is tried again at the end */
static unsigned s_wait;                                 /* s: the next wait */
#define WAIT_FIRST 30
#define WAIT_MOST 900
static bool nap(unsigned s, const char *why)
{
    if (s_new) scan();                                  /* it may be long until the next song comes */
    char m[160];
    if (s < 120) snprintf(m, sizeof m, "%s. It tries again in %u seconds", why, s); else snprintf(m, sizeof m, "%s. It tries again in %u minutes", why, (s + 30) / 60);
    note(m);
    ESP_LOGI(TAG, "waiting %u s", s);
    const CFAbsoluteTime end = CFAbsoluteTimeGetCurrent() + s;       /* by the clock: iOS may stop the app meanwhile */
    for (double left; !s_stop && (left = end - CFAbsoluteTimeGetCurrent()) > 0; ) { s_nap = (unsigned)left + 1; say(false); usleep(500000); }
    s_nap = 0;
    if (!s_stop) say(true);
    return !s_stop;
}
static bool failed(NSArray *what)                       /* false: stopped */
{
    [s_aside addObject:what];
    if (++s_row < 8) return true;
    const unsigned s = s_wait;
    s_wait = s_wait * 2 > WAIT_MOST ? WAIT_MOST : s_wait * 2;
    s_row = 0;
    return nap(s, "The import waits: the files can't be fetched now");
}

static bool song(NSString *path) { return media_fmt_from_path(path.fileSystemRepresentation) != MF_UNKNOWN; }

/* One file. False: it makes no sense to go on (no room, or nothing can be fetched any more). twice: it is a song that lies elsewhere here */
static bool fetch(NSURL *u, NSString *to, NSString *name, bool *twice)
{
    if (!wait_unlocked()) return false;
    say(false);
    NSFileManager *m = NSFileManager.defaultManager;
    NSNumber *size = nil;
    [u getResourceValue:&size forKey:NSURLFileSizeKey error:nil];
    NSDictionary *have = [m attributesOfItemAtPath:to error:nil];
    if (have && (!size || [have[NSFileSize] unsignedLongLongValue] == size.unsignedLongLongValue)) { if (song(to)) s_there++; return true; }      /* it is here already */
    NSString *docs = @(ios_docs), *place = [to substringFromIndex:docs.length + 1];
    if (size && !have) {
        NSString *is = have_like(s_have, docs, place, size.unsignedLongLongValue), *key = [NSString stringWithFormat:@"%@ %@", place, size];
        if (!is && s_was[key]) {
            if ([m attributesOfItemAtPath:[docs stringByAppendingPathComponent:s_was[key]] error:nil].fileSize == size.unsignedLongLongValue) is = s_was[key];
            else [s_was removeObjectForKey:key];
        }
        if (is) { if (song(to)) { s_twice++; *twice = true; } return true; }
    }
    if (size && room() < size.unsignedLongLongValue + SPARE) { note("The import stopped: the iPhone is full"); return false; }
    [m createDirectoryAtPath:to.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil];
    NSString *part = [[to stringByDeletingLastPathComponent] stringByAppendingPathComponent:[@".import-" stringByAppendingString:NSUUID.UUID.UUIDString]];
    __block NSError *e = nil;
    NSError *none = nil;
    [waits([NSFileCoordinator new]) coordinateReadingItemAtURL:u options:NSFileCoordinatorReadingWithoutChanges error:&none byAccessor:^(NSURL *now) {      /* waits until its provider has fetched it */
        NSError *x = nil;
        if (![m copyItemAtURL:now toURL:[NSURL fileURLWithPath:part] error:&x]) e = x;
    }];
    waits(nil);
    const uint64_t got = [m attributesOfItemAtPath:part error:nil].fileSize;
    if (!none && !e) {
        /* a copy keeps the protection its cloud drive gave it, which may be that it can't be read with the iPhone locked: and then not played */
        [m setAttributes:@{ NSFileProtectionKey: NSFileProtectionCompleteUntilFirstUserAuthentication } ofItemAtPath:part error:nil];
        NSString *is = song(to) && !have ? have_same(s_have, docs, part, got) : nil;
        if (is) {
            [m removeItemAtPath:part error:nil];
            rmdir(to.stringByDeletingLastPathComponent.fileSystemRepresentation);          /* only if nothing is in it */
            s_was[[NSString stringWithFormat:@"%@ %llu", place, got]] = is;
            s_twice++;
            s_row = 0;
            *twice = true;
            return true;
        }
        [m removeItemAtPath:to error:nil];              /* an older one of another size */
        NSError *x = nil;
        if (![m moveItemAtPath:part toPath:to error:&x]) e = x;
        else have_add(s_have, place, got);
    }
    if (none || e) {
        [m removeItemAtPath:part error:nil];
        if (s_stop) return false;                       /* called off: no failure */
        if (s_locked) return wait_unlocked() && fetch(u, to, name, twice);         /* it was locked meanwhile: this one again, later */
        ESP_LOGW(TAG, "%s: %s", u.lastPathComponent.UTF8String, (none ?: e).localizedDescription.UTF8String);
        return failed(@[u, to]);
    }
    s_row = 0;
    s_wait = WAIT_FIRST;
    if (song(to)) { s_songs++; s_new = true; if (CFAbsoluteTimeGetCurrent() - s_scanned > 120) scan(); }       /* what has come is in the library within two minutes */
    s_bytes += got;
    return true;
}

/* A folder and those in it. Its provider is asked for the list, which may have to come over the network. False: stop */
static bool walk(NSURL *dir, NSString *to, NSString *name, int depth)
{
    NSFileManager *m = NSFileManager.defaultManager;
    __block NSArray<NSURL *> *in = nil;
    __block NSError *why = nil;
    NSError *none = nil;
    [waits([NSFileCoordinator new]) coordinateReadingItemAtURL:dir options:NSFileCoordinatorReadingWithoutChanges error:&none byAccessor:^(NSURL *now) {
        NSError *x = nil;
        in = [m contentsOfDirectoryAtURL:now includingPropertiesForKeys:@[NSURLIsDirectoryKey, NSURLFileSizeKey] options:0 error:&x];
        if (!in) why = x;
    }];
    waits(nil);
    if (!in && s_stop) return false;
    if (!in) { ESP_LOGW(TAG, "%s can't be read: %s", dir.lastPathComponent.UTF8String, (none ?: why).localizedDescription.UTF8String ?: "?"); return failed(@[dir, to, @(depth)]); }
    in = [in sortedArrayUsingComparator:^(NSURL *a, NSURL *b) {      /* the songs first: whether their covers and lyrics are wanted depends on them */
        const bool x = song(a.lastPathComponent), y = song(b.lastPathComponent);
        return x != y ? (x ? NSOrderedAscending : NSOrderedDescending) : [a.lastPathComponent compare:b.lastPathComponent];
    }];
    NSMutableSet<NSString *> *here = [NSMutableSet new];             /* songs of this folder that lie elsewhere already, without their endings */
    unsigned came = 0;                                               /* and the others */
    for (NSURL *u in in) {
        if (s_stop) return false;
        NSNumber *is = nil;
        [u getResourceValue:&is forKey:NSURLIsDirectoryKey error:nil];
        NSString *n = u.lastPathComponent.precomposedStringWithCanonicalMapping, *p = [to stringByAppendingPathComponent:n];
        if (is.boolValue) { if (depth < 16 && ![n hasPrefix:@"."] && !walk(u, p, name, depth + 1)) return false; continue; }
        if (!have_wanted(n)) continue;
        const bool is_song = song(n);
        if (!is_song && ([n.pathExtension.lowercaseString isEqualToString:@"lrc"] ? [here containsObject:n.stringByDeletingPathExtension] : here.count && !came)) continue;
        bool twice = false;
        @autoreleasepool { if (!fetch(u, p, name, &twice)) return false; }
        if (twice) [here addObject:n.stringByDeletingPathExtension];
        else if (is_song) came++;
    }
    return true;
}

static _Atomic bool s_next;
static bool again(void (^done)(bool));
static void run(NSURL *root)
{
    if (atomic_exchange(&s_runs, true)) return;
    s_stop = false;
    dispatch_async(s_q, ^{
        for (int i = 0; !mac_ready && i < 50; i++) usleep(100000);
        __block UIBackgroundTaskIdentifier bg = UIBackgroundTaskInvalid;
        dispatch_sync(dispatch_get_main_queue(), ^{
            UIApplication.sharedApplication.idleTimerDisabled = YES;         /* the screen stays on: iOS stops an app soon after it goes dark */
            bg = [UIApplication.sharedApplication beginBackgroundTaskWithName:@"import" expirationHandler:^{ stop(); }];
        });
        NSString *name = root.lastPathComponent.precomposedStringWithCanonicalMapping;
        s_songs = s_failed = s_row = s_twice = s_there = 0;
        s_bytes = 0;
        const bool lent = [root startAccessingSecurityScopedResource];
        if (mac_ready) ui_keep_lit(true);                /* the deck's own screen, which goes dark after a minute otherwise */
        say(true);
        s_have = have_list(@(ios_docs));                 /* before anything else: what is here may have changed since the last time */
        s_was = [NSMutableDictionary dictionaryWithContentsOfFile:TWICE] ?: [NSMutableDictionary new];
        s_aside = [NSMutableArray new];
        s_wait = WAIT_FIRST;
        bool all = walk(root, [@(ios_docs) stringByAppendingPathComponent:name], name, 0);
        /* what was set aside, up to four times, after 1, 2, 4 and 8 minutes; given up sooner if a round brings nothing at all */
        for (int round = 0; all && s_aside.count && round < 4; round++) {
            NSArray<NSArray *> *these = s_aside;
            s_aside = [NSMutableArray new];
            char why[80];
            snprintf(why, sizeof why, these.count == 1 ? "%u file couldn't be fetched yet" : "%u files couldn't be fetched yet", (unsigned)these.count);
            s_row = 0;
            if (!(all = nap(60u << round, why))) { [s_aside addObjectsFromArray:these]; break; }
            for (NSUInteger i = 0; i < these.count; i++) {
                NSArray *w = these[i];
                bool twice = false;
                @autoreleasepool { all = w.count == 3 ? walk(w[0], w[1], name, [w[2] intValue]) : fetch(w[0], w[1], name, &twice); }
                if (!all) { [s_aside addObjectsFromArray:[these subarrayWithRange:NSMakeRange(i + 1, these.count - i - 1)]]; break; }
            }
            if (s_aside.count >= these.count && round) break;
        }
        s_failed = (uint32_t)s_aside.count;
        s_aside = nil;
        if (lent) [root stopAccessingSecurityScopedResource];
        [s_was writeToFile:TWICE atomically:YES];
        s_have = nil;
        s_was = nil;
        const bool stopped = s_stop;
        if (mac_ready) { ui_keep_lit(false); ui_progress(NULL, NULL, NULL); }
        /* Through all of it, and either every file came or nothing new did: then what is left never comes (a file its drive can't give),
         * and the folder is forgotten, not gone through at every start for good. Else once more next time */
        const bool complete = all && (!s_failed || !s_songs);
        if (complete) [NSUserDefaults.standardUserDefaults removeObjectForKey:MARK];
        /* a folder another app sent as a copy: iOS put it into our Inbox, and with all of it taken in that copy has no use any more */
        NSString *inbox = [[@(ios_docs) stringByAppendingPathComponent:@"Inbox"] stringByAppendingString:@"/"];
        if (complete && !s_failed && [root.path.stringByStandardizingPath hasPrefix:inbox.stringByStandardizingPath]) [NSFileManager.defaultManager removeItemAtURL:root error:nil];
        scan();
        char msg[200];
        if (all) {
            if (s_failed && !complete) snprintf(msg, sizeof msg, "Imported %u songs; %u files couldn't be fetched. They are tried again when Tape Deck is opened", (unsigned)s_songs, (unsigned)s_failed);
            else if (s_failed) snprintf(msg, sizeof msg, "The import of \"%.40s\" is complete. %u files couldn't be fetched", name.UTF8String, (unsigned)s_failed);
            else snprintf(msg, sizeof msg, "Imported \"%.40s\": %u new songs, %.1f GB", name.UTF8String, (unsigned)s_songs, (double)s_bytes / 1e9);
            if (s_twice) snprintf(msg + strlen(msg), sizeof msg - strlen(msg), ". %u were here already in another folder", (unsigned)s_twice);
            note(msg);
        } else if (stopped) note([NSUserDefaults.standardUserDefaults dataForKey:MARK] ? "The import stopped. It goes on when Tape Deck is opened again" : "The import stopped");
        ESP_LOGI(TAG, "%s: %u songs, %u here already in another folder, %u failed, %s%s", name.UTF8String, (unsigned)s_songs, (unsigned)s_twice, (unsigned)s_failed, all ? "all gone through" : "stopped", complete ? ": the folder is forgotten" : "");
        dispatch_sync(dispatch_get_main_queue(), ^{
            UIApplication.sharedApplication.idleTimerDisabled = NO;
            [UIApplication.sharedApplication endBackgroundTask:bg];
        });
        s_runs = false;
        void (^done)(bool) = s_done;
        s_done = nil;
        if (done) done(complete);
        if (s_next) { s_next = false; dispatch_async(dispatch_get_main_queue(), ^{ again(nil); }); }       /* a folder was picked while this one stopped */
        later();
    });
}

@interface Picked : NSObject <UIDocumentPickerDelegate>
@end
@implementation Picked
- (void)documentPicker:(UIDocumentPickerViewController *)c didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls { if (urls.firstObject) ios_import_folder(urls.firstObject); }
@end

/* A folder that was picked here, or that another app sent ("Open in Tape Deck" in the share sheet of the Files app and of others) */
void ios_import_folder(NSURL *u)
{
    const bool lent = [u startAccessingSecurityScopedResource];
    NSData *mark = [u bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nil];
    if (lent) [u stopAccessingSecurityScopedResource];
    if (mark) [NSUserDefaults.standardUserDefaults setObject:mark forKey:MARK];       /* without it: this once, and not again after a restart */
    later();
    if (s_runs) { s_next = true; note("The import begins once the last one has stopped"); if (s_runs) return; s_next = false; }
    run(u);
}

/* The button: iOS's own list of places, to pick a folder in. While one is taken in, it stops that; and is one stopping, another can be picked already */
void ios_import_pick(void)
{
    if (s_runs && !s_stop) { stopped_by_hand(); return; }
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
bool ios_importing(void) { return s_runs && !s_stop; }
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
/* Files copied from a cloud drive kept that drive's protection: readable only while the iPhone is unlocked. Ten seconds after it was
 * locked a song of them couldn't be read any more, and the music stopped. Every file of ours gets the protection iOS gives an app's
 * files by itself: readable once the iPhone was unlocked after it was switched on. Once through all of them, while it is unlocked */
static void unlock_files(void)
{
    if (s_locked) return;
    NSFileManager *m = NSFileManager.defaultManager;
    unsigned seen = 0, changed = 0, failed = 0;
    for (NSNumber *where in @[@(NSDocumentDirectory), @(NSApplicationSupportDirectory)]) {
        NSURL *root = [m URLsForDirectory:where.unsignedIntegerValue inDomains:NSUserDomainMask].firstObject;
        if (!root) continue;
        NSDirectoryEnumerator<NSURL *> *all = [m enumeratorAtURL:root includingPropertiesForKeys:@[NSURLFileProtectionKey] options:0 errorHandler:nil];
        for (NSURL *u in all) {
            NSString *is = nil;
            [u getResourceValue:&is forKey:NSURLFileProtectionKey error:nil];
            seen++;
            if (!is || [is isEqualToString:NSURLFileProtectionCompleteUntilFirstUserAuthentication] || [is isEqualToString:NSURLFileProtectionNone]) continue;
            if (s_locked) { ESP_LOGI(TAG, "locked while the files' protection was looked at: the rest next time"); return; }
            if ([u setResourceValue:NSURLFileProtectionCompleteUntilFirstUserAuthentication forKey:NSURLFileProtectionKey error:nil]) changed++; else failed++;
        }
    }
    ESP_LOGI(TAG, "%u files and folders: %u could only be read with the iPhone unlocked and can always be now, %u couldn't be changed", seen, changed, failed);
}

#ifdef TD_SLICES
#include "work/listener.h"
#include "work/printer.h"
#include "work/slicer.h"
static bool works(void)
{
    uint32_t done, all;
    return (printer_count(&done, &all) && done < all) || (slicer_count(&done, &all) && done < all) || (listener_count(&done, &all) && done < all);
}
#endif
static _Atomic bool s_front;
bool ios_on_screen(void) { return s_front; }
void ios_import_start(void)
{
    s_q = dispatch_queue_create("import", DISPATCH_QUEUE_SERIAL);
    NSNotificationCenter *c = NSNotificationCenter.defaultCenter;
    [c addObserverForName:UIApplicationProtectedDataWillBecomeUnavailable object:nil queue:nil usingBlock:^(NSNotification *n) { s_locked = true; }];
    [c addObserverForName:UIApplicationProtectedDataDidBecomeAvailable object:nil queue:nil usingBlock:^(NSNotification *n) { s_locked = false; }];
    /* the screen stays on for as long as a folder is taken in: said again whenever the app comes to the front, as it may have been started out of sight */
    [c addObserverForName:UIApplicationWillResignActiveNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) { s_front = false; }];
    [c addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) {
        s_front = true;
#ifdef TD_SLICES
        UIApplication.sharedApplication.idleTimerDisabled = s_runs || works();
#else
        UIApplication.sharedApplication.idleTimerDisabled = s_runs;
#endif
    }];
#ifdef TD_SLICES
    /* and for as long as the workbench has prints to make or songs to listen to: iOS stops an app soon after the screen goes dark */
    static dispatch_source_t on;
    on = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(on, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC), 15 * NSEC_PER_SEC, NSEC_PER_SEC);
    dispatch_source_set_event_handler(on, ^{ if (UIApplication.sharedApplication.applicationState == UIApplicationStateActive) UIApplication.sharedApplication.idleTimerDisabled = s_runs || works(); });
    dispatch_resume(on);
#endif
    dispatch_async(dispatch_get_main_queue(), ^{
        s_locked = !UIApplication.sharedApplication.protectedDataAvailable;
        s_front = UIApplication.sharedApplication.applicationState == UIApplicationStateActive;
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ unlock_files(); });
    });
    [BGTaskScheduler.sharedScheduler registerForTaskWithIdentifier:LATER usingQueue:nil launchHandler:^(BGTask *t) {
        t.expirationHandler = ^{ stop(); };           /* iOS wants the time back: the file in hand is finished, the rest is for the next time */
        /* after the copying, the songs are listed and get their AudioPrints: the deck does that by itself as long as the app runs */
        void (^then)(bool) = ^(bool all) {
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                for (int quiet = 0; !s_stop && quiet < 12; quiet = unprinted() ? 0 : quiet + 1) sleep(5);
                later();
                [t setTaskCompletedWithSuccess:all && !unprinted()];
            });
        };
        if (!s_runs) s_stop = false;
        ios_deck_start();
        if (s_runs) s_done = then;
        else if (!again(then)) then(true);
    }];
    again(nil);
    /* Left for another app, iOS stops it within half a minute, and it stayed stopped when the app came back: the screen then went dark as
     * always, with nothing taken in. Coming to the front, one that isn't through goes on. (One the user stopped has no folder any more) */
    [c addObserverForName:UIApplicationWillEnterForegroundNotification object:nil queue:nil usingBlock:^(NSNotification *n) {
        if (!s_runs && again(nil)) ESP_LOGI(TAG, "back in front: the import goes on");
    }];
}
