/* Songs and folders dropped on the window go onto the card, and the library takes them in as it does whatever else is new there.
 * Each folder is copied first, then filed by its songs' own tags: Library/ARTIST/ALBUM/the file's name. What an album has more than
 * one artist for stays together. Nothing on the card is replaced, and nothing on the Mac is changed. */
#define CARD_C                                          /* fopen and the others are the Mac's here */
#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include "chip.h"
#include "card.h"
#include "mac.h"
#include "app/app_events.h"
#include "app/awake.h"
#include "app/power.h"
#include "board/board.h"
#include "lib/library.h"
#include "play/media_read.h"
#include "rec/rec_files.h"
#include "rec/recorder.h"
#include "ui/ui.h"

#define TMP TD_ROOT "/.drop"

_Atomic bool mac_ready;

@interface Song : NSObject
@property NSString *from, *name, *artist, *album;       /* name: without its ending */
@property const char *ext;
@property int no;
@property uint64_t size;
@end
@implementation Song
@end

typedef struct { int n, all, added, had, cant, failed; } tally_t;

static void note(NSString *s) { ui_note(s.UTF8String); }

static NSString *tag(const char *s) { return [@(s) stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet] ?: @""; }

/* Copies it to where it can be looked at, and does. nil: nothing for the library */
static Song *fetch(NSURL *u, tally_t *t)
{
    Song *s = [Song new];
    const char *from = u.fileSystemRepresentation;
    s.from = u.path;
    s.no = t->n;
    s.ext = strrchr(from, '.');
    s.name = u.lastPathComponent.stringByDeletingPathExtension.precomposedStringWithCanonicalMapping;
    char tmp[64];
    snprintf(tmp, sizeof tmp, TMP "/%d%s", s.no, s.ext);
    if (!mac_card_put(from, tmp)) {
        fprintf(stderr, "drop: can't copy %s\n", from);
        t->failed++;
        return nil;
    }
    struct stat st;
    media_info_t *mi = calloc(1, sizeof *mi);
    const bool plays = !card_stat(tmp, &st) && media_probe(tmp, mi) == 0 && media_playable(mi);
    if (plays) {
        s.size = (uint64_t)st.st_size;
        s.artist = tag(mi->artist);
        s.album = tag(mi->album);
    }
    /* the same file under another name */
    const uint32_t id = plays && mi->artist[0] && mi->title[0] ? library_find_song(mi->artist, mi->title) : LIB_NONE;
    lib_track_t *k = calloc(1, sizeof *k);
    const bool had = id != LIB_NONE && library_get(id, k) && !k->served && k->size == s.size;
    free(k);
    free(mi);
    if (plays && !had) return s;
    if (had) t->had++; else t->cant++;
    card_remove(tmp);
    return nil;
}

/* Who an album is filed under: whoever has more than half of it */
static NSString *artist_of(NSArray<Song *> *album)
{
    NSCountedSet *who = [NSCountedSet new];
    for (Song *s in album) [who addObject:s.artist];
    for (NSString *a in who) if ([who countForObject:a] * 2 > album.count) return a;
    return @"Various Artists";
}

