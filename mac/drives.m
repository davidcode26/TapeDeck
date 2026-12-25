/* Which real drive or card, and what for. The app writes that down and starts itself anew: the deck then opens it, or copies it,
 * before it has anything of its card in use. What it is about to do with a password or with a card's contents it says before. */
#include "drives.h"

#define ONCE @"next card.txt"
#define KEPT @"drive.txt"
bool mac_scripted;
_Atomic int mac_answer = -1;

static void on_main(dispatch_block_t b) { if (NSThread.isMainThread) b(); else dispatch_sync(dispatch_get_main_queue(), b); }

static int ask(NSString *what, NSString *more, NSArray<NSString *> *buttons, NSView *view, bool danger)      /* danger: what the last one does */
{
    __block int n = (int)buttons.count - 1;
    if (mac_scripted) {
        fprintf(stderr, "asked: %s — %s [%s]\n", what.UTF8String, more.UTF8String, [buttons componentsJoinedByString:@" | "].UTF8String);
        return mac_answer >= 0 && mac_answer < n ? mac_answer : n;
    }
    on_main(^{
        NSAlert *a = [NSAlert new];
        a.messageText = what;
        a.informativeText = more;
        for (NSString *b in buttons) [a addButtonWithTitle:b];
        a.accessoryView = view;
        if (danger) { a.alertStyle = NSAlertStyleWarning; a.buttons.lastObject.hasDestructiveAction = YES; }
        [NSApp activate];
        n = (int)([a runModal] - NSAlertFirstButtonReturn);
    });
    return n;
}
int mac_ask(NSString *what, NSString *more, NSArray<NSString *> *buttons) { mac_progress(NULL, -1); return ask(what, more, buttons, nil, false); }
void mac_tell(const char *what, const char *more) { mac_progress(NULL, -1); ask(@(what), @(more), @[@"OK"], nil, false); }

void mac_progress(const char *what, double part)
{
    static NSPanel *p;
    static NSProgressIndicator *bar;
    static CFAbsoluteTime said;
    if (part >= 0 && part < 1 && p && CFAbsoluteTimeGetCurrent() - said < 0.1) return;
    said = CFAbsoluteTimeGetCurrent();
    NSString *t = what ? @(what) : nil;
    on_main(^{
        if (part < 0) { [p close]; p = nil; return; }
        if (!p) {
            p = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 420, 84) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
            p.releasedWhenClosed = NO;
            p.title = @"Tape Deck";
            NSTextField *l = [NSTextField labelWithString:t];
            l.frame = NSMakeRect(20, 48, 380, 18);
            bar = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(20, 18, 380, 20)];
            bar.indeterminate = NO;
            bar.maxValue = 1;
            [p.contentView addSubview:l];
            [p.contentView addSubview:bar];
            [p center];
            [p orderFrontRegardless];
        }
        bar.doubleValue = part;
    });
}
uint64_t mac_room(void)
{
    NSNumber *n = nil;
    [[NSURL fileURLWithPath:NSFileManager.defaultManager.currentDirectoryPath] getResourceValue:&n forKey:NSURLVolumeAvailableCapacityForImportantUsageKey error:nil];
    return n.unsignedLongLongValue;
}

/* ---- what is written down ---- KIND, then GB or the drive: BSD name, size, UUID, name */
static NSArray<NSString *> *s_job;
static NSArray<NSString *> *lines(NSString *file) { return [[NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:nil] componentsSeparatedByString:@"\n"]; }
bool mac_next(NSString *job) { return [job writeToFile:ONCE atomically:YES encoding:NSUTF8StringEncoding error:nil]; }
void mac_card_no_drive(void) { [NSFileManager.defaultManager removeItemAtPath:KEPT error:nil]; }
mac_job_t mac_card_job(int *gb)
{
    s_job = lines(ONCE);
    [NSFileManager.defaultManager removeItemAtPath:ONCE error:nil];
    if (!s_job) s_job = lines(KEPT);
    NSString *k = s_job.firstObject;
    if ([k isEqual:@"format"] && s_job.count > 1) { *gb = s_job[1].intValue; return *gb > 0 ? CARD_FORMAT : CARD_FILE; }
    if ([k isEqual:@"folder"] && s_job.count > 1) return CARD_FOLDER;
    if ([k isEqual:@"fill"] && s_job.count > 1) return mac_folder_next(s_job[1]) ? CARD_FILL : CARD_FILE;
    if (s_job.count < 5) return CARD_FILE;
    if ([k isEqual:@"erase"] && s_job.count > 5) { *gb = s_job[5].intValue; return CARD_ERASE; }
    return [k isEqual:@"out"] ? CARD_OUT : [k isEqual:@"in"] ? CARD_IN : [k isEqual:@"live"] ? CARD_LIVE : CARD_FILE;
}

