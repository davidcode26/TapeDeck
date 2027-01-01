#include "lib/extras.h"
#include "app/psram.h"
#include "lib/artwork.h"
#include "lib/cover.h"
#include "lib/device.h"
#include "lib/jpeg_write.h"
#include "lib/library.h"
#include "lib/lyrics.h"
#include "musicweb/lyrics_find.h"
#include "rec/rec_files.h"
#include "audiofiles/media_read.h"
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PATH    LIB_BESIDE
#define LINE    1200
#define SMALL   (40 * 1024)                  /* a cover up to this goes as it is */
#define QUALITY 85
#define LATER   20                           /* lines without anything to ask for, then a sign of life */

static char s_root[128];
static _Atomic uint32_t s_own;

static bool known(char p[PATH], const char *track, const char *ext, bool make)
{
    song_id_t id;
    if (!s_root[0] || !song_id_read(&id, track)) return false;           /* it comes from others: nothing but an ID becomes a name */
    char t[SONG_ID_TEXT];
    song_id_text(&id, t);
    if (make) {
        snprintf(p, PATH, "%s/Known", s_root); mkdir(p, 0775);
        snprintf(p, PATH, "%s/Known/%.2s", s_root, t); mkdir(p, 0775);   /* 256 folders: FAT goes through one from the beginning */
    }
    snprintf(p, PATH, "%s/Known/%.2s/%s%s", s_root, t, t, ext);
    return true;
}
/* the best file here of this song; what a server or another deck has isn't here */
static uint32_t here(const char *track) { const uint32_t id = library_find_track(track); return id != LIB_NONE && library_served(id) ? LIB_NONE : id; }
static bool there(const char *p) { struct stat st; return stat(p, &st) == 0; }
static uint8_t *whole(const char *p, size_t most, size_t *len)           /* a 0 after it */
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    rewind(f);
    uint8_t *b = n > 0 && (size_t)n <= most ? malloc((size_t)n + 1) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    if (b) { b[n] = 0; *len = (size_t)n; }
    return b;
}

/* ---- a song that came later than its cover or lyrics finds them there (lib/cover, lib/lyrics) ---- */
static uint8_t *beyond(const char *song, bool words, size_t *len)
{
    char p[PATH], track[SONG_ID_TEXT] = "", file[FILE_ID_TEXT];
    library_ids(song, track, file);
    return known(p, track, words ? ".lrc" : ".jpg", false) ? whole(p, words ? LYRICS_MOST : 1024 * 1024, len) : NULL;
}
static uint8_t *cover_beyond(const char *song, size_t *len) { return beyond(song, false, len); }
/* Times fit only a file that is as long: the length is written in it */
static bool fits(const char *text, uint32_t ms)
{
    unsigned m, s;
    const char *l = strstr(text, "[length:");
    if (!lyrics_stamped(text) || !l || sscanf(l + 8, "%u:%u", &m, &s) != 2) return true;
    const uint32_t is = (m * 60 + s) * 1000;
    return is <= ms + 1000 && ms <= is + 2000;                           /* hundredths are left out here */
}
static char *words_beyond(const char *song)
{
    size_t n;
    char *t = (char *)beyond(song, true, &n);
    lib_track_t *k = t ? malloc(sizeof *k) : NULL;
    const bool ok = k && library_get(library_find(song), k) && fits(t, k->duration_ms);
    free(k);
    if (ok) return t;
    free(t);
    return NULL;
}

/* Until December 2026 a folder's picture went for every album in it, and so to the other devices. Once: the covers that came from them go, and
 * everything is looked through anew. Those found online here stay: they are in this device's extras.tsv.
 * A second time in January 2027: some had been put beside songs, outside Known, and went on from there */
