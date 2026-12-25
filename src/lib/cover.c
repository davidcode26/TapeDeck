#include "lib/cover.h"
#include "musicweb/lyrics_find.h"
#include "audiofiles/media_read.h"
#include "server/decks.h"
#include "server/server.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COVER_MAX (4l * 1024 * 1024)

static bool from_file(const char *p, uint8_t **img, size_t *len)
{
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    const bool ok = n > 0 && n < COVER_MAX && (*img = malloc((size_t)n)) && fread(*img, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (ok) { *len = (size_t)n; return true; }
    free(*img);
    *img = NULL;
    return false;
}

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
    char own[300];                          /* for this song alone: "Song.jpg" */
    if (lf_path(own, sizeof own, t->path, ".jpg") && from_file(own, img, len)) return true;
    static const char *const names[] = { "cover.jpg", "folder.jpg" };   /* FAT and exFAT ignore case */
    for (int i = 0; i < 2; i++) {
        char p[300];
        snprintf(p, sizeof p, "%s", t->path);
        char *slash = strrchr(p, '/');
        if (!slash) return false;
        snprintf(slash + 1, sizeof p - (size_t)(slash + 1 - p), "%s", names[i]);
        if (from_file(p, img, len)) return true;
    }
    return s_elsewhere && (*img = s_elsewhere(t->path, len));
}