#define FRESH @"new"                                      /* for the UUID: just formatted, macOS hasn't looked at it yet */
void mac_card_erased(void)
{
    s_job = @[@"live", s_job[1], s_job[2], FRESH, @"TAPE DECK"];
    [[s_job componentsJoinedByString:@"\n"] writeToFile:KEPT atomically:YES encoding:NSUTF8StringEncoding error:nil];
}
static const mac_drive_t *ours(const mac_drive_t *d, int n)
{
    const uint64_t was = strtoull(s_job[2].UTF8String, NULL, 10);
    const mac_drive_t *it = NULL;
    int k = 0;
    for (int i = 0; i < n; i++) {                       /* the number of a disk changes. A card without a name for the Mac has only that, and its size */
        if (d[i].size != was) continue;
        if ([s_job[3] isEqual:FRESH] ? [s_job[4] isEqual:@(d[i].name)] : s_job[3].length ? [s_job[3] isEqual:@(d[i].uuid)] : !d[i].uuid[0] && [s_job[1] isEqual:@(d[i].bsd)]) { it = &d[i]; k++; }
    }
    return k == 1 ? it : NULL;                          /* two alike: not a guess */
}

static NSString *big(uint64_t n) { return [NSByteCountFormatter stringFromByteCount:(long long)n countStyle:NSByteCountFormatterCountStyleFile]; }
static NSString *called(const mac_drive_t *d) { return [NSString stringWithFormat:@"%@, %@", d->name[0] ? @(d->name) : @"No name", big(d->size)]; }

static void settings(void)
{
    on_main(^{
        /* the app is in a folder that the Finder hides: shown there, it can be dragged onto the list */
        [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[NSBundle.mainBundle.bundleURL]];
        [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Privacy_AllFiles"]];
    });
}

int mac_card_drive(mac_job_t j, uint64_t *size, uint32_t *sector)
{
    NSString *name = s_job[4].length ? s_job[4] : @"The drive", *leave = j == CARD_LIVE ? @"Use the File on This Mac" : @"Cancel";
    for (;;) {
        mac_drive_t d[32];
        const int n = mac_drives(d, 32);
        const mac_drive_t *it = ours(d, n);
        NSString *what, *more;
        if (!it) {
            what = [NSString stringWithFormat:@"%@ isn't connected", name];
            more = j == CARD_LIVE ? @"The deck's library is on it. Connect it and try again, or go back to the card file on this Mac." : @"Connect it and try again.";
        } else {
            char e[16];
            const int fd = mac_drive_open(it->bsd, size, sector, e);
            if (fd >= 0) {
                if (j == CARD_LIVE && [s_job[3] isEqual:FRESH] && it->uuid[0])
                    [[NSString stringWithFormat:@"live\n%s\n%llu\n%s\n%s", it->bsd, it->size, it->uuid, it->name] writeToFile:KEPT atomically:YES encoding:NSUTF8StringEncoding error:nil];
                return fd;
            }
            fprintf(stderr, "drives: %s doesn't open: %s\n", it->bsd, e);
            if (!strcmp(e, "blocked")) {
                const int a = ask([NSString stringWithFormat:@"macOS keeps Tape Deck from %@", name],
                    @"Turn on Tape Deck in System Settings › Privacy & Security › Full Disk Access. If it isn't in the list, drag it there from the Finder window that opens. macOS then asks to quit and reopen it, and it carries on here.",
                    @[@"Open Settings", @"Try Again", leave], nil, false);
                if (a == 0) { settings(); if (ask(@"Turned it on?", @"If macOS hasn't reopened Tape Deck itself, try again here.", @[@"Try Again", leave], nil, false) == 0) continue; return -1; }
                if (a == 1) continue;
                return -1;
            }
            const bool busy = !strcmp(e, "busy");
            what = [NSString stringWithFormat:busy ? @"%@ is in use" : @"%@ wasn't opened", name];
            more = busy ? @"Another app has files open on it. Close them and try again." : @"macOS needs your password to open a drive directly. Tape Deck doesn't see the password.";
        }
        if (ask(what, more, @[@"Try Again", leave], nil, false)) return -1;
    }
}

void mac_drive_gone(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        ask(@"The drive was disconnected", @"The deck was using it. What was being written may be incomplete. Connect it again, then start Tape Deck again.", @[@"Start Again"], nil, false);
        if (!mac_scripted) mac_again();
    });
}