static bool found_here(const char *list, const char *track)
{
    const size_t n = strlen(track);
    for (const char *l = list; l && *l; l = strchr(l, '\n'), l = l ? l + 1 : NULL) if (!strncmp(l, track, n) && !strncmp(l + n, "\tcover", 6)) return true;
    return false;
}
static void renew(void)
{
    char p[PATH], dir[240], mark[PATH];
    snprintf(p, sizeof p, "%s/Known", s_root);
    snprintf(mark, sizeof mark, "%s/Known/.renewed2", s_root);
    if (!s_root[0] || there(mark)) return;
    mkdir(p, 0775);                          /* a new device has nothing to renew, and says so */
    DIR *d = opendir(p);
    if (!d) return;
    size_t n;
    char *list = NULL;
    if (device_dir(s_root, dir, sizeof dir)) { snprintf(p, sizeof p, "%s/extras.tsv", dir); list = (char *)whole(p, 64 * 1024 * 1024, &n); }
    for (struct dirent *e; (e = readdir(d));) {
        const size_t l = strlen(e->d_name);
        if (l > 200) continue;
        snprintf(p, sizeof p, "%s/Known/%.200s", s_root, e->d_name);
        if (l > 3 && !strcmp(e->d_name + l - 3, ".at")) { remove(p); continue; }
        DIR *in = l == 2 && e->d_name[0] != '.' ? opendir(p) : NULL;
        for (struct dirent *f; in && (f = readdir(in));) {
            char track[SONG_ID_TEXT];
            song_id_t id;
            const char *dot = strrchr(f->d_name, '.');
            if (!dot || strcmp(dot, ".jpg") || dot - f->d_name >= (long)sizeof track) continue;
            snprintf(track, sizeof track, "%.*s", (int)(dot - f->d_name), f->d_name);
            if (!song_id_read(&id, track) || found_here(list, track)) continue;
            snprintf(p, sizeof p, "%s/Known/%.2s/%s.jpg", s_root, e->d_name, track);
            remove(p);
        }
        if (in) closedir(in);
    }
    closedir(d);
    free(list);
    FILE *f = fopen(mark, "wb");
    if (f) fclose(f);
}

void extras_init(const char *root)
{
    snprintf(s_root, sizeof s_root, "%s", root);
    renew();
    cover_elsewhere(cover_beyond);
    lyrics_elsewhere(words_beyond);
}

/* ---- for another device ---- */
static uint8_t *small_cover(uint8_t *img, size_t *len)                   /* takes img */
{
    artwork_t *a = artwork_make(img, *len);                              /* what no deck can show isn't worth sending */
    if (a && *len <= SMALL) { artwork_free(a); return img; }
    uint8_t *out = a ? jpeg_write(a->px, a->w, a->h, QUALITY, len) : NULL;
    artwork_free(a);
    free(img);
    return out;
}
/* the length goes along with times that no file here is there to check */
static uint8_t *with_length(char *text, uint32_t ms)
{
    if (strstr(text, "[length:")) return (uint8_t *)text;
    const size_t n = strlen(text) + 40;
    char *t = malloc(n);
    if (t) snprintf(t, n, "[length:%u:%02u.%02u]\n%s", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60), (unsigned)(ms / 10 % 100), text);
    free(text);
    return (uint8_t *)t;
}

uint8_t *extras_give(const extras_want_t *w, size_t *len)
{
    char p[PATH];
    uint8_t *b = NULL;
    uint32_t *ids = NULL;
    lib_track_t *t = malloc(sizeof *t);
    const uint32_t best = t ? here(w->track) : LIB_NONE, n = best == LIB_NONE ? 0 : library_files(best, &ids);
    for (uint32_t i = 0; i < (n ? n : best != LIB_NONE) && !b; i++) {
        if (!library_get(n ? ids[i] : best, t) || t->served) continue;
        if (!w->words) { uint8_t *img; if (cover_load(t, &img, len)) b = small_cover(img, len); continue; }
        char *text = lyrics_text(t->path);
        if (!text) continue;
        const bool timed = lyrics_stamped(text), good = !w->ms || (t->duration_ms <= w->ms + 1000 && w->ms <= t->duration_ms + 1000);
        if (timed ? good : !w->timed) b = timed && !w->ms ? with_length(text, t->duration_ms) : (uint8_t *)text;
        else free(text);
    }
    free(ids);
    free(t);
    if (b && w->words) *len = strlen((char *)b);
    if (!b && known(p, w->track, w->words ? ".lrc" : ".jpg", false)) b = whole(p, w->words ? LYRICS_MOST : 1024 * 1024, len);
    if (b && w->words && ((w->ms && !fits((char *)b, w->ms)) || (w->timed && !lyrics_stamped((char *)b)))) *len = 0;
    if (b && *len == 0) { free(b); b = NULL; }
    return b;
}

