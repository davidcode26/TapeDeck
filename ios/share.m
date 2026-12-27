/* Songs from other apps, and to them. What is opened or sent here is copied to "From Other Apps", belongs to the library then, and is played.
 * What lies in the app's folder already, as the Files app shows it, stays where it is; and of a song that is here already, in whatever
 * folder, no second copy is made (have.h). */
#define CARD_C                                          /* fopen and the others are iOS's here */
#import <UIKit/UIKit.h>
#include "ios.h"
#include "have.h"
#include "chip.h"
#include "card.h"
#include "mac.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "lib/library.h"
#include "audiofiles/media_read.h"
#include "rec/recorder.h"
#include "ui/ui.h"

#define FOLDER @"From Other Apps"
static const char *TAG = "share";

static NSString *plain(NSString *p) { return [p hasPrefix:@"/private/"] ? [p substringFromIndex:8] : p; }

/* Its place below the app's folder. nil: it can't be had */
static NSString *settle(NSURL *u, have_t *have)
{
    NSFileManager *m = NSFileManager.defaultManager;
    NSString *docs = plain(@(ios_docs)), *p = plain(u.path), *inbox = [docs stringByAppendingPathComponent:@"Inbox"];
    const bool ours = [p hasPrefix:[docs stringByAppendingString:@"/"]], sent = [p hasPrefix:[inbox stringByAppendingString:@"/"]];
    if (ours && !sent) return [p substringFromIndex:docs.length + 1];
    NSString *dir = [docs stringByAppendingPathComponent:FOLDER], *tmp = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    [m createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    const bool lent = [u startAccessingSecurityScopedResource];
    __block NSError *e = nil;
    NSError *none = nil;
    [[NSFileCoordinator new] coordinateReadingItemAtURL:u options:0 error:&none byAccessor:^(NSURL *now) {      /* waits for iCloud and its like */
        NSError *x = nil;
        if (![m copyItemAtPath:now.path toPath:tmp error:&x]) e = x;
    }];
    if (lent) [u stopAccessingSecurityScopedResource];
    if (none || e) { ESP_LOGW(TAG, "%s", (none ?: e).localizedDescription.UTF8String); return nil; }
    if (sent) [m removeItemAtPath:p error:nil];
    const uint64_t size = [m attributesOfItemAtPath:tmp error:nil].fileSize;
    NSString *is = have_same(have, docs, tmp, size);
    if (is) { [m removeItemAtPath:tmp error:nil]; return is; }
    NSString *name = u.lastPathComponent.precomposedStringWithCanonicalMapping;
    for (int i = 1; i < 100; i++) {
        NSString *n = i == 1 ? name : [NSString stringWithFormat:@"%@ %d.%@", name.stringByDeletingPathExtension, i, name.pathExtension];
        NSString *to = [dir stringByAppendingPathComponent:n], *rel = [FOLDER stringByAppendingPathComponent:n];
        if ([m moveItemAtPath:tmp toPath:to error:nil]) { have_add(have, rel, size); return rel; }
    }
    [m removeItemAtPath:tmp error:nil];
    return nil;
}

static uint32_t take(NSURL *u, have_t *have)
{
    if (media_fmt_from_path(u.path.fileSystemRepresentation) == MF_UNKNOWN) return LIB_NONE;
    NSString *rel = settle(u, have);
    if (!rel) return LIB_NONE;
    char p[600];
    snprintf(p, sizeof p, TD_LIB_DIR "/%s", rel.precomposedStringWithCanonicalMapping.UTF8String);
    const uint32_t known = library_find(p), id = known != LIB_NONE ? known : library_add(p);
    if (id == LIB_NONE && [rel hasPrefix:FOLDER @"/"]) card_remove(p);      /* only a copy, and no song */
    ESP_LOGI(TAG, "%s: %s", id == LIB_NONE ? "not a song for the deck" : "taken", p);
    return id;
}

void ios_open(NSArray *urls)
{
    static dispatch_queue_t q;
    if (!q) q = dispatch_queue_create("share", DISPATCH_QUEUE_SERIAL);
    NSMutableArray<NSURL *> *files = [NSMutableArray new];
    for (NSURL *u in urls) {                            /* a folder is imported, with what is in it: import.m. One at a time */
        const bool lent = [u startAccessingSecurityScopedResource];
        NSNumber *dir = nil;
        [u getResourceValue:&dir forKey:NSURLIsDirectoryKey error:nil];
        if (lent) [u stopAccessingSecurityScopedResource];
        if (dir.boolValue) ios_import_folder(u); else [files addObject:u];
    }
    urls = files;
    if (!urls.count) return;
    dispatch_async(q, ^{
        for (int i = 0; !mac_ready; i++) { if (i > 200) return; usleep(100000); }
        uint32_t *ids = calloc(urls.count, sizeof *ids), n = 0;
        have_t *have = have_list(plain(@(ios_docs)));
        for (NSURL *u in urls) { const uint32_t id = take(u, have); if (id != LIB_NONE) ids[n++] = id; }
        if (!n) { free(ids); ui_flash(urls.count == 1 ? "The deck can't play that file" : "The deck can't play those files"); return; }
        ui_library_changed();
        const deck_state_t st = app_state_get();
        if (st == DECK_RECORDING || st == DECK_REC_PAUSED || recorder_radio()) { free(ids); ui_flash(n == 1 ? "1 song added to the library" : "Songs added to the library"); return; }
        const td_list_req_t r = { .ids = ids, .n = n, .first = ids[0] };
        if (td_post(TD_EVT_UI_PLAY_LIST, &r, sizeof r) != ESP_OK) { free(ids); return; }
        ui_show_deck_anim();
    });
}

/* ---- to other apps: a long press on a song ---- */
void ios_send(uint32_t id);
void ios_send(uint32_t id)                              /* the display is locked */
{
    lib_track_t *t = malloc(sizeof *t);
    char p[IOS_PATH];
    const bool file = library_get(id, t) && !t->served;
    if (file) ios_real_path(p, t->path);
    free(t);
    struct stat st;
    if (!file || stat(p, &st)) { ui_flash("That song is not on this iPhone"); return; }
    NSURL *u = [NSURL fileURLWithPath:@(p)];
    dispatch_async(dispatch_get_main_queue(), ^{
        UIViewController *top = nil;
        for (UIScene *s in UIApplication.sharedApplication.connectedScenes) if ([s isKindOfClass:UIWindowScene.class]) top = ((UIWindowScene *)s).windows.firstObject.rootViewController;
        if (!top || top.presentedViewController) return;
        UIActivityViewController *a = [[UIActivityViewController alloc] initWithActivityItems:@[u] applicationActivities:nil];
        a.popoverPresentationController.sourceView = top.view;       /* on an iPad */
        a.popoverPresentationController.sourceRect = CGRectMake(top.view.bounds.size.width / 2, top.view.bounds.size.height / 2, 1, 1);
        [top presentViewController:a animated:YES completion:nil];
    });
}
