#include "lib/playlist.h"
#include "lib/library.h"
#include "rec/rec_files.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define EXT ".m3u8"

static _Atomic uint32_t s_changes;
uint32_t playlist_changes(void) { return s_changes; }
void playlist_touched(void) { s_changes++; }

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

/* "sub:/…#0badcafe": where the "#" is, else NULL */
static const char *server_of(const char *line)
{
    const size_t n = strlen(line);
    if (strncmp(line, LIB_SERVED, sizeof LIB_SERVED - 1) || n < sizeof LIB_SERVED + 8) return NULL;
    const char *h = line + n - 9;
    return *h == '#' && strspn(h + 1, "0123456789abcdef") == 8 ? h : NULL;
}

/* dir + "/" + a path from the playlist, with "." and ".." worked out */
bool playlist_resolve(char *out, size_t cap, const char *dir, const char *p)
{
    if (!strncmp(p, LIB_SERVED, sizeof LIB_SERVED - 1)) {      /* not a file */
        const char *h = server_of(p);
        return (size_t)snprintf(out, cap, "%.*s", h ? (int)(h - p) : (int)strlen(p), p) < cap;
    }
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

/* the songs that are here, and how many aren't. A line whose file isn't here may still say which song it is */
static uint32_t load(const char *dir, const char *name, uint32_t **ids, uint32_t *elsewhere)
{
    if (ids) *ids = NULL;
    char path[300], line[512], track[64] = "";
    snprintf(path, sizeof path, "%s/%s" EXT, dir, name);
    rf_playlists_lock(true);                                   /* nobody can add to a file that is open here */
    FILE *f = fopen(path, "rb");
    uint32_t n = 0, cap = 0;
    for (bool more = f != NULL; more;) {
        more = fgets(line, sizeof line, f) != NULL;
        char *s = more ? line : "";
        if (!strncmp(s, "\xEF\xBB\xBF", 3)) s += 3;
        if (more) s[strcspn(s, "\r\n")] = 0;
        const bool mark = !strncmp(s, PLAYLIST_SONG, sizeof PLAYLIST_SONG - 1), file = more && *s && *s != '#';
        uint32_t id = LIB_NONE;
        if (file && playlist_resolve(path, sizeof path, dir, s)) id = library_find(path);
        else if (!file && (!track[0] || (more && !mark && strncmp(s, "#EXTINF", 7)))) { if (mark) snprintf(track, sizeof track, "%s", s + sizeof PLAYLIST_SONG - 1); continue; }
        if (id == LIB_NONE && track[0]) {
            id = library_find_track(track);
            if (id == LIB_NONE && elsewhere && strncmp(s, LIB_SERVED, sizeof LIB_SERVED - 1)) ++*elsewhere;
        }
        track[0] = 0;
        if (mark) snprintf(track, sizeof track, "%s", s + sizeof PLAYLIST_SONG - 1);
        if (id == LIB_NONE || !ids) continue;
        if (n == cap) {
            uint32_t *t = realloc(*ids, (cap = cap ? cap * 2 : 64) * sizeof *t);
            if (!t) break;
            *ids = t;
        }
        (*ids)[n++] = id;
    }
    if (f) fclose(f);
    rf_playlists_lock(false);
    return n;
}
uint32_t playlist_load(const char *dir, const char *name, uint32_t **ids) { return load(dir, name, ids, NULL); }
uint32_t playlist_elsewhere(const char *dir, const char *name) { uint32_t n = 0; load(dir, name, NULL, &n); return n; }

static int cmp_path(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* the line names one of these files */
static bool names_one(const char *dir, const char *line, char *const *from, uint32_t n)
{
    char full[300];
    const char *key = full;
    return *line && *line != '#' && playlist_resolve(full, sizeof full, dir, line) && bsearch(&key, from, n, sizeof *from, cmp_path);
}

static int cmp_edit(const void *a, const void *b) { return strcmp(((const playlist_edit_t *)a)->line, ((const playlist_edit_t *)b)->line); }

/* What is to change: the songs `from` (sorted) become `to`, NULL = nothing; or, if e is there, line by line */
typedef struct { char *const *from; uint32_t n; const char *to; const playlist_edit_t *e; } change_t;

static bool changes(const char *dir, const char *line, const change_t *c, const char **to)
{
    *to = c->to;
    if (!c->e) return names_one(dir, line, c->from, c->n);
    const playlist_edit_t k = { .line = (char *)line }, *e = bsearch(&k, c->e, c->n, sizeof *c->e, cmp_edit);
    if (e) *to = e->to;
    return e != NULL;
}

/* 1: changed, 0: not listed there */
static int replace_in(const char *dir, const char *name, const change_t *c)
{
    const char *to;
    char path[300], tmp[310], line[512], info[640] = "";       /* #EXTINF, and which song it is */
    snprintf(path, sizeof path, "%s/%s" EXT, dir, name);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(path, "rb"), *o = NULL;
    if (!f) return -1;
    bool found = false, ok = true;
    while (!found && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        found = changes(dir, line, c, &to);
    }
    if (found) {
        const char *slash = strrchr(dir, '/');
        size_t up = slash ? (size_t)(slash - dir) : 0;
        rewind(f);
        ok = (o = fopen(tmp, "wb")) != NULL;
        while (ok && fgets(line, sizeof line, f)) {
            size_t l = strcspn(line, "\r\n");
            char end = line[l];
            line[l] = 0;
            const bool hit = changes(dir, line, c, &to), rel = hit && to && !strncmp(to, dir, up) && to[up] == '/';
            line[l] = end;
            char *song = strstr(info, "\n" PLAYLIST_SONG);
            if (hit && !to) {                                    /* and the title before it. Only the file is gone: another device may have the song */
                if (song && !c->e) ok = ok && fputs(info, o) >= 0;
                info[0] = 0;
                continue;
            }
            if (hit && c->e && song) song[1] = 0;                /* it is another one now */
            if (info[0] && !song && !strncmp(line, PLAYLIST_SONG, sizeof PLAYLIST_SONG - 1) && strlen(info) + strlen(line) < sizeof info) { strcat(info, line); continue; }
            if (info[0]) ok = ok && fputs(info, o) >= 0;
            info[0] = 0;
            if (hit) ok = ok && fprintf(o, "%s%s\n", rel ? ".." : "", rel ? to + up : to) > 0;
            else if (!strncmp(line, "#EXTINF", 7) && end) strcpy(info, line);
            else ok = ok && fputs(line, o) >= 0;
        }
        if (ok && info[0]) ok = fputs(info, o) >= 0;
        if (o && (fflush(o) != 0 || fsync(fileno(o)) != 0)) ok = false;
        if (o && fclose(o) != 0) ok = false;
    }
    fclose(f);
    if (!found) return 0;
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    else remove(tmp);
    return ok ? 1 : -1;
}

static int replace_all(const char *dir, const change_t *c)
{
    playlist_t *l;
    uint32_t n = playlist_list(dir, &l);
    int changed = 0;
    bool ok = true;
    for (uint32_t i = 0; i < n; i++) {
        rf_playlists_lock(true);                               /* the recorder adds to them too */
        int r = replace_in(dir, l[i].name, c);
        rf_playlists_lock(false);
        if (r < 0) ok = false; else changed += r;
    }
    free(l);
    if (changed) playlist_touched();
    return ok ? changed : -1;
}

int playlist_replace(const char *dir, const char *from, const char *to) { char *f = (char *)from; return replace_all(dir, &(change_t){ .from = &f, .n = 1, .to = to }); }
int playlist_drop(const char *dir, char *const *paths, uint32_t n) { return n ? replace_all(dir, &(change_t){ .from = paths, .n = n }) : 0; }
int playlist_edit(const char *dir, const playlist_edit_t *e, uint32_t n) { return n ? replace_all(dir, &(change_t){ .n = n, .e = e }) : 0; }

void playlist_of_server(const char *dir, const char *name, uint32_t server, void (*one)(void *, const char *, const char *, const char *), void *ctx)
{
    char full[300], line[512], text[256] = "", want[9];
    snprintf(full, sizeof full, "%s/%s" EXT, dir, name);
    snprintf(want, sizeof want, "%08lx", (unsigned long)server);
    rf_playlists_lock(true);
    FILE *f = fopen(full, "rb");
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        const char *comma = strchr(line, ','), *h = server_of(line);
        if (!strncmp(line, "#EXTINF", 7)) { snprintf(text, sizeof text, "%s", comma ? comma + 1 : ""); continue; }
        if (h && !strcmp(h + 1, want) && playlist_resolve(full, sizeof full, dir, line)) one(ctx, line, full, text);
        if (line[0] != '#') text[0] = 0;
    }
    if (f) fclose(f);
    rf_playlists_lock(false);
}

void playlist_paths_free(char **paths, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) free(paths[i]);
    free(paths);
}