/* ---- from another device ---- */
static struct {
    char     peer[40], *line;
    uint32_t at[2], from[2];                 /* so far through songs.tsv and extras.tsv; from: where the line at hand begins */
    uint32_t edition, looked, saved[3];      /* saved: what its file says: edition and at */
    bool     is_saved;
    int      in;
    FILE    *f;
    bool     on, words_too;
    extras_want_t w;
} s;
#define SAMES 4
static struct { uint64_t sum; char path[PATH]; } s_same[SAMES] IN_PSRAM;
static int s_nsame;

static void at_name(char p[PATH]) { snprintf(p, PATH, "%s/Known/.%s.at", s_root, s.peer); }
static uint32_t edition(void)
{
    char p[PATH], b[16] = "";
    snprintf(p, sizeof p, "%s/Sync/%s/edition.txt", s_root, s.peer);
    FILE *f = fopen(p, "rb");
    if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
    return (uint32_t)strtoul(b, NULL, 10);
}
static bool begin(const char *peer)
{
    char p[PATH];
    unsigned e = 0, a = 0, b = 0;
    snprintf(s.peer, sizeof s.peer, "%s", peer);
    snprintf(p, sizeof p, "%s/Known", s_root);
    mkdir(p, 0775);
    if (!s_root[0] || !(s.line = malloc(LINE))) return false;
    s.edition = edition();
    at_name(p);
    FILE *f = fopen(p, "rb");
    s.is_saved = f && fscanf(f, "%u %u %u", &e, &a, &b) == 3;
    if (f) fclose(f);
    s.saved[0] = e; s.saved[1] = a; s.saved[2] = b;
    if (!s.is_saved || e != s.edition) a = b = 0;
    s.at[0] = s.from[0] = a;
    s.at[1] = s.from[1] = b;
    s.in = -1;
    s.looked = 0;
    s.words_too = false;
    return s.on = true;
}
void extras_stop(bool all)
{
    char p[PATH], tmp[PATH + 4];
    if (!s.on) return;
    if (s.f) fclose(s.f);
    s.f = NULL;
    free(s.line);
    s.on = false;
    s_nsame = 0;
    const uint32_t *to = all && !s.words_too ? s.at : s.from;
    if (s.is_saved && s.saved[0] == s.edition && s.saved[1] == to[0] && s.saved[2] == to[1]) return;     /* nothing new */
    at_name(p);
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    bool ok = fprintf(f, "%u %u %u\n", (unsigned)s.edition, (unsigned)to[0], (unsigned)to[1]) > 0;
    ok = fclose(f) == 0 && ok;
    remove(p);                               /* lost by a power cut here: it goes through all of it again, and lacks little */
    if (ok) rename(tmp, p);
}

/* what this song lacks here */
static void lacks(const char *track, uint32_t *ms, bool *cover, bool *words, bool *timed)
{
    char p[PATH];
    lib_track_t *t = malloc(sizeof *t);
    const uint32_t id = here(track);
    *cover = *words = *timed = false;
    *ms = 0;
    if (t && id == LIB_NONE) {
        if (!known(p, track, ".jpg", false)) { free(t); return; }
        *cover = !there(p);
        known(p, track, ".lrc", false);
        *words = !there(p);
    } else if (t && library_get(id, t) && t->path[0] && !t->served) {
        uint8_t *img = NULL;
        size_t n;
        *cover = !t->has_art && !cover_load(t, &img, &n);
        free(img);
        lyrics_t l;
        const bool have = lyrics_load(t->path, &l);
        *timed = have;
        *words = !(have && l.timed) && !lyrics_beside(t->path);
        *ms = t->duration_ms;
        if (have) lyrics_free(&l);
    }
    free(t);
}

