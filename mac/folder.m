/* Which folder of the Mac the deck uses in the place of its card, and noticing what the Finder puts there. The sandbox lets the
 * app into a folder that was picked in the open panel, and later by a bookmark of it. An app that was built anew may be refused
 * by its old bookmark; it always gets into the Music folder, and asks again for any other. */
#import <Cocoa/Cocoa.h>
#import <CoreServices/CoreServices.h>
#include <pwd.h>
#include <sys/stat.h>
#include "chip.h"
#include "mac.h"
#include "../ios/backup.h"
#include "app/app_events.h"
#undef time

#define KEPT @"drive.txt"                               /* "folder", and which */
#define MARK @"folder.bookmark"
bool mac_scripted, mac_home_given;
_Atomic int mac_answer = -1;

static int ask(NSString *what, NSString *more, NSArray<NSString *> *buttons)      /* the button's number */
{
    __block int n = (int)buttons.count - 1;
    if (mac_scripted) {
        fprintf(stderr, "asked: %s — %s [%s]\n", what.UTF8String, more.UTF8String, [buttons componentsJoinedByString:@" | "].UTF8String);
        return mac_answer >= 0 && mac_answer < n ? mac_answer : n;
    }
    dispatch_block_t b = ^{
        NSAlert *a = [NSAlert new];
        a.messageText = what;
        a.informativeText = more;
        for (NSString *t in buttons) [a addButtonWithTitle:t];
        [NSApp activate];
        n = (int)([a runModal] - NSAlertFirstButtonReturn);
    };
    if (NSThread.isMainThread) b(); else dispatch_sync(dispatch_get_main_queue(), b);
    return n;
}

static NSString *music(void)
{
    const struct passwd *p = getpwuid(getuid());        /* NSHomeDirectory is the app's private one */
    return [@(p ? p->pw_dir : "/") stringByAppendingPathComponent:@"Music"];
}
/* until another one is picked. A script's is where that keeps everything */
static NSString *usual(void) { return mac_home_given ? [NSFileManager.defaultManager.currentDirectoryPath stringByAppendingPathComponent:@"Music"] : [music() stringByAppendingPathComponent:@"Tape Deck"]; }
static NSArray<NSString *> *lines(NSString *file) { return [[NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:nil] componentsSeparatedByString:@"\n"]; }
static bool write_down(NSString *dir) { return [[@"folder\n" stringByAppendingString:dir] writeToFile:KEPT atomically:YES encoding:NSUTF8StringEncoding error:nil]; }
static void mark(NSURL *u)
{
    NSError *e = nil;
    NSData *d = [u bookmarkDataWithOptions:NSURLBookmarkCreationWithSecurityScope includingResourceValuesForKeys:nil relativeToURL:nil error:&e];
    if (d) [d writeToFile:MARK atomically:YES];
    else { [NSFileManager.defaultManager removeItemAtPath:MARK error:nil]; fprintf(stderr, "folder: no bookmark: %s\n", e.localizedDescription.UTF8String); }
}
static NSURL *pick(NSString *at)                        /* nil: cancelled */
{
    __block NSURL *u = nil;
    dispatch_block_t b = ^{
        NSOpenPanel *p = [NSOpenPanel openPanel];
        p.canChooseFiles = NO;
        p.canChooseDirectories = p.canCreateDirectories = YES;
        p.prompt = @"Use This Folder";
        p.message = @"All music in this folder and the folders in it will be in the library."
#ifndef TD_STORE
            " Recordings go there too."
#endif
            ;
        p.directoryURL = [NSURL fileURLWithPath:at];
        [NSApp activate];
        if ([p runModal] == NSModalResponseOK) u = p.URL;
    };
    if (mac_scripted) return nil;
    if (NSThread.isMainThread) b(); else dispatch_sync(dispatch_get_main_queue(), b);
    return u;
}
/* A whole drive, a home folder or the app's own would bring in far more than music */
static bool suits(NSString *d)
{
    NSString *home = music().stringByDeletingLastPathComponent;
    d = d.stringByStandardizingPath;
    if (![d isEqual:@"/"] && ![d isEqual:home] && ![home hasPrefix:[d stringByAppendingString:@"/"]] && ![d hasPrefix:[home stringByAppendingPathComponent:@"Library"]]) return true;
    ask(@"That folder is too large to use", @"Pick one that is only for music, or make a new one.", @[@"OK"]);
    return false;
}