void mac_format_drive(bool exfat)
{
    NSArray<NSString *> *k = lines(KEPT);
    if (k.count < 5) return;
    NSString *name = [NSString stringWithFormat:@"%@, %@", k[4].length ? k[4] : @"No name", big(strtoull(k[2].UTF8String, NULL, 10))], *as = exfat ? @"exFAT" : @"FAT32";
    if (ask([NSString stringWithFormat:@"Format “%@” as %@?", name, as],
            @"Everything on this drive is deleted, not only the deck's songs, recordings, tapes and history. This can't be undone.\n\nmacOS asks for your password. The app starts again now.",
            @[@"Cancel", @"Erase and Format"], nil, true) != 1) return;
    if (mac_next([[@[@"erase"] arrayByAddingObjectsFromArray:@[k[1], k[2], k[3], k[4], exfat ? @"64" : @"32"]] componentsJoinedByString:@"\n"])) mac_again();
}

void mac_pick_drive(mac_job_t j)
{
    mac_drive_t d[32];
    int n = mac_drives(d, 32), k = 0;
    for (int i = 0; i < n; i++) if (d[i].fits || j == CARD_OUT) d[k++] = d[i];
    if (!k) {
        ask(@"No drive or card found", j == CARD_OUT ? @"Connect one and try again. Drives with a Mac's own file system, such as a Time Machine drive, are never offered."
                                                     : @"Connect one with FAT32 or exFAT and try again. Disk Utility can erase a drive as ExFAT. That deletes everything on it.", @[@"OK"], nil, false);
        return;
    }
    NSPopUpButton *p = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 0, 300, 26) pullsDown:NO];
    for (int i = 0; i < k; i++) { [p.menu addItemWithTitle:called(&d[i]) action:nil keyEquivalent:@""]; if (mac_scripted) fprintf(stderr, "offered: %s\n", called(&d[i]).UTF8String); }
    NSString *what, *more, *go;
    if (j == CARD_LIVE) {
        what = @"Which drive or card should the deck use?";
        more = @"It plays from and records to the folder TapeDeck on it, and leaves everything else alone. Music in TapeDeck/Library shows up in the library. The drive isn't in the Finder meanwhile.\n\nmacOS asks for your password each time Tape Deck opens the drive. The app starts again now.";
        go = @"Use It";
    } else if (j == CARD_OUT) {
        what = @"Copy the deck's card onto which card?";
        more = @"Everything on that card is erased. It becomes an exact copy of the deck's card, with its songs, tapes and history.\n\nmacOS asks for your password. The app starts again now.";
        go = @"Continue";
    } else {
        what = @"Import which card?";
        more = @"An exact copy of it takes the place of the deck's card. The deck's card now, with its songs, tapes and history, goes to the Trash.\n\nmacOS asks for your password. The app starts again now.";
        go = @"Import";
    }
    if (ask(what, more, @[@"Cancel", go], p, j != CARD_LIVE) != 1) return;
    const mac_drive_t *it = &d[p.indexOfSelectedItem];
    if (j == CARD_OUT && ask([NSString stringWithFormat:@"Erase “%@”?", called(it)], @"Everything on it is deleted. This can't be undone.", @[@"Cancel", @"Erase and Copy"], nil, true) != 1) return;
    NSString *job = [NSString stringWithFormat:@"%@\n%s\n%llu\n%s\n%s", j == CARD_LIVE ? @"live" : j == CARD_OUT ? @"out" : @"in", it->bsd, it->size, it->uuid, it->name];
    if (j == CARD_LIVE ? [job writeToFile:KEPT atomically:YES encoding:NSUTF8StringEncoding error:nil] : mac_next(job)) mac_again();
}