int extras_next(const char *peer, extras_want_t *w)
{
    static const char *const name[2] = { "songs.tsv", "extras.tsv" };
    if (s.on && strcmp(peer, s.peer)) extras_stop(false);
    if (!s.on && !begin(peer)) return 0;
    if (s.words_too) { s.words_too = false; s.w.words = true; *w = s.w; return 1; }
    for (int seen = 0;;) {
        if (!s.f) {
            if (++s.in > 1) { s.in = 1; memcpy(s.from, s.at, sizeof s.from); return 0; }
            char p[PATH];
            snprintf(p, sizeof p, "%s/Sync/%s/%s", s_root, s.peer, name[s.in]);
            struct stat st;
            if (!stat(p, &st) && (uint32_t)st.st_size < s.at[s.in]) s.at[s.in] = s.from[s.in] = 0;
            s.f = fopen(p, "rb");
            if (s.f && fseek(s.f, (long)s.at[s.in], SEEK_SET)) { fclose(s.f); s.f = NULL; }
            if (!s.f) continue;
        }
        s.from[s.in] = s.at[s.in];
        const size_t n = fgets(s.line, LINE, s.f) ? strlen(s.line) : 0;
        if (!n || (s.line[n - 1] != '\n' && n < LINE - 1)) { fclose(s.f); s.f = NULL; continue; }      /* the end; half a line: the rest comes */
        s.at[s.in] += (uint32_t)n;
        char *f[2], *q = s.line;
        const bool first = s.in == 0;
        if (first) { q = strchr(q, '\t'); if (q) q++; }                  /* the file's ID, then the track's */
        f[0] = q;
        f[1] = q ? strpbrk(q, "\t\n") : NULL;
        if (!f[1]) continue;
        *f[1]++ = 0;
        song_id_t id;
        if (!song_id_read(&id, f[0])) continue;
        bool cover, words, timed;
        lacks(f[0], &s.w.ms, &cover, &words, &timed);
        if (!first) { if (!strncmp(f[1], "words", 5)) cover = false; else words = false; }
        if (cover || words) {
            snprintf(s.w.track, sizeof s.w.track, "%s", f[0]);
            s.w.words = !cover;
            s.w.timed = timed;
            s.words_too = cover && words;
            *w = s.w;
            return 1;
        }
        if (++seen == LATER) return -1;
    }
}

uint64_t extras_sum(const uint8_t *b, size_t n, uint64_t sum) { if (!sum) sum = 14695981039346656037u; for (size_t i = 0; i < n; i++) sum = (sum ^ b[i]) * 1099511628211u; return sum; }

static void part_name(char p[PATH]) { snprintf(p, PATH, "%s/Known/.part", s_root); }
FILE *extras_part(void) { char p[PATH]; part_name(p); return fopen(p, "wb"); }

