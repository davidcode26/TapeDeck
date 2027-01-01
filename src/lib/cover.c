#include "lib/cover.h"
#include "lib/library.h"
#include "musicweb/lyrics_find.h"
#include "audiofiles/media_read.h"
#include "server/decks.h"
#include "server/server.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COVER_MAX (4l * 1024 * 1024)

/* What Windows Media Player put into an album's folder when it had no cover for it: always the same film strip with a note */
#define NO_COVER     19460u
#define NO_COVER_SUM 0xf85d9e96u
static bool no_cover(const uint8_t *b, size_t n)
{
    uint32_t sum = 2166136261u;
    if (n != NO_COVER) return false;
    for (size_t i = 0; i < n; i++) sum = (sum ^ b[i]) * 16777619u;
    return sum == NO_COVER_SUM;
}
static bool from_file(const char *p, uint8_t **img, size_t *len)
{
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    bool ok = n > 0 && n < COVER_MAX && (*img = malloc((size_t)n));
    for (size_t at = 0; ok && at < (size_t)n;) {     /* in pieces: a song that plays reads the same card */
        const size_t k = (size_t)n - at < 16384 ? (size_t)n - at : 16384;
        ok = fread(*img + at, 1, k, f) == k;
        at += k;
    }
    fclose(f);
    if (ok && !no_cover(*img, (size_t)n)) { *len = (size_t)n; return true; }
    free(*img);
    *img = NULL;
    return false;
}

/* What is beside a song may be of another album: only where the folder has a single one it counts. A song that isn't in the library has its folder to itself */
static bool alone(const lib_track_t *t) { return !library_has(t->id) || library_own_folder(t->id, NULL); }
static bool named(const char *song, const char *name, char out[LIB_BESIDE])
{
    const char *slash = strrchr(song, '/');
    const int n = slash ? snprintf(out, LIB_BESIDE, "%.*s/%s", (int)(slash - song), song, name) : 0;
    return n > 0 && n < LIB_BESIDE;
}
/* Windows Media Player keeps the covers of a folder with many albums there, by a number that is in the songs, too */
static bool numbered(const lib_track_t *t, uint8_t **img, size_t *len)
{
    char no[37], name[64], p[LIB_BESIDE];
    if (t->format != MF_MP3 || !media_wm_album(t->path, no)) return false;
    snprintf(name, sizeof name, "AlbumArt_{%s}_Large.jpg", no);
    return named(t->path, name, p) && from_file(p, img, len);
}

/* Where the folder tells "Folder.jpg" from "folder.jpg" (the iPhone app, not a card): a picture beside the song that is called
 * cover, folder, front or album, in that order, whatever else its name has. On a card the two names above find it, and no folder is read through for it */
#ifdef TD_PLAIN_FILES
#include <dirent.h>
#include <strings.h>
static bool beside(const char *song, uint8_t **img, size_t *len)
{
    char dir[LIB_BESIDE], best[LIB_BESIDE] = "";
    snprintf(dir, sizeof dir, "%s", song);
    char *slash = strrchr(dir, '/');
    if (!slash) return false;
    *slash = 0;
    DIR *d = opendir(dir);
    if (!d) return false;
    int rank = 0;
    for (struct dirent *e; (e = readdir(d));) {
        const char *x = strrchr(e->d_name, '.');
        if (e->d_name[0] == '.' || !x || (strcasecmp(x, ".jpg") && strcasecmp(x, ".jpeg") && strcasecmp(x, ".png"))) continue;
        static const char *const names[] = { "cover", "folder", "front", "album" };
        int r = 0;                              /* not any picture: in a folder of many albums that is some other one's */
        for (int i = 0; i < 4; i++) if (strcasestr(e->d_name, names[i])) r = 5 - i;
        if (r > rank && strlen(dir) + strlen(e->d_name) + 2 <= sizeof best) { rank = r; snprintf(best, sizeof best, "%s/%s", dir, e->d_name); }
    }
    closedir(d);
    return best[0] && from_file(best, img, len);
}
#else
static bool beside(const char *song, uint8_t **img, size_t *len) { (void)song; (void)img; (void)len; return false; }
#endif

static uint8_t *(*s_elsewhere)(const char *song, size_t *len);

cover_t cover_find(const lib_track_t *t, uint8_t **img, size_t *len)
{
    if (!t->served) return cover_load(t, img, len) ? COVER_HERE : COVER_NONE;
    char p[128];
    *img = NULL;
    *len = 0;
    if (library_lent(t->id)) {               /* in its file, once that is here, or among those the group shares */
        if (decks_song(t->id, p) == DECKS_HERE && media_cover(p, img, len) == 0 && *img) return COVER_HERE;
        return s_elsewhere && (*img = s_elsewhere(t->path, len)) ? COVER_HERE : COVER_NONE;
    }
    const int there = sv_cover(library_text(t->id, LIB_COVER), p, sizeof p);
    return there > 0 && from_file(p, img, len) ? COVER_HERE : there ? COVER_NONE : COVER_LATER;
}

void cover_elsewhere(uint8_t *(*find)(const char *song, size_t *len)) { s_elsewhere = find; }

bool cover_load(const lib_track_t *t, uint8_t **img, size_t *len)
{
    *img = NULL;
    *len = 0;
    if (t->served) return cover_find(t, img, len) == COVER_HERE;
    if (t->has_art && media_cover(t->path, img, len) == 0 && *img) return true;
    char own[LIB_BESIDE];                          /* for this song alone: "Song.jpg" */
    if (lf_path(own, sizeof own, t->path, ".jpg") && from_file(own, img, len)) return true;
    static const char *const names[] = { "cover.jpg", "folder.jpg" };   /* FAT and exFAT ignore case */
    const bool all = alone(t);
    for (int i = 0; all && i < 2; i++) if (named(t->path, names[i], own) && from_file(own, img, len)) return true;
    if (numbered(t, img, len) || (all && beside(t->path, img, len))) return true;
    return s_elsewhere && (*img = s_elsewhere(t->path, len));
}
