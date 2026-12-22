#include "lib/cover.h"
#include "play/media_read.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COVER_MAX (4l * 1024 * 1024)

bool cover_load(const lib_track_t *t, uint8_t **img, size_t *len)
{
    *img = NULL;
    *len = 0;
    if (t->has_art && media_cover(t->path, img, len) == 0 && *img) return true;
    static const char *const names[] = { "cover.jpg", "folder.jpg" };   /* FAT and exFAT ignore case */
    for (int i = 0; i < 2; i++) {
        char p[300];
        snprintf(p, sizeof p, "%s", t->path);
        char *slash = strrchr(p, '/');
        if (!slash) return false;
        snprintf(slash + 1, sizeof p - (size_t)(slash + 1 - p), "%s", names[i]);
        FILE *f = fopen(p, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        bool ok = n > 0 && n < COVER_MAX && (*img = malloc((size_t)n)) && fread(*img, 1, (size_t)n, f) == (size_t)n;
        fclose(f);
        if (ok) { *len = (size_t)n; return true; }
        free(*img);
        *img = NULL;
    }
    return false;
}
