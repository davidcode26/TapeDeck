/* The card is two folders of the phone's own file system, as on the iPhone (ios/card.c).
 *
 *   /sdcard/TapeDeck/Library/...   the app's folder on the phone's shared storage, which a computer sees over USB: any folder of music
 *                                  that is copied there is in the library, and what the deck records is in Recordings
 *   /sdcard/TapeDeck/Tapes/...     Tapes/... in there: beside the music, so it isn't shown as part of the library
 *   /sdcard/TapeDeck/Library/Phone Music/...   the phone's own Music folder, if the user wants its songs played from there. Read only: what would be
 *                                  written beside a song, a cover or lyrics, goes to card/beside/..., and is found there first
 *   all else                       card/..., in the app's private folder: the index, covers, history, half-made recordings
 */
#define _GNU_SOURCE
#define CARD_C
#include "../ios/card.h"
#include "android.h"
#include "chip.h"
#include "audiofiles/media_read.h"
#include "board/board.h"
#include <errno.h>
#include <sys/statvfs.h>

#define DECK  BOARD_SD_ROOT "/TapeDeck"
#define LIB   DECK "/Library"
#define TAPES DECK "/Tapes"
#define LONG  1100
#define PHONE "Phone Music"
#define MUSIC LIB "/" PHONE
char and_docs[512];
static char s_music[512];
static _Atomic bool s_has_music;                        /* s_music doesn't change any more once it is set */
void and_music(const char *dir)
{
    if (dir && !s_music[0]) snprintf(s_music, sizeof s_music, "%s", dir);
    s_has_music = dir != NULL;
}
bool and_has_music(void) { return s_has_music; }

static bool in(const char *p, const char *dir, const char **rest)
{
    const size_t n = strlen(dir);
    if (strncmp(p, dir, n) || (p[n] && p[n] != '/')) return false;
    *rest = p + n;
    return true;
}
/* A path in the phone's Music folder; r: below it */
static bool there(const char *p, const char **r) { return s_has_music && in(p, MUSIC, r); }
static bool song(const char *r) { return media_fmt_from_path(r) != MF_UNKNOWN; }
static const char *beside(char o[LONG], const char *r, bool make)     /* make: with the folders on the way */
{
    const int n = snprintf(o, LONG, "card/beside%s", r);
    if (make && n < LONG) for (char *s = o + 5; (s = strchr(s, '/')); *s++ = '/') { *s = 0; mkdir(o, 0700); }
    return o;
}
static const char *at(char o[LONG], const char *p)
{
    const char *r;
    struct stat st;
    if (there(p, &r)) { if (song(r) || stat(beside(o, r, false), &st) || !S_ISREG(st.st_mode)) snprintf(o, LONG, "%s%s", s_music, r); }
    else if (in(p, LIB, &r)) snprintf(o, LONG, "%s%s", and_docs, r);
    else if (in(p, TAPES, &r)) snprintf(o, LONG, "%s/Tapes%s", and_docs, r);
    else if (in(p, BOARD_SD_ROOT, &r)) snprintf(o, LONG, "card%s", r);
    else snprintf(o, LONG, "/not on the card");
    return o;
}

/* to write it, or to put it away: NULL if it can't be */
static const char *to(char o[LONG], const char *p)
{
    const char *r;
    if (!there(p, &r)) return at(o, p);
    if (!r[0] || song(r)) { errno = EROFS; return NULL; }
    return beside(o, r, true);
}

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
    struct statvfs s;
    if (statvfs(and_docs, &s)) return false;
    *total = (uint64_t)s.f_blocks * s.f_frsize;
    *free_bytes = (uint64_t)s.f_bavail * s.f_frsize;
    return true;
}

FILE *card_fopen(const char *path, const char *mode) { char p[LONG]; const char *a = mode[0] == 'r' && !strchr(mode, '+') ? at(p, path) : to(p, path); return a ? fopen(a, mode) : NULL; }
int   card_open(const char *path, int how, int mode) { char p[LONG]; const char *a = (how & O_ACCMODE) == O_RDONLY && !(how & O_CREAT) ? at(p, path) : to(p, path); return a ? open(a, how, mode) : -1; }
int   card_truncate(const char *path, off_t n) { char p[LONG]; const char *a = to(p, path); return a ? truncate(a, n) : -1; }
int   card_stat(const char *path, struct stat *st) { char p[LONG]; return stat(at(p, path), st); }
int   card_access(const char *path, int how) { char p[LONG]; return access(at(p, path), how); }
int   card_mkdir(const char *path, mode_t mode) { char p[LONG]; const char *r; (void)mode; if (there(path, &r)) { errno = access(at(p, path), F_OK) ? EROFS : EEXIST; return -1; } return mkdir(at(p, path), 0755); }
int   card_remove(const char *path) { char p[LONG]; const char *a = to(p, path); return a ? remove(a) : -1; }
int   card_rename(const char *from, const char *into)
{
    char p[LONG], q[LONG];
    if (!to(p, from) || !to(q, into)) return -1;
    if (!renameat2(AT_FDCWD, p, AT_FDCWD, q, RENAME_NOREPLACE)) return 0;
    if (errno != EINVAL && errno != ENOSYS) return -1;
    if (!access(q, F_OK)) { errno = EEXIST; return -1; }        /* the shared storage doesn't know that word on every phone */
    return rename(p, q);
}

struct dir { DIR *d; bool top, told; struct dirent music; };
DIR *card_opendir(const char *path)
{
    char p[LONG];
    struct dir *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->d = opendir(at(p, path));
    d->top = !strcmp(path, LIB);
    if (!d->d) { free(d); return NULL; }
    return (DIR *)(void *)d;
}
struct dirent *card_readdir(DIR *dir)
{
    struct dir *d = (struct dir *)(void *)dir;
    for (struct dirent *e; (e = readdir(d->d));) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && !(d->top && (!strcmp(e->d_name, "Tapes") || (s_has_music && !strcasecmp(e->d_name, PHONE))))) return e;
    if (!d->top || d->told || !s_has_music) return NULL;
    d->told = true;
    d->music = (struct dirent){ .d_type = DT_DIR, .d_name = PHONE };
    return &d->music;
}
int card_closedir(DIR *dir) { struct dir *d = (struct dir *)(void *)dir; const int r = closedir(d->d); free(d); return r; }