/* extras: the words and pictures that came with them, by their path in small letters */
static void file(NSArray<Song *> *album, NSDictionary<NSString *, NSURL *> *extras, bool alone, tally_t *t)
{
    char artist[64], name[72], dir[200], stem[80], tmp[64], to[256];
    rf_sanitize(artist, sizeof artist, artist_of(album).UTF8String, "Unknown Artist");
    rf_sanitize(name, sizeof name, album[0].album.UTF8String, "Unknown Album");
    snprintf(dir, sizeof dir, TD_LIB_DIR "/%s/%s", artist, name);
    if (rf_mkdirs(dir)) { t->failed += (int)album.count; return; }
    for (Song *s in album) {
        struct stat st;
        snprintf(tmp, sizeof tmp, TMP "/%d%s", s.no, s.ext);
        rf_sanitize(stem, sizeof stem, s.name.UTF8String, "Untitled");
        snprintf(to, sizeof to, "%s/%s%s", dir, stem, s.ext);
        if (!card_stat(to, &st) && (uint64_t)st.st_size == s.size) { t->had++; card_remove(tmp); continue; }
        if (rf_unique_path(to, sizeof to, dir, stem, s.ext + 1) || card_rename(tmp, to)) { t->failed++; card_remove(tmp); continue; }
        t->added++;
        fprintf(stderr, "drop: %s\n", to);
        NSURL *words = extras[[s.from.stringByDeletingPathExtension stringByAppendingString:@".lrc"].lowercaseString];
        if (words) {
            snprintf(strrchr(to, '.'), 5, ".lrc");
            if (!rf_exists(to)) mac_card_put(words.fileSystemRepresentation, to);
        }
    }
    if (!alone) return;                                 /* a folder of several albums: whose cover is it? */
    for (NSString *n in @[@"cover.jpg", @"folder.jpg"]) {
        snprintf(to, sizeof to, "%s/%s", dir, n.UTF8String);
        if (rf_exists(to)) return;
    }
    for (NSString *n in @[@"cover.jpg", @"folder.jpg"]) {
        NSURL *u = extras[[album[0].from.stringByDeletingLastPathComponent stringByAppendingPathComponent:n].lowercaseString];
        if (!u) continue;
        snprintf(to, sizeof to, "%s/cover.jpg", dir);
        mac_card_put(u.fileSystemRepresentation, to);
        return;
    }
}

static void clear(void)                                 /* also what an app that was cut short left */
{
    char p[300];
    DIR *d = card_opendir(TMP);
    if (!d) return;
    for (struct dirent *e; (e = card_readdir(d));) { snprintf(p, sizeof p, TMP "/%s", e->d_name); card_remove(p); }
    card_closedir(d);
    card_remove(TMP);
}

static void scanned(void)                               /* until no scan runs */
{
    for (lib_status_t s; library_status(&s), s.scanning && !mac_card_stop;) usleep(100000);
    usleep(400000);                                     /* and the deck has heard of its end */
}

static uint64_t room_on_mac(void)
{
    NSNumber *n = nil;
    [[NSURL fileURLWithPath:NSFileManager.defaultManager.currentDirectoryPath] getResourceValue:&n forKey:NSURLVolumeAvailableCapacityForImportantUsageKey error:nil];
    return n.unsignedLongLongValue;
}