void mac_pick_folder(void)                              /* from the menu */
{
    NSURL *u = pick(music());
    if (!u || !suits(u.path)) return;
    mark(u);
    if (write_down(u.path)) mac_again();
}

/* ---- as the app starts ---- */
bool mac_folder_path(char *o, size_t cap, bool *fresh)
{
    NSArray<NSString *> *k = lines(KEPT);
    NSString *d = k.count > 1 && [k[0] isEqual:@"folder"] ? k[1] : nil;
    *fresh = false;
    if (!d.length) {
        d = usual();
        *fresh = ![NSFileManager.defaultManager fileExistsAtPath:d];
        if (*fresh && ![NSFileManager.defaultManager createDirectoryAtPath:d withIntermediateDirectories:YES attributes:nil error:nil]) { fprintf(stderr, "folder: can't be made\n"); *fresh = false; }
        return snprintf(o, cap, "%s", d.fileSystemRepresentation) < (int)cap;
    }
    static bool in;
    NSData *m = in ? nil : [NSData dataWithContentsOfFile:MARK];
    if (m) {
        NSError *e = nil;
        BOOL old = NO;
        NSURL *u = [NSURL URLByResolvingBookmarkData:m options:NSURLBookmarkResolutionWithSecurityScope | NSURLBookmarkResolutionWithoutUI relativeToURL:nil bookmarkDataIsStale:&old error:&e];
        in = u && [u startAccessingSecurityScopedResource];              /* until the app quits */
        if (!in) fprintf(stderr, "folder: the bookmark doesn't work: %s\n", e.localizedDescription.UTF8String ?: "refused");
        else if (![u.path isEqual:d]) { d = u.path; write_down(d); }      /* it was moved, or has another name now */
        if (in && old) mark(u);
    }
    return snprintf(o, cap, "%s", d.fileSystemRepresentation) < (int)cap;
}
bool mac_folder_again(const char *dir)
{
    fprintf(stderr, "folder: can't be opened: %s\n", strerror(errno));
    const int a = ask([NSString stringWithFormat:@"“%@” can't be opened", @(dir).lastPathComponent], @"The deck's music is in this folder. If it is on a drive, connect that and try again. After a rebuild macOS may want you to choose the folder once more.",
                          @[@"Try Again", @"Choose the Folder…", @"Use “Tape Deck” in Music"]);
    if (a == 0) return true;
    if (a == 2) { if ([@(dir) isEqual:usual()]) return false; [NSFileManager.defaultManager removeItemAtPath:KEPT error:nil]; return true; }
    NSURL *u = pick(@(dir));
    if (u && suits(u.path)) { mark(u); return write_down(u.path); }
    return true;
}

/* ---- what the Finder does there ---- */
static dispatch_queue_t s_q;
static int s_left;                                      /* quiet seconds still to wait: a large folder takes long to arrive */
static void wait_quiet(void)
{
    if (--s_left > 0) { dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), s_q, ^{ wait_quiet(); }); return; }
    if (mac_ready) td_post(TD_EVT_UI_REBUILD_LIBRARY, NULL, 0);
}
static void changed(ConstFSEventStreamRef s, void *a, size_t n, void *paths, const FSEventStreamEventFlags *f, const FSEventStreamEventId *id)
{
    (void)s; (void)a; (void)f; (void)id;
    bool music = false;
    for (NSString *p in (__bridge NSArray *)paths) if (![p.lastPathComponent hasPrefix:@"."] && ![p containsString:@"/Tapes/"]) music = true;
    if (!music || !n) return;
    const bool idle = s_left <= 0;
    s_left = 5;
    if (idle) wait_quiet();
}
void mac_folder_watch(const char *dir)
{
    s_q = dispatch_queue_create("folder", DISPATCH_QUEUE_SERIAL);
    if (!mac_home_given) backup_start(dir);
    /* not what the deck itself does there: the library knows of that */
    FSEventStreamRef s = FSEventStreamCreate(NULL, changed, NULL, (__bridge CFArrayRef)@[@(dir)], kFSEventStreamEventIdSinceNow, 1,
                                             kFSEventStreamCreateFlagUseCFTypes | kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagIgnoreSelf);
    if (!s) return;
    FSEventStreamSetDispatchQueue(s, s_q);
    if (!FSEventStreamStart(s)) fprintf(stderr, "folder: new songs won't be noticed by themselves\n");
}
void mac_show_folder(void)
{
    char d[1024];
    bool fresh;
    if (mac_folder_path(d, sizeof d, &fresh)) [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[[NSURL fileURLWithPath:@(d)]]];
}
