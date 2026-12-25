/* The card is two folders of the phone's own file system.
 *
 *   /sdcard/TapeDeck/Library/...   Documents/..., which the Finder and the Files app show: any folder of music that is dragged
 *                                  there is in the library, and what the deck records is in Documents/Recordings
 *   /sdcard/TapeDeck/Tapes/...     Documents/Tapes/...: beside the music there, so it isn't shown as part of the library
 *   all else                       card/..., in the app's private folder: the index, covers, history, half-made recordings
 */
#define CARD_C
#include "card.h"
#include "ios.h"
#include "chip.h"
#include "board/board.h"
#include <CoreFoundation/CoreFoundation.h>
#include <errno.h>
#include <sys/mount.h>

#define DECK  BOARD_SD_ROOT "/TapeDeck"
#define LIB   DECK "/Library"
#define TAPES DECK "/Tapes"
#define LONG  1100
char ios_docs[512];

static bool in(const char *p, const char *dir, const char **rest)
{
    const size_t n = strlen(dir);
    if (strncmp(p, dir, n) || (p[n] && p[n] != '/')) return false;
    *rest = p + n;
    return true;
}
static const char *at(char o[LONG], const char *p)
{
    const char *r;
    if (in(p, LIB, &r)) snprintf(o, LONG, "%s%s", ios_docs, r);
    else if (in(p, TAPES, &r)) snprintf(o, LONG, "%s/Tapes%s", ios_docs, r);
    else if (in(p, BOARD_SD_ROOT, &r)) snprintf(o, LONG, "card%s", r);
    else snprintf(o, LONG, "/not on the card");
    return o;
}

void ios_real_path(char *o, const char *path) { at(o, path); }

esp_err_t board_sd_mount(void)
{
    char p[LONG];
    if (mkdir("card", 0700) && errno != EEXIST) return ESP_FAIL;
    mkdir(at(p, DECK), 0700);
    return ESP_OK;
}
bool board_sd_sleep(bool on) { return !on; }
bool board_sd_space(uint64_t *total, uint64_t *free_bytes)
{
    struct statfs s;
    if (statfs(".", &s)) return false;
    *total = (uint64_t)s.f_blocks * s.f_bsize;
    *free_bytes = (uint64_t)s.f_bavail * s.f_bsize;
    extern uint64_t ios_room(void);                         /* as the iPhone's own settings count it */
    if (ios_room() > *free_bytes) *free_bytes = ios_room();
    return true;
}

FILE *card_fopen(const char *path, const char *mode) { char p[LONG]; return fopen(at(p, path), mode); }
int   card_open(const char *path, int how, int mode) { char p[LONG]; return open(at(p, path), how, mode); }
int   card_truncate(const char *path, off_t n) { char p[LONG]; return truncate(at(p, path), n); }
int   card_stat(const char *path, struct stat *st) { char p[LONG]; return stat(at(p, path), st); }
int   card_access(const char *path, int how) { char p[LONG]; return access(at(p, path), how); }
int   card_mkdir(const char *path, mode_t mode) { char p[LONG]; (void)mode; return mkdir(at(p, path), 0755); }
int   card_remove(const char *path) { char p[LONG]; return remove(at(p, path)); }
int   card_rename(const char *from, const char *to)
{
    char p[LONG], q[LONG];
    return renamex_np(at(p, from), at(q, to), RENAME_EXCL);
}

struct dir { DIR *d; bool top; struct dirent e; };
DIR *card_opendir(const char *path)
{
    char p[LONG];
    struct dir *d = calloc(1, sizeof *d);
    d->d = opendir(at(p, path));
    d->top = !strcmp(path, LIB);
    if (!d->d) { free(d); return NULL; }
    return (DIR *)(void *)d;
}
struct dirent *card_readdir(DIR *dir)
{
    struct dir *d = (struct dir *)(void *)dir;
    for (struct dirent *e; (e = readdir(d->d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || (d->top && (!strcmp(e->d_name, "Tapes") || !strcmp(e->d_name, "Inbox")))) continue;      /* Inbox: iOS puts there what other apps send */
        d->e = *e;
        /* the Finder may write an é as two characters, which the screens can't show; iOS finds the file by either */
        CFMutableStringRef s = CFStringCreateMutable(NULL, 0);
        CFStringAppendCString(s, e->d_name, kCFStringEncodingUTF8);
        CFStringNormalize(s, kCFStringNormalizationFormC);
        if (!CFStringGetLength(s) || !CFStringGetCString(s, d->e.d_name, sizeof d->e.d_name, kCFStringEncodingUTF8)) d->e = *e;
        CFRelease(s);
        return &d->e;
    }
    return NULL;
}
int card_closedir(DIR *dir) { struct dir *d = (struct dir *)(void *)dir; const int r = closedir(d->d); free(d); return r; }