uint32_t playlist_paths(const char *dir, const char *file, char ***out)
{
    char full[300], line[512], **p = NULL;
    uint32_t n = 0, cap = 0, k = 0;
    FILE *f = fopen(file, "rb");
    while (f && fgets(line, sizeof line, f)) {
        char *s = line;
        if (!strncmp(s, "\xEF\xBB\xBF", 3)) s += 3;
        s[strcspn(s, "\r\n")] = 0;
        if (!*s || *s == '#' || !playlist_resolve(full, sizeof full, dir, s)) continue;
        if (n == cap) {
            char **t = realloc(p, (cap = cap ? cap * 2 : 64) * sizeof *t);
            if (!t) break;
            p = t;
        }
        if (!(p[n] = strdup(full))) break;
        n++;
    }
    if (f) fclose(f);
    if (n) qsort(p, n, sizeof *p, cmp_path);
    for (uint32_t i = 0; i < n; i++) {
        if (k && !strcmp(p[k - 1], p[i])) free(p[i]);
        else p[k++] = p[i];
    }
    *out = p;
    return k;
}

uint32_t playlist_served(const char *dir, const char *name, char ***paths)
{
    char file[300];
    snprintf(file, sizeof file, "%s/%s" EXT, dir, name);
    rf_playlists_lock(true);
    const uint32_t n = playlist_paths(dir, file, paths);
    rf_playlists_lock(false);
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) if (!strncmp((*paths)[i], LIB_SERVED, sizeof LIB_SERVED - 1)) (*paths)[k++] = (*paths)[i]; else free((*paths)[i]);
    return k;
}