static void drop(NSArray<NSURL *> *urls)
{
    for (int i = 0; !mac_ready && !mac_card_stop; i++) { if (i > 200) return; usleep(100000); }
    uint64_t total, room, need = 0;
    if (!board_sd_space(&total, &room)) { note(@"There is no card to put songs on"); return; }

    /* what there is, folder by folder */
    NSMutableArray<NSMutableArray<NSURL *> *> *folders = [NSMutableArray array];
    NSMutableDictionary<NSString *, NSMutableArray *> *by = [NSMutableDictionary dictionary];
    NSMutableDictionary<NSString *, NSURL *> *extras = [NSMutableDictionary dictionary];
    tally_t t = { 0 };
    NSMutableArray<NSURL *> *files = [NSMutableArray array];
    for (NSURL *u in urls) {
        NSNumber *is_dir = nil;
        [u getResourceValue:&is_dir forKey:NSURLIsDirectoryKey error:nil];
        if (!is_dir.boolValue) { [files addObject:u]; continue; }
        for (NSURL *f in [NSFileManager.defaultManager enumeratorAtURL:u includingPropertiesForKeys:@[NSURLIsRegularFileKey, NSURLFileSizeKey]
                                                      options:NSDirectoryEnumerationSkipsHiddenFiles | NSDirectoryEnumerationSkipsPackageDescendants errorHandler:nil]) [files addObject:f];
    }
    for (NSURL *f in files) {
        NSNumber *plain = nil, *size = nil;
        [f getResourceValue:&plain forKey:NSURLIsRegularFileKey error:nil];
        if (!plain.boolValue) continue;
        if (media_fmt_from_path(f.fileSystemRepresentation) == MF_UNKNOWN) {
            NSString *e = f.pathExtension.lowercaseString;
            if ([e isEqual:@"lrc"] || [e isEqual:@"jpg"]) extras[f.path.lowercaseString] = f;
            else if ([[UTType typeWithFilenameExtension:e] conformsToType:UTTypeAudio]) t.cant++;
            continue;
        }
        [f getResourceValue:&size forKey:NSURLFileSizeKey error:nil];
        need += size.unsignedLongLongValue;
        NSString *dir = f.path.stringByDeletingLastPathComponent;
        if (!by[dir]) [folders addObject:by[dir] = [NSMutableArray array]];
        [by[dir] addObject:f];
        t.all++;
    }
    if (!t.all) { note(t.cant ? @"The deck can't play files of that kind" : @"No songs in there"); return; }
    if (need + (100 << 20) > room) { note(@"The card hasn't enough room for all that"); return; }
    if (need + (1ull << 30) > room_on_mac()) { note(@"The Mac's disk hasn't enough room for all that"); return; }

    clear();
    if (rf_mkdirs(TMP)) { note(@"The card can't be written on"); return; }
    for (NSArray<NSURL *> *folder in folders) @autoreleasepool {
        NSMutableArray<NSMutableArray<Song *> *> *albums = [NSMutableArray array];
        NSMutableDictionary<NSString *, NSMutableArray *> *named = [NSMutableDictionary dictionary];
        for (NSURL *u in folder) {
            if (mac_card_stop) break;
            static CFAbsoluteTime said;
            t.n++;
            if (t.n == 1 || CFAbsoluteTimeGetCurrent() - said > 1) {
                said = CFAbsoluteTimeGetCurrent();
                note([NSString stringWithFormat:@"Copying song %d of %d", t.n, t.all]);
            }
            Song *s = fetch(u, &t);
            if (!s) continue;
            NSString *k = s.album.lowercaseString;
            if (!named[k]) [albums addObject:named[k] = [NSMutableArray array]];
            [named[k] addObject:s];
        }
        if (mac_card_stop) break;
        for (NSArray<Song *> *a in albums) file(a, extras, albums.count == 1, &t);
    }
    clear();
    if (mac_card_stop) return;
    if (t.added) {
        scanned();                                      /* one that runs already may have been past them */
        td_post(TD_EVT_UI_REBUILD_LIBRARY, NULL, 0);
        usleep(300000);
        scanned();
    }
    NSMutableString *m = [NSMutableString stringWithString:!t.added ? @"No songs added" : t.added == 1 ? @"1 song added" : [NSString stringWithFormat:@"%d songs added", t.added]];
    if (t.had) [m appendFormat:@", %d there already", t.had];
    if (t.cant) [m appendFormat:@", %d can't be played", t.cant];
    if (t.failed) [m appendFormat:@", %d not copied", t.failed];
    fprintf(stderr, "drop: %s\n", m.UTF8String);
    note(m);
}

static dispatch_queue_t queue(void)                     /* one drop after another */
{
    static dispatch_queue_t q;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ q = dispatch_queue_create("drop", DISPATCH_QUEUE_SERIAL); });
    return q;
}
bool mac_drop(NSPasteboard *p)
{
    NSArray<NSURL *> *urls = [p readObjectsForClasses:@[NSURL.class] options:@{ NSPasteboardURLReadingFileURLsOnlyKey: @YES }];
    if (!urls.count) return false;
    dispatch_async(queue(), ^{ @autoreleasepool {
        for (NSURL *u in urls) [u startAccessingSecurityScopedResource];
        if (mac_ready) power_enter();                   /* asleep, the deck has let go of the card */
        awake_t *a = awake_acquire("songs from the Mac");
        if (mac_ready) { ui_wake(); power_leave(); }
        drop(urls);
        awake_release(a);
        for (NSURL *u in urls) [u stopAccessingSecurityScopedResource];
    } });
    return true;
}
void mac_drop_end(void)                                 /* the app quits: not in the middle of a file */
{
    mac_card_stop = true;
    dispatch_block_t b = dispatch_block_create(0, ^{});
    dispatch_async(queue(), b);
    dispatch_block_wait(b, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC));
}
