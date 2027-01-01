/* Whether the songs go into the device's backups (the iPhone's in iCloud or on a computer, the Mac's Time Machine): a library can be larger than
 * all else there, and its owner has it somewhere else anyway. An app can't work iOS's own switch for that, but it can mark folders as left out.
 * What the deck recorded is nowhere else and always stays in, as does all that the app knows of the songs, which lies elsewhere. The Mac app, too. */
#import <Foundation/Foundation.h>
#include "backup.h"
#include <unistd.h>

#define LEFT_OUT @"songsNotInBackups"
static NSString *s_dir;

static void mark(bool out)
{
    NSString *dir = s_dir;
    if (!dir) return;
    NSSet *ours = [NSSet setWithArray:@[@"Recordings", @"Recorded", @"Tapes"]];
    unsigned n = 0;
    for (NSURL *u in [NSFileManager.defaultManager contentsOfDirectoryAtURL:[NSURL fileURLWithPath:dir] includingPropertiesForKeys:@[NSURLIsExcludedFromBackupKey] options:NSDirectoryEnumerationSkipsHiddenFiles error:nil]) {
        NSNumber *is = nil;
        [u getResourceValue:&is forKey:NSURLIsExcludedFromBackupKey error:nil];
        const bool want = out && ![ours containsObject:u.lastPathComponent];
        NSError *e = nil;
        if (is.boolValue == want) continue;
        if ([u setResourceValue:@(want) forKey:NSURLIsExcludedFromBackupKey error:&e]) n++; else fprintf(stderr, "backup: %s\n", e.localizedDescription.UTF8String);
    }
    if (n) fprintf(stderr, "backup: %u folders and files %s\n", n, out ? "left out" : "in again");
}
static dispatch_queue_t queue(void)
{
    static dispatch_queue_t q;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ q = dispatch_queue_create("backup", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0)); });
    return q;
}

bool backup_songs(void) { return ![NSUserDefaults.standardUserDefaults boolForKey:LEFT_OUT]; }
void backup_songs_set(bool in)
{
    [NSUserDefaults.standardUserDefaults setBool:!in forKey:LEFT_OUT];
    dispatch_async(queue(), ^{ mark(!in); });
}
/* New folders come all the time, and some ways to write one take its mark away. If the songs are in, nothing is touched: a mark there is somebody else's */
void backup_look(void) { dispatch_async(queue(), ^{ if (!backup_songs()) mark(true); }); }
void backup_start(const char *dir)
{
    NSString *d = @(dir);
    dispatch_async(queue(), ^{ s_dir = d; });
    backup_look();
    static dispatch_source_t t;
    if (t) return;
    t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue());
    dispatch_source_set_timer(t, dispatch_time(DISPATCH_TIME_NOW, 300 * NSEC_PER_SEC), 300 * NSEC_PER_SEC, 30 * NSEC_PER_SEC);
    dispatch_source_set_event_handler(t, ^{ backup_look(); });
    dispatch_resume(t);
}