int playlist_delete(const char *dir, const char *name)
{
    char path[300];
    snprintf(path, sizeof path, "%s/%s" EXT, dir, name);
    rf_playlists_lock(true);
    int rc = remove(path);
    rf_playlists_lock(false);
    playlist_touched();
    return rc;
}

static int cmp_id(const void *a, const void *b) { const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }

uint32_t playlist_shared(const char *dir, const char *except, const uint32_t *ids, uint32_t n, uint32_t *songs)
{
    playlist_t *l = NULL;
    uint32_t *want = malloc((n ? n : 1) * sizeof *want), tapes = 0;
    bool *seen = calloc(n ? n : 1, sizeof *seen);
    const uint32_t nl = want && seen && n ? playlist_list(dir, &l) : 0;
    *songs = 0;
    if (nl) { memcpy(want, ids, n * sizeof *want); qsort(want, n, sizeof *want, cmp_id); }
    for (uint32_t i = 0; i < nl; i++) {
        if (!strcmp(l[i].name, except)) continue;
        uint32_t *has;
        const uint32_t m = playlist_load(dir, l[i].name, &has);
        bool any = false;
        for (uint32_t k = 0; k < m; k++) {
            const uint32_t *w = bsearch(&has[k], want, n, sizeof *want, cmp_id);
            if (!w) continue;
            any = true;
            if (!seen[w - want]) { seen[w - want] = true; (*songs)++; }
        }
        free(has);
        tapes += any;
    }
    free(l); free(want); free(seen);
    return tapes;
}

size_t playlist_number(const char *name)
{
    size_t n = strncmp(name, "Tape ", 5) ? 0 : strspn(name + 5, "0123456789");
    return n && (!name[5 + n] || name[5 + n] == ' ') ? 5 + n : 0;
}

const char *playlist_title(const char *name)
{
    const size_t n = playlist_number(name);
    return n && name[n] && name[n + 1] ? name + n + 1 : name;
}

