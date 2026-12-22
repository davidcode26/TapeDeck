#include "lib/playlist.h"
#include "lib/library.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define EXT ".m3u8"

static int cmp(const void *a, const void *b) { return strcasecmp(((const playlist_t *)a)->name, ((const playlist_t *)b)->name); }

uint32_t playlist_list(const char *dir, playlist_t **out)
{
    *out = NULL;
    uint32_t n = 0, cap = 0;
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l <= 5 || strcasecmp(e->d_name + l - 5, EXT) || l - 5 >= sizeof(playlist_t)) continue;
        if (n == cap) {
            playlist_t *t = realloc(*out, (cap += 32) * sizeof *t);
            if (!t) break;
            *out = t;
        }
        snprintf((*out)[n++].name, sizeof(playlist_t), "%.*s", (int)(l - 5), e->d_name);
    }
    closedir(d);
    if (n) qsort(*out, n, sizeof **out, cmp);
    return n;
}

/* dir + "/" + a path from the playlist, with "." and ".." worked out */
static bool resolve(char *out, size_t cap, const char *dir, const char *p)
{
    size_t n = 0;
    if (*p != '/') {
        n = (size_t)snprintf(out, cap, "%s", dir);
        if (n >= cap) return false;
    }
    while (*p) {
        size_t l = strcspn(p, "/\\");
        if (l == 2 && !memcmp(p, "..", 2)) { while (n && out[n - 1] != '/') n--; if (n) n--; }
        else if (l && !(l == 1 && *p == '.')) {
            if (n + l + 2 > cap) return false;
            out[n++] = '/';
            memcpy(out + n, p, l);
            n += l;
        }
        p += l;
        if (*p) p++;
    }
    out[n] = 0;
    return true;
}

uint32_t playlist_load(const char *dir, const char *name, uint32_t **ids)
{
    *ids = NULL;
    char path[300], line[512];
    snprintf(path, sizeof path, "%s/%s" EXT, dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint32_t n = 0, cap = 0;
    while (fgets(line, sizeof line, f)) {
        char *s = line;
        if (!strncmp(s, "\xEF\xBB\xBF", 3)) s += 3;
        s[strcspn(s, "\r\n")] = 0;
        if (!*s || *s == '#' || !resolve(path, sizeof path, dir, s)) continue;
        uint32_t id = library_find(path);
        if (id == LIB_NONE) continue;
        if (n == cap) {
            uint32_t *t = realloc(*ids, (cap = cap ? cap * 2 : 64) * sizeof *t);
            if (!t) break;
            *ids = t;
        }
        (*ids)[n++] = id;
    }
    fclose(f);
    return n;
}

int playlist_save_mix(const char *dir, const uint32_t *ids, uint32_t n, playlist_t *made)
{
    char path[300];
    FILE *f = NULL;
    for (unsigned i = 1; i < 1000; i++) {
        snprintf(made->name, sizeof made->name, "Mix %02u", i);
        snprintf(path, sizeof path, "%s/%s" EXT, dir, made->name);
        if (access(path, F_OK) == 0) continue;
        f = fopen(path, "wb");
        break;
    }
    if (!f) return -1;
    const char *slash = strrchr(dir, '/');
    size_t up = slash ? (size_t)(slash - dir) : 0;             /* playlists sit beside the library folder */
    bool ok = fputs("#EXTM3U\n", f) >= 0;
    for (uint32_t i = 0; ok && i < n; i++) {
        lib_track_t *t = malloc(sizeof *t);
        if (t && library_get(ids[i], t)) {
            bool rel = !strncmp(t->path, dir, up) && t->path[up] == '/';
            ok = fprintf(f, "#EXTINF:%u,%s - %s\n%s%s\n", (unsigned)(t->duration_ms / 1000), t->artist, t->title,
                         rel ? ".." : "", rel ? t->path + up : t->path) > 0;
        }
        free(t);
    }
    if (fflush(f) != 0 || fsync(fileno(f)) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    if (!ok) remove(path);
    return ok ? 0 : -1;
}