/* where it belongs. false: nowhere, or there is one by now */
static bool place(const extras_want_t *w, char to[PATH])
{
    lib_track_t *t = malloc(sizeof *t);
    const uint32_t id = here(w->track);
    bool ok = t != NULL, artists = false;
    if (ok && id == LIB_NONE) ok = known(to, w->track, w->words ? ".lrc" : ".jpg", true);
    else if (ok) {
        ok = library_get(id, t) && t->path[0] && !t->served;
        char *slash = ok ? strrchr(t->path, '/') : NULL;
        /* as when it is found online: a whole album's, or for a song among others its own */
        if (ok && !w->words && slash && t->from != FROM_RADIO && library_own_folder(id, &artists) && !artists) snprintf(to, PATH, "%.*s/cover.jpg", (int)(slash - t->path), t->path);
        else ok = ok && lf_path(to, PATH, t->path, w->words ? ".lrc" : ".jpg");
    }
    free(t);
    return ok && !there(to);
}
static bool copy(const char *from, const char *to)
{
    char tmp[PATH + 4], b[1024];
    snprintf(tmp, sizeof tmp, "%s.tmp", to);
    FILE *i = fopen(from, "rb"), *o = i ? fopen(tmp, "wb") : NULL;
    bool ok = o != NULL;
    for (size_t n; ok && (n = fread(b, 1, sizeof b, i)) > 0;) ok = fwrite(b, 1, n, o) == n;
    ok = ok && !ferror(i);
    if (i) fclose(i);
    if (o && fclose(o)) ok = false;
    if (ok && rename(tmp, to) == 0) return true;
    remove(tmp);
    return false;
}
bool extras_same(const extras_want_t *w, uint64_t sum)
{
    char to[PATH];
    if (w->words) return false;
    for (int i = 0; i < SAMES && i < s_nsame; i++) if (s_same[i].sum == sum) { if (place(w, to)) copy(s_same[i].path, to); return true; }
    return false;
}
bool extras_took(const extras_want_t *w, uint64_t sum, bool all)
{
    char p[PATH], to[PATH];
    part_name(p);
    size_t n;
    uint8_t *b = all ? whole(p, 1024 * 1024, &n) : NULL;                 /* read back: what is on the card counts */
    bool ok = b && extras_sum(b, n, 0) == sum;
    if (ok && !w->words) { artwork_t *a = artwork_make(b, n); ok = a != NULL; artwork_free(a); }
    if (ok && w->words) ok = !memchr(b, 0, n);
    free(b);
    ok = ok && place(w, to) && (rename(p, to) == 0 || copy(p, to));
    remove(p);
    if (ok && !w->words) { const int i = s_nsame++ % SAMES; s_same[i].sum = sum; memcpy(s_same[i].path, to, sizeof to); }
    return ok;
}

/* ---- found online here ---- */
uint32_t extras_own(void) { return s_own; }
bool extras_place(uint32_t id, bool words, char to[PATH])
{
    char track[SONG_ID_TEXT];
    return library_track(id, track) && known(to, track, words ? ".lrc" : ".jpg", true);
}
bool extras_keep_words(uint32_t id, const char *text)
{
    char to[PATH], tmp[PATH + 4];
    lib_track_t *t = malloc(sizeof *t);
    char *mine = t && library_get(id, t) && extras_place(id, true, to) ? strdup(text) : NULL;
    if (mine) mine = (char *)with_length(mine, t->duration_ms);
    free(t);
    if (!mine) return false;
    snprintf(tmp, sizeof tmp, "%s.tmp", to);
    bool ok = rf_write_file(tmp, mine, strlen(mine)) == 0;
    free(mine);
    if (ok) { remove(to); ok = rename(tmp, to) == 0; }
    if (!ok) remove(tmp);
    return ok;
}
void extras_found(uint32_t id, bool words)
{
    char dir[240], p[PATH], track[SONG_ID_TEXT] = "", file[FILE_ID_TEXT];
    char *mine = malloc(LIB_PATH_MAX), *path = malloc(LIB_PATH_MAX);
    if (s_root[0] && mine && path && device_dir(s_root, dir, sizeof dir) && *library_path(id, mine)) {
        snprintf(p, sizeof p, "%s/extras.tsv", dir);
        FILE *f = fopen(p, "ab");
        bool artists;
        /* an album's cover is for all of its songs */
        const char *slash = strrchr(mine, '/');
        const bool album = !words && library_own_folder(id, &artists) && !artists;
        uint64_t of;
        uint32_t ms;
        for (uint32_t k = album ? library_next_file(0, &of, &ms) : id; f && k != LIB_NONE; k = album ? library_next_file(k + 1, &of, &ms) : LIB_NONE) {
            if (k != id && (strcmp(library_text(k, LIB_FOLDER), library_text(id, LIB_FOLDER)) || strncmp(library_path(k, path), mine, (size_t)(slash - mine) + 1))) continue;
            library_ids(k == id ? mine : path, track, file);
            if (track[0]) fprintf(f, "%s\t%s\n", track, words ? "words" : "cover");
        }
        if (f) fclose(f);
        s_own++;
    }
    free(mine);
    free(path);
}