int playlist_rename(const char *dir, const char *old, const char *name, playlist_t *made)
{
    char label[sizeof made->name], from[300], to[300];
    const size_t n = playlist_number(old);
    const size_t skip = strspn(name, " .");
    rf_sanitize(label, sizeof label - n - 6, name, "");                /* room for the number and " (12)" */
    if (!name[skip] || !label[0]) { if (!n) return -1; label[0] = 0; }
    if (!n && playlist_number(label)) return -1;                             /* the recorder would take it for its own */
    snprintf(from, sizeof from, "%s/%s" EXT, dir, old);
    rf_playlists_lock(true);
    int rc = -1;
    for (int i = 1; rc && i < 100; i++) {
        int l = n && !label[0] ? snprintf(made->name, sizeof made->name, "%.*s", (int)n, old)
                               : snprintf(made->name, sizeof made->name, "%.*s%s%s", (int)n, old, n ? " " : "", label);
        if (i > 1) snprintf(made->name + l, sizeof made->name - (size_t)l, " (%d)", i);
        if (!strcmp(made->name, old)) { rc = 0; break; }
        snprintf(to, sizeof to, "%s/%s" EXT, dir, made->name);
        /* the card doesn't tell "rehearsal" from "Rehearsal": that is the same file */
        if (strcasecmp(made->name, old) && access(to, F_OK) == 0) continue;
        rc = rename(from, to);
        break;
    }
    rf_playlists_lock(false);
    playlist_touched();
    return rc;
}

/* A song's lines, as a tape has them */
static bool put_song(FILE *f, const char *dir, uint32_t id)
{
    char at[LIB_PATH_MAX];
    const char *slash = strrchr(dir, '/');
    size_t up = slash ? (size_t)(slash - dir) : 0;             /* playlists sit beside the library folder */
    bool ok = true;
    lib_track_t *t = malloc(sizeof *t);
    /* a served one also while its server isn't connected; how long it is nobody knows then */
    char track[64];
    if (library_lent(id)) ok = !library_track(id, track) || !t || !library_get(id, t) || fprintf(f, "#EXTINF:%u,%s - %s\n" PLAYLIST_SONG "%s\n", (unsigned)(t->duration_ms / 1000), t->artist, t->title, track) > 0;
    else if (library_served(id)) ok = fprintf(f, "#EXTINF:%d,%s - %s\n%s#%08lx\n", t && library_get(id, t) ? (int)(t->duration_ms / 1000) : -1, library_text(id, LIB_ARTIST),
                                             library_title(id, LIB_ROOM), library_path(id, at), (unsigned long)library_served_by(id)) > 0;
    else if (t && library_get(id, t)) {
        bool rel = !strncmp(t->path, dir, up) && t->path[up] == '/';
        ok = fprintf(f, "#EXTINF:%u,%s - %s\n%s%s\n", (unsigned)(t->duration_ms / 1000), t->artist, t->title,
                     rel ? ".." : "", rel ? t->path + up : t->path) > 0;
    }
    free(t);
    return ok;
}

int playlist_add(const char *dir, const char *name, uint32_t id)
{
    char path[300];
    snprintf(path, sizeof path, "%s/%s" EXT, dir, name);
    rf_playlists_lock(true);
    FILE *f = access(path, F_OK) == 0 ? fopen(path, "r+b") : NULL;
    bool ok = f != NULL;
    if (ok && fseek(f, 0, SEEK_END) == 0 && ftell(f) > 0) {             /* its last line may have no end */
        ok = fseek(f, -1, SEEK_END) == 0;
        const int last = ok ? fgetc(f) : '\n';
        ok = ok && fseek(f, 0, SEEK_END) == 0 && (last == '\n' || fputc('\n', f) != EOF);
    }
    ok = ok && put_song(f, dir, id);
    if (f && (fflush(f) != 0 || fsync(fileno(f)) != 0)) ok = false;
    if (f && fclose(f) != 0) ok = false;
    rf_playlists_lock(false);
    playlist_touched();
    return ok ? 0 : -1;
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
    bool ok = fputs("#EXTM3U\n", f) >= 0;
    for (uint32_t i = 0; ok && i < n; i++) ok = put_song(f, dir, ids[i]);
    if (fflush(f) != 0 || fsync(fileno(f)) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    if (!ok) remove(path);
    playlist_touched();
    return ok ? 0 : -1;
}
