#include "server/own.h"
#include "board/board.h"
#include "audiofiles/bigfile.h"
#include "lib/cover.h"
#include "lib/library.h"
#include "lib/lyrics.h"
#include "lib/playlist.h"
#include "lib/slicebook.h"
#include "songid/song_id.h"
#include "audiofiles/media_read.h"
#include "rec/recorder.h"
#include "server/decks.h"
#include "server/subsonic.h"
#include "esp_timer.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define HEAD   3072                          /* a request, all of it */
#define OUT    4096
#define PIECE  (32 * 1024)
#define PARAMS (OWN_SLICES + 8)
#define MOST   500                           /* in one answer, as the others do it */

typedef struct {
    const own_io_t *io;
    const char *name;
    bool   body;                             /* HEAD: only what it would say */
    char  *key[PARAMS], *val[PARAMS];
    int    params;
    bool   ranged;
    uint64_t from, to;                       /* UINT64_MAX: to the end */
    bool   ok;                               /* it is still there */
    size_t n;
    char   head[HEAD], out[OUT];
} ask_t;

/* ---- what goes out ---- */
static void flush(ask_t *a)
{
    if (a->n && a->ok) a->ok = a->io->write(a->io->arg, a->out, a->n);
    a->n = 0;
}
static void put(ask_t *a, const char *s, size_t n)
{
    while (n && a->ok) {
        const size_t k = n < OUT - a->n ? n : OUT - a->n;
        memcpy(a->out + a->n, s, k);
        a->n += k; s += k; n -= k;
        if (a->n == OUT) flush(a);
    }
}
static void say(ask_t *a, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(ask_t *a, const char *fmt, ...)
{
    char b[400];
    va_list v;
    va_start(v, fmt);
    const int n = vsnprintf(b, sizeof b, fmt, v);
    va_end(v);
    put(a, b, n < 0 ? 0 : (size_t)n < sizeof b ? (size_t)n : sizeof b - 1);
}
/* name="text", as XML wants it. Bytes that no text has become spaces */
static void attr(ask_t *a, const char *name, const char *text)
{
    say(a, " %s=\"", name);
    for (const char *s = text; *s; s++) {
        const char *e = *s == '&' ? "&amp;" : *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '"' ? "&quot;" : (uint8_t)*s < ' ' ? " " : NULL;
        put(a, e ? e : s, e ? strlen(e) : 1);
    }
    put(a, "\"", 1);
}
static void begin(ask_t *a, const char *status)
{
    say(a, "HTTP/1.1 200 OK\r\nContent-Type: text/xml; charset=utf-8\r\nConnection: close\r\n\r\n<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           "<subsonic-response xmlns=\"http://subsonic.org/restapi\" status=\"%s\" version=\"1.16.1\" type=\"tapedeck\" openSubsonic=\"true\"", status);
    attr(a, "serverVersion", a->name);
    put(a, ">", 1);
}
static void end(ask_t *a) { say(a, "</subsonic-response>\n"); flush(a); }
static void no(ask_t *a, int code, const char *why)
{
    begin(a, "failed");
    say(a, "<error code=\"%d\" message=\"%s\"/>", code, why);
    end(a);
}
static void refuse(ask_t *a, const char *status) { say(a, "HTTP/1.1 %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", status); flush(a); }

/* ---- what was asked ---- */
static const char *param(const ask_t *a, const char *key)
{
    for (int i = 0; i < a->params; i++) if (!strcmp(a->key[i], key)) return a->val[i];
    return "";
}
static uint32_t number(const ask_t *a, const char *key, uint32_t otherwise, uint32_t most)
{
    const char *v = param(a, key);
    const unsigned long n = *v >= '0' && *v <= '9' ? strtoul(v, NULL, 10) : otherwise;
    return n < most ? (uint32_t)n : most;
}
static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static void decode(char *s)
{
    char *o = s;
    for (; *s; s++) {
        if (*s == '%' && hex(s[1]) >= 0 && hex(s[2]) >= 0) { const char c = (char)(hex(s[1]) * 16 + hex(s[2])); if (c) *o++ = c; s += 2; }
        else *o++ = *s == '+' ? ' ' : *s;
    }
    *o = 0;
}

static bool let_in(const ask_t *a, const char *pass)
{
    const char *t = param(a, "t"), *s = param(a, "s"), *p = param(a, "p");
    if (strcmp(param(a, "u"), OWN_USER) || !*pass) return false;
    if (*t) {
        char both[OWN_PASS + 72], h[33];
        if (strlen(s) > 64) return false;
        snprintf(both, sizeof both, "%s%s", pass, s);
        sub_md5(both, strlen(both), h);
        return !strcasecmp(t, h);
    }
    if (strncmp(p, "enc:", 4)) return !strcmp(p, pass);
    char clear[OWN_PASS] = "";
    size_t n = 0;
    for (p += 4; n < sizeof clear - 1 && hex(p[0]) >= 0 && hex(p[1]) >= 0; p += 2) clear[n++] = (char)(hex(p[0]) * 16 + hex(p[1]));
    return !*p && !strcmp(clear, pass);
}

/* the method, "" if this is no request; its parameters are in a */
static const char *read_request(ask_t *a)
{
    size_t n = 0;
    char *over = NULL;
    while (!over) {
        const int k = n < HEAD - 1 ? a->io->some(a->io->arg, a->head + n, HEAD - 1 - n) : 0;
        if (k <= 0) return "";
        n += (size_t)k;
        a->head[n] = 0;
        if (strlen(a->head) < n) return "";
        over = strstr(a->head, "\r\n\r\n");
    }
    over[2] = 0;
    a->to = UINT64_MAX;
    for (char *l = strstr(a->head, "\r\n") + 2; *l; l = strstr(l, "\r\n") + 2) {
        if (strncasecmp(l, "Range:", 6)) continue;
        const char *r = l + 6 + strspn(l + 6, " \t");
        char *e;
        if (strncasecmp(r, "bytes=", 6) || r[6] < '0' || r[6] > '9') continue;        /* the last so many bytes: not asked for by anybody yet, and all of it is a right answer */
        a->from = strtoull(r + 6, &e, 10);
        if (*e != '-') { a->from = 0; continue; }
        a->ranged = true;
        if (e[1] >= '0' && e[1] <= '9') a->to = strtoull(e + 1, NULL, 10);
    }
    *strstr(a->head, "\r\n") = 0;
    a->body = !strncmp(a->head, "GET ", 4);
    if (!a->body && strncmp(a->head, "HEAD ", 5)) return "";
    char *path = strchr(a->head, ' ') + 1, *rest;
    path[strcspn(path, " ")] = 0;
    if (strncmp(path, "/rest/", 6)) return "";
    path += 6;
    if ((rest = strchr(path, '?'))) *rest++ = 0;
    const size_t len = strlen(path);
    if (len > 5 && !strcmp(path + len - 5, ".view")) path[len - 5] = 0;
    while (rest && *rest && a->params < PARAMS) {
        char *next = strchr(rest, '&'), *v;
        if (next) *next++ = 0;
        if ((v = strchr(rest, '='))) *v++ = 0; else v = rest + strlen(rest);
        decode(rest);
        decode(v);
        a->key[a->params] = rest;
        a->val[a->params++] = v;
        rest = next;
    }
    return path;
}

/* ---- names of things ---- */
static uint64_t hash(uint64_t h, const char *s) { for (; ; s++) { h = (h ^ (uint8_t)*s) * 1099511628211u; if (!*s) return h; } }
#define SEED 14695981039346656037u
static uint64_t album_of(uint32_t id)  { const char *al = library_text(id, LIB_ALBUM); return *al ? hash(hash(SEED, al), library_text(id, LIB_FOLDER)) : 0; }
static uint64_t artist_of(uint32_t id)          /* the same for "Cure" and "The Cure" */
{
    uint64_t h = SEED;
    for (const char *s = library_file_under(library_text(id, LIB_ARTIST)); ; s++) { h = (h ^ (uint8_t)tolower((unsigned char)*s)) * 1099511628211u; if (!*s) return h; }
}
static void key(ask_t *a, const char *name, const char *kind, uint64_t h) { say(a, " %s=\"%s%08lx%08lx\"", name, kind, (unsigned long)(h >> 32), (unsigned long)(h & 0xffffffff)); }
static uint64_t key_of(const char *id, const char *kind) { const size_t n = strlen(kind); return strncmp(id, kind, n) ? 0 : strtoull(id + n, NULL, 16); }

/* A song goes by its ID, and what is given out is the best file of it. A karaoke copy beside its song goes by the ID of its file, or nobody
 * could ask for it. Another Tape Deck can't read such an ID and passes over it: it has the song */
#define ASIDE "ka-"
#define ID_TEXT (SONG_ID_TEXT > sizeof ASIDE - 1 + FILE_ID_TEXT ? SONG_ID_TEXT : sizeof ASIDE - 1 + FILE_ID_TEXT)
static bool id_text(uint32_t id, char out[ID_TEXT])
{
    if (!library_aside(id)) return library_track(id, out);
    char path[LIB_PATH_MAX], track[SONG_ID_TEXT], file[FILE_ID_TEXT];
    library_ids(library_path(id, path), track, file);
    snprintf(out, ID_TEXT, ASIDE "%s", file);
    return *file;
}
static uint32_t song_of(const char *track)
{
    const uint64_t file = key_of(track, ASIDE);
    const uint32_t id = file ? library_of_file(file) : library_find_track(track);
    return id == LIB_NONE || library_served(id) ? LIB_NONE : id;
}
static const struct { const char *end, *type; } k_kind[] = {
    [MF_UNKNOWN] = { "", "application/octet-stream" }, [MF_M4A] = { "m4a", "audio/mp4" }, [MF_OPUS] = { "opus", "audio/ogg" }, [MF_MP3] = { "mp3", "audio/mpeg" }, [MF_WAV] = { "wav", "audio/wav" },
    [MF_FLAC] = { "flac", "audio/flac" }, [MF_SCAPE] = { "scape", "text/plain" }, [MF_ALAC] = { "m4a", "audio/mp4" }, [MF_VORBIS] = { "ogg", "audio/ogg" }, [MF_AIFF] = { "aiff", "audio/aiff" }, [MF_WMA] = { "wma", "audio/x-ms-wma" } };

static void song(ask_t *a, const char *tag, uint32_t id, lib_track_t *t)
{
    char track[ID_TEXT], same[SONG_ID_TEXT], own[FILE_ID_TEXT], path[LIB_PATH_MAX];
    if (!library_get(id, t) || !id_text(id, track)) return;
    library_ids(library_path(id, path), same, own);
    const uint8_t f = t->format < sizeof k_kind / sizeof *k_kind ? t->format : MF_UNKNOWN;
    say(a, "<%s id=\"%s\" isDir=\"false\" type=\"music\" coverArt=\"%s\"", tag, track, track);
    attr(a, "title", t->title);
    attr(a, "artist", t->artist);
    key(a, "artistId", "ar-", artist_of(id));
    if (t->album[0]) { attr(a, "album", t->album); key(a, "albumId", "al-", album_of(id)); key(a, "parent", "al-", album_of(id)); }
    if (t->genre[0]) attr(a, "genre", t->genre);
    if (t->track_no) say(a, " track=\"%u\"", t->track_no >= 100 ? t->track_no % 100u : t->track_no);
    if (t->track_no >= 100) say(a, " discNumber=\"%u\"", t->track_no / 100u);
    say(a, " duration=\"%u\" size=\"%llu\" suffix=\"%s\" contentType=\"%s\" playCount=\"%u\" ms=\"%u\" file=\"%s\"/>", (unsigned)((t->duration_ms + 500) / 1000), (unsigned long long)t->size, k_kind[f].end, k_kind[f].type,
        (unsigned)t->plays, (unsigned)t->duration_ms, own);
}
static void album(ask_t *a, const lib_shelf_t *s, uint32_t i, bool open)
{
    uint32_t n, secs = 0;
    const uint32_t *ids = library_shelf_songs(s, i, &n);
    char track[ID_TEXT] = "";
    lib_track_t *t = malloc(sizeof *t);
    bool one = true;
    for (uint32_t k = 0; t && k < n; k++) { if (library_get(ids[k], t)) secs += t->duration_ms / 1000; one = one && artist_of(ids[k]) == artist_of(ids[0]); }
    free(t);
    id_text(ids[0], track);
    say(a, "<album songCount=\"%u\" duration=\"%u\" coverArt=\"%s\"", (unsigned)n, (unsigned)secs, track);
    key(a, "id", "al-", album_of(ids[0]));
    attr(a, "name", library_text(ids[0], LIB_ALBUM));
    attr(a, "artist", one ? library_text(ids[0], LIB_ARTIST) : "Various Artists");
    if (one) key(a, "artistId", "ar-", artist_of(ids[0]));
    say(a, open ? ">" : "/>");
}

/* the albums of the card's songs, or of one artist's (0: all) */
static bool albums(lib_shelf_t *s, uint64_t artist)
{
    uint32_t *ids, n = library_card_files(&ids), k = 0;
    if (!ids) return false;
    for (uint32_t i = 0; i < n; i++) if (*library_text(ids[i], LIB_ALBUM) && (!artist || artist_of(ids[i]) == artist)) ids[k++] = ids[i];
    const bool ok = library_shelf(LIB_BY_ALBUM, ids, k, s);
    free(ids);
    return ok;
}
static uint32_t find_album(const lib_shelf_t *s, uint64_t h)
{
    for (uint32_t i = 0; h && i < s->ng; i++) {
        uint32_t n;
        const uint32_t *ids = library_shelf_songs(s, i, &n);
        for (uint32_t k = 0; k < n; k++) if (album_of(ids[k]) == h) return i;
    }
    return UINT32_MAX;
}

/* ---- the answers ---- */
static void ping(ask_t *a) { begin(a, "ok"); end(a); }
static void license(ask_t *a) { begin(a, "ok"); say(a, "<license valid=\"true\"/>"); end(a); }
static void folders(ask_t *a) { begin(a, "ok"); say(a, "<musicFolders><musicFolder id=\"1\" name=\"Library\"/></musicFolders>"); end(a); }
static void status(ask_t *a)
{
    unsigned songs;
    const unsigned stamp = own_stamp(&songs);
    begin(a, "ok");
    /* for the other decks. stamp: of the list of songs. slices, wide: how many it has of each kind; then their ages, and whether it makes them of its own songs.
     * prints: an older version asks for those if there are some */
#ifdef TD_NO_PRINTS
    const int makes = 0;
#else
    const int makes = 1;
#endif
    book_t *n = slicebook(SLICES_NARROW), *w = slicebook(SLICES_WIDE);
    say(a, "<scanStatus scanning=\"false\" count=\"%u\" stamp=\"%08x\" prints=\"0\" slices=\"%u\" wide=\"%u\" sliceAge=\"%u\" wideAge=\"%u\" makes=\"%d\" written=\"%d\"/>", songs, stamp,
        n ? (unsigned)book_count(n) : 0, w ? (unsigned)book_count(w) : 0, n ? (unsigned)book_age(n) : 0, w ? (unsigned)book_age(w) : 0, makes, decks_written());
    end(a);
}

static bool has(uint32_t id, const char *words)
{
    return !*words || strcasestr(library_text(id, LIB_ARTIST), words) || strcasestr(library_text(id, LIB_ALBUM), words) || strcasestr(library_title(id, LIB_ROOM), words);
}
static void search(ask_t *a)
{
    const char *q = param(a, "query");
    if (!strcmp(q, "\"\"")) q = "";          /* some ask for everything that way */
    lib_shelf_t by = { 0 };
    uint32_t *ids, n = library_card_files(&ids), songs = number(a, "songCount", 20, MOST), skip = number(a, "songOffset", 0, UINT32_MAX);
    lib_track_t *t = malloc(sizeof *t);
    if (!ids || !t) { free(ids); free(t); no(a, 0, "Not enough memory"); return; }
    begin(a, "ok");
    say(a, "<searchResult3>");
    lib_shelf_t s;
    uint32_t some = number(a, "albumCount", 20, MOST), past = number(a, "albumOffset", 0, UINT32_MAX);
    if (some && albums(&s, 0)) {
        for (uint32_t i = 0, k; some && i < s.ng; i++) {
            const uint32_t first = library_shelf_songs(&s, i, &k)[0];
            if (*q && !strcasestr(library_text(first, LIB_ALBUM), q) && !strcasestr(library_text(first, LIB_ARTIST), q)) continue;
            if (past) { past--; continue; }
            album(a, &s, i, false);
            some--;
        }
        library_shelf_free(&s);
    }
    /* by title, the way they are read from the card */
    if (*q && songs && library_shelf(LIB_BY_SONG, ids, n, &by)) memcpy(ids, by.ids, (n = by.n) * sizeof *ids);
    library_shelf_free(&by);
    library_reading(true);
    for (uint32_t i = 0; i < n && songs && a->ok; i++) {
        if (!has(ids[i], q)) continue;
        if (skip) { skip--; continue; }
        song(a, "song", ids[i], t);
        songs--;
    }
    library_reading(false);
    say(a, "</searchResult3>");
    end(a);
    free(ids);
    free(t);
}

static void album_list(ask_t *a)
{
    lib_shelf_t s;
    const char *type = param(a, "type");
    uint32_t size = number(a, "size", 10, MOST), off = number(a, "offset", 0, UINT32_MAX);
    const bool starred = !strcmp(type, "starred");
    if (!albums(&s, 0)) { no(a, 0, "Not enough memory"); return; }
    begin(a, "ok");
    say(a, "<albumList2>");
    for (uint32_t i = off; !starred && i < s.ng && size-- && a->ok; i++) album(a, &s, i, false);         /* by name, whatever was asked */
    say(a, "</albumList2>");
    end(a);
    library_shelf_free(&s);
}
static void one_album(ask_t *a)
{
    lib_shelf_t s;
    lib_track_t *t = malloc(sizeof *t);
    if (!t || !albums(&s, 0)) { free(t); no(a, 0, "Not enough memory"); return; }
    const uint32_t i = find_album(&s, key_of(param(a, "id"), "al-"));
    if (i == UINT32_MAX) no(a, SUB_E_NOT_THERE, "No such album");
    else {
        uint32_t n;
        const uint32_t *ids = library_shelf_songs(&s, i, &n);
        begin(a, "ok");
        album(a, &s, i, true);
        for (uint32_t k = 0; k < n && a->ok; k++) song(a, "song", ids[k], t);
        say(a, "</album>");
        end(a);
    }
    library_shelf_free(&s);
    free(t);
}

static void artists(ask_t *a)
{
    uint32_t *ids, n = library_card_files(&ids);
    lib_shelf_t s;
    const bool ok = ids && library_shelf(LIB_BY_ARTIST, ids, n, &s);
    free(ids);
    if (!ok) { no(a, 0, "Not enough memory"); return; }
    begin(a, "ok");
    say(a, "<artists ignoredArticles=\"The\">");
    char at = 0;
    for (uint32_t i = 0, k; i < s.ng && a->ok; i++) {
        const uint32_t first = library_shelf_songs(&s, i, &k)[0];
        const char *name = library_text(first, LIB_ARTIST), *sorted = library_file_under(name);
        const char c = isalpha((unsigned char)*sorted) ? (char)toupper((unsigned char)*sorted) : '#';
        if (c != at) { say(a, "%s<index name=\"%c\">", at ? "</index>" : "", c); at = c; }
        say(a, "<artist");
        key(a, "id", "ar-", artist_of(first));
        attr(a, "name", name);
        say(a, "/>");
    }
    say(a, "%s</artists>", at ? "</index>" : "");
    end(a);
    library_shelf_free(&s);
}
static void one_artist(ask_t *a)
{
    const uint64_t h = key_of(param(a, "id"), "ar-");
    lib_shelf_t s;
    if (!h || !albums(&s, h)) { no(a, SUB_E_NOT_THERE, "No such artist"); return; }
    if (!s.ng) no(a, SUB_E_NOT_THERE, "No such artist, or no albums");
    else {
        uint32_t n;
        begin(a, "ok");
        say(a, "<artist albumCount=\"%u\"", (unsigned)s.ng);
        key(a, "id", "ar-", h);
        attr(a, "name", library_text(library_shelf_songs(&s, 0, &n)[0], LIB_ARTIST));
        say(a, ">");
        for (uint32_t i = 0; i < s.ng && a->ok; i++) album(a, &s, i, false);
        say(a, "</artist>");
        end(a);
    }
    library_shelf_free(&s);
}
static void one_song(ask_t *a)
{
    const uint32_t id = song_of(param(a, "id"));
    lib_track_t *t = malloc(sizeof *t);
    if (id == LIB_NONE || !t) no(a, SUB_E_NOT_THERE, "No such song");
    else { begin(a, "ok"); song(a, "song", id, t); end(a); }
    free(t);
}

static void tapes(ask_t *a)                  /* getPlaylists, or with an id getPlaylist */
{
    const uint64_t want = key_of(param(a, "id"), "pl-");
    const bool one = *param(a, "id");
    playlist_t *l = NULL;
    lib_track_t *t = malloc(sizeof *t);
    const uint32_t n = t ? playlist_list(TD_TAPE_DIR, &l) : 0;
    bool any = false;
    if (!one) { begin(a, "ok"); say(a, "<playlists>"); }
    for (uint32_t i = 0; i < n && a->ok; i++) {
        const uint64_t h = hash(SEED, l[i].name);
        uint32_t *ids, m, k = 0;
        if (one && h != want) continue;
        m = playlist_load(TD_TAPE_DIR, l[i].name, &ids);
        for (uint32_t c = 0; c < m; c++) if (!library_served(ids[c])) ids[k++] = ids[c];
        if (one) begin(a, "ok");
        any = true;
        say(a, "<playlist songCount=\"%u\" owner=\"" OWN_USER "\" public=\"true\"", (unsigned)k);
        key(a, "id", "pl-", h);
        attr(a, "name", l[i].name);
        say(a, one ? ">" : "/>");
        for (uint32_t c = 0; one && c < k && a->ok; c++) song(a, "entry", ids[c], t);
        free(ids);
        if (one) { say(a, "</playlist>"); break; }
    }
    if (one && !any) no(a, SUB_E_NOT_THERE, "No such tape");
    else { if (!one) say(a, "</playlists>"); end(a); }
    free(l);
    free(t);
}

static void cover(ask_t *a)
{
    const char *want = param(a, "id");
    uint32_t id = song_of(want), n;
    lib_shelf_t s;
    if (id == LIB_NONE && key_of(want, "al-") && albums(&s, 0)) {
        const uint32_t i = find_album(&s, key_of(want, "al-"));
        if (i != UINT32_MAX) id = library_shelf_songs(&s, i, &n)[0];
        library_shelf_free(&s);
    }
    lib_track_t *t = malloc(sizeof *t);
    uint8_t *img = NULL;
    size_t len = 0;
    if (t && id != LIB_NONE && library_get(id, t) && cover_load(t, &img, &len)) {
        say(a, "HTTP/1.1 200 OK\r\nContent-Type: image/%s\r\nContent-Length: %lu\r\nConnection: close\r\n\r\n", len > 1 && img[0] == 0xFF ? "jpeg" : "png", (unsigned long)len);
        if (a->body) put(a, (const char *)img, len);
        flush(a);
    } else no(a, SUB_E_NOT_THERE, "No cover");
    free(img);
    free(t);
}

#define LONG_MS (20 * 60000u)                /* a soundscape is days long */
static _Atomic uint32_t s_gave = LIB_NONE;   /* the last song somebody got; its length; until when that lasts (us) */
static _Atomic uint32_t s_gave_ms;
static _Atomic int64_t s_gave_until;
static void gave(uint32_t id, uint32_t ms)
{
    if (ms > LONG_MS) ms = LONG_MS;
    const bool same = s_gave == id;          /* players that ask for one song in pieces */
    const uint32_t before = same ? 0 : s_gave_ms;
    const int64_t now = esp_timer_get_time();
    if (same && s_gave_until > now) return;
    s_gave_until = now + ((s_gave_until > now ? before : 0) + (int64_t)ms + 10000) * 1000;
    s_gave = id;
    s_gave_ms = ms;
}
bool own_lending(void) { return esp_timer_get_time() < s_gave_until; }

static void file(ask_t *a)
{
    const uint32_t id = song_of(param(a, "id"));
    lib_track_t *t = malloc(sizeof *t);
    uint8_t *b = malloc(PIECE);
    bf_t *f = t && b && id != LIB_NONE && library_get(id, t) && t->path[0] ? bf_open(t->path, BF_READ) : NULL;
    if (!f) { refuse(a, "404 Not Found"); free(b); free(t); return; }
    const uint64_t size = bf_size(f);
    if (a->ranged && a->from >= size) refuse(a, "416 Range Not Satisfiable");
    else {
        const uint64_t last = a->to < size ? a->to : size - 1;
        uint64_t left = a->ranged ? last >= a->from ? last + 1 - a->from : 0 : size;
        say(a, "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %llu\r\nAccept-Ranges: bytes\r\nConnection: close\r\n", a->ranged ? "206 Partial Content" : "200 OK",
            k_kind[t->format < sizeof k_kind / sizeof *k_kind ? t->format : MF_UNKNOWN].type, (unsigned long long)left);
        if (a->ranged) say(a, "Content-Range: bytes %llu-%llu/%llu\r\n", (unsigned long long)a->from, (unsigned long long)last, (unsigned long long)size);
        say(a, "\r\n");
        flush(a);
        if (a->ranged && bf_seek(f, a->from)) left = 0;
        if (a->body && left) gave(id, t->duration_ms);
        while (a->body && left && a->ok) {
            a->io->calm(a->io->arg);
            const size_t want = left < PIECE ? (size_t)left : PIECE, k = bf_read(f, b, want);
            if (k != want) a->ok = false;                    /* the card is gone: it breaks off, and whoever asked sees that it isn't whole */
            else a->ok = a->io->write(a->io->arg, b, k);
            left -= k;
        }
    }
    bf_close(f);
    free(b);
    free(t);
}

static const size_t k_block[SLICES_KINDS] = { SLICE_NARROW, SLICE_WIDE };
static void slices(ask_t *a)
{
    uint32_t at[OWN_SLICES];
    int n = 0;
    size_t all = sizeof OWN_MAGIC - 1;
    book_song_t p;
    const slices_kind_t kind = number(a, "w", 0, 1) ? SLICES_WIDE : SLICES_NARROW;
    const size_t block = k_block[kind];
    book_t *book = slicebook(kind);
    uint8_t *b = book ? malloc(SLICES_LONGEST * block) : NULL;
    for (int i = 0; b && i < a->params && n < OWN_SLICES; i++) {
        const uint64_t file = strcmp(a->key[i], "f") ? 0 : strtoull(a->val[i], NULL, 16);
        const uint32_t id = file ? library_of_file(file) : LIB_NONE;
        lib_track_t *t = id == LIB_NONE || (library_served(id) && !library_lent(id)) ? NULL : malloc(sizeof *t);
        if (t && library_get(id, t) && (at[n] = book_find(book, file, t->duration_ms)) != BOOK_NONE && book_get(book, at[n], &p) && p.n) { all += sizeof(own_slices_t) + p.n * block; n++; }
        free(t);
    }
    if (!b) { refuse(a, "503 Service Unavailable"); return; }
    say(a, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %lu\r\nConnection: close\r\n\r\n%s", (unsigned long)all, OWN_MAGIC);
    for (int i = 0; i < n && a->ok; i++) {
        a->io->calm(a->io->arg);
        if (!book_get(book, at[i], &p) || book_read(book, at[i], 0, p.n, b, true) != p.n) { a->ok = false; break; }     /* it breaks off: the length no longer fits */
        const own_slices_t h = { p.file, p.ms, (uint16_t)p.n, 0 };
        put(a, (const char *)&h, sizeof h);
        put(a, (const char *)b, p.n * block);
    }
    flush(a);
    free(b);
}
#define LOOKED 256
typedef struct { uint64_t file; uint32_t ms; } look_t;
typedef struct { look_t p[LOOKED]; uint64_t file[LOOKED]; uint32_t id[LOOKED]; } looked_t;
static int by_file(const void *a, const void *b) { const uint64_t x = ((const look_t *)a)->file, y = ((const look_t *)b)->file; return x < y ? -1 : x > y; }
static void sliced(ask_t *a)
{
    own_row_t *r = malloc(OWN_ROWS * sizeof *r);
    looked_t *l = malloc(sizeof *l);
    if (!r || !l) { free(r); free(l); refuse(a, "503 Service Unavailable"); return; }
    uint32_t i = number(a, "from", 0, UINT32_MAX);
    book_t *book = slicebook(number(a, "w", 0, 1) ? SLICES_WIDE : SLICES_NARROW);
    const uint32_t all = book ? book_count(book) : 0;
    own_list_t h = { .age = book ? book_age(book) : 0 };
    book_song_t p;
    /* looked up many at a time: one by one each goes through all the songs that other decks have, and whoever searches waited for that */
    while (i < all && h.rows < OWN_ROWS) {
        uint32_t n = 0;
        a->io->calm(a->io->arg);
        for (; i < all && n < LOOKED && h.rows + n < OWN_ROWS; i++) if (book_get(book, i, &p) && p.n) l->p[n++] = (look_t){ p.file, p.ms };
        qsort(l->p, n, sizeof *l->p, by_file);         /* library_of_files wants them so */
        for (uint32_t k = 0; k < n; k++) l->file[k] = l->p[k].file;
        library_of_files(l->file, n, l->id);
        for (uint32_t k = 0; k < n; k++) {
            const uint64_t song = l->id[k] == LIB_NONE ? 0 : library_song_key(l->id[k]);
            if (song) r[h.rows++] = (own_row_t){ l->file[k], song, l->p[k].ms, 0 };
        }
    }
    free(l);
    h.next = i < all ? i : 0;
    say(a, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %lu\r\nConnection: close\r\n\r\n%s", (unsigned long)(sizeof OWN_LIST - 1 + sizeof h + h.rows * sizeof *r), OWN_LIST);
    put(a, (const char *)&h, sizeof h);
    put(a, (const char *)r, h.rows * sizeof *r);
    flush(a);
    free(r);
}
/* which songs have lyrics: the library doesn't know, so each file is looked at */
static void lyrics(ask_t *a)
{
    char out[sizeof OWN_WORDS + OWN_LYRICS * 20] = OWN_WORDS, path[LIB_PATH_MAX];
    size_t k = strlen(out);
    int n = 0;
    for (int i = 0; i < a->params && n < OWN_LYRICS; i++) {
        const uint64_t file = strcmp(a->key[i], "f") ? 0 : strtoull(a->val[i], NULL, 16);
        const uint32_t id = file ? library_of_file(file) : LIB_NONE;
        if (id == LIB_NONE || library_served(id) || !*library_path(id, path)) continue;
        a->io->calm(a->io->arg);
        char *text = lyrics_text(path);
        k += (size_t)snprintf(out + k, sizeof out - k, "%08lx%08lx %d\n", (unsigned long)(file >> 32), (unsigned long)(file & 0xffffffff), !text || !*text ? 0 : lyrics_stamped(text) ? 2 : 1);
        free(text);
        n++;
    }
    say(a, "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: %lu\r\nConnection: close\r\n\r\n", (unsigned long)k);
    put(a, out, k);
    flush(a);
}

/* Each of the others asks for it every few seconds, and it goes over all songs: worked out again only when the library is another one */
unsigned own_stamp(unsigned *songs)
{
    static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;
    static uint64_t of;
    static unsigned stamp, count;
    static bool is;
    pthread_mutex_lock(&one);
    const uint64_t mark = library_mark();                    /* first: what changes from here on makes another one */
    if (is && mark == of) {
        const unsigned s = stamp;
        if (songs) *songs = count;
        pthread_mutex_unlock(&one);
        return s;
    }
    uint32_t *ids, n = library_card_files(&ids), h = 2166136261u;
    library_reading(true);
    lib_track_t *t = malloc(sizeof *t);
    for (uint32_t i = 0; ids && t && i < n; i++) {
        char track[ID_TEXT];
        if (!id_text(ids[i], track) || !library_get(ids[i], t)) continue;
        for (const char *s = track; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
        h = (h ^ (uint32_t)t->size ^ t->format) * 16777619u;
        const char *const text[] = { t->title, t->artist, t->album, t->genre };             /* it may be labelled anew */
        for (int k = 0; k < 4; k++) { for (const char *s = text[k]; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u; h = (h ^ 1) * 16777619u; }
        h = (h ^ t->track_no) * 16777619u;
    }
    library_reading(false);
    is = ids && t;
    of = mark; stamp = h; count = n;
    free(ids);
    free(t);
    if (songs) *songs = n;
    pthread_mutex_unlock(&one);
    return h;
}

bool own_local(const uint8_t ip[4])
{
    return ip[0] == 10 || ip[0] == 127 || (ip[0] == 172 && ip[1] >> 4 == 1) || (ip[0] == 192 && ip[1] == 168) || (ip[0] == 169 && ip[1] == 254)
        || (ip[0] == 100 && ip[1] >> 6 == 1);           /* 100.64 to 100.127: VPNs such as Tailscale */
}

bool own_answer(const own_io_t *io, const char *pass, const char *name)
{
    static const struct { const char *method; void (*answer)(ask_t *); } k[] = {
        { "ping", ping }, { "getLicense", license }, { "getOpenSubsonicExtensions", ping }, { "getMusicFolders", folders }, { "getScanStatus", status }, { "search3", search },
        { "getAlbumList2", album_list }, { "getAlbum", one_album }, { "getArtists", artists }, { "getArtist", one_artist }, { "getSong", one_song }, { "getPlaylists", tapes },
        { "getPlaylist", tapes }, { "getCoverArt", cover }, { "stream", file }, { "download", file }, { "scrobble", ping }, { "tapeDeckSlices", slices }, { "tapeDeckSliced", sliced }, { "tapeDeckLyrics", lyrics } };
    ask_t *a = calloc(1, sizeof *a);
    if (!a) return false;
    a->io = io;
    a->name = name;
    a->ok = true;
    const char *method = read_request(a);
    bool in = *method;
    if (!in) refuse(a, "404 Not Found");
    else if (!(in = let_in(a, pass))) no(a, SUB_E_LOGIN, "Wrong login");
    else {
        size_t i = 0;
        while (i < sizeof k / sizeof *k && strcmp(k[i].method, method)) i++;
        if (i < sizeof k / sizeof *k) k[i].answer(a); else no(a, 0, "Tape Deck doesn't have that");
    }
    const bool ok = in && a->ok;
    free(a);
    return ok;
}
