/* The songs people put into the app's folder, with the Finder or the Files app, and the first ones, which come with the app.
 * iOS says when something is added at the top of the folder, but not when all of it has arrived: a big folder takes minutes.
 * So its size is watched until it stays the same, and then the deck looks through its library. */
#import <Foundation/Foundation.h>
#include "ios.h"
#include "chip.h"
#include "app/app_events.h"
#undef time

bool ios_new;
static dispatch_queue_t s_q;
static uint64_t s_seen;                                 /* what the library knows of, as a number */
static uint64_t s_was;
static int s_left;                                      /* looks still to take */

static uint64_t sum(void)                               /* of all sizes and dates */
{
    uint64_t n = 14695981039346656037u;
    NSArray *keys = @[NSURLFileSizeKey, NSURLContentModificationDateKey, NSURLIsDirectoryKey];
    for (NSURL *u in [NSFileManager.defaultManager enumeratorAtURL:[NSURL fileURLWithPath:@(ios_docs)] includingPropertiesForKeys:keys options:NSDirectoryEnumerationSkipsHiddenFiles errorHandler:nil]) {
        NSDictionary *v = [u resourceValuesForKeys:keys error:nil];
        if ([v[NSURLIsDirectoryKey] boolValue]) continue;
        n += (u.path.hash ^ [v[NSURLFileSizeKey] unsignedLongLongValue] * 1099511628211u) + (uint64_t)([v[NSURLContentModificationDateKey] timeIntervalSince1970] * 1000);
    }
    return n;
}
static void look(void)
{
    const uint64_t now = sum();
    if (now != s_was) s_left = 5;                       /* it grows */
    else if (now != s_seen) { s_seen = now; td_post(TD_EVT_UI_REBUILD_LIBRARY, NULL, 0); }
    s_was = now;
    if (--s_left > 0) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC), s_q, ^{ look(); });
}
/* Now, though more is still coming: an import goes on for hours, and what has arrived should be there to play meanwhile */
void ios_scan_now(void) { dispatch_async(s_q, ^{ s_seen = s_was = sum(); td_post(TD_EVT_UI_REBUILD_LIBRARY, NULL, 0); }); }
void ios_scan_soon(void) { dispatch_async(s_q, ^{ const bool idle = s_left <= 0; s_left = 5; if (idle) look(); }); }

void ios_files_start(void)
{
    NSFileManager *m = NSFileManager.defaultManager;
    NSString *docs = @(ios_docs);
    ios_new = ![m fileExistsAtPath:@"card"];
    if (ios_new) {
        for (NSString *d in @[@"Demo Songs", @"Soundscapes"]) {
            NSError *e = nil;
            NSString *from = [NSBundle.mainBundle pathForResource:d ofType:nil];
            if (from && ![m copyItemAtPath:from toPath:[docs stringByAppendingPathComponent:d] error:&e]) fprintf(stderr, "%s: %s\n", d.UTF8String, e.localizedDescription.UTF8String);
        }
    }
    for (NSString *d in @[@"Recordings", @"Tapes"]) [m createDirectoryAtPath:[docs stringByAppendingPathComponent:d] withIntermediateDirectories:YES attributes:nil error:nil];
    s_q = dispatch_queue_create("files", DISPATCH_QUEUE_SERIAL);
    s_seen = s_was = sum();                             /* the deck looks by itself when it starts */
    static dispatch_source_t top;
    top = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE, (uintptr_t)open(ios_docs, O_EVTONLY), DISPATCH_VNODE_WRITE, s_q);
    dispatch_source_set_event_handler(top, ^{ ios_scan_soon(); });
    dispatch_resume(top);
}
