/* The search screen's questions, over 2000 made-up songs of 100 artists whose sounds are known: filters, headings and what is left over, whole albums,
 * parts that fit, what sounds like a song, a part, an artist of two styles, what is played most, sets as text, and an answer nobody waits for */
#include "audiofiles/media_read.h"
#include "lib/finder.h"
#include "lib/kept.h"
#include "lib/fits.h"
#include "lib/library.h"
#include "lib/sounds.h"
#include "soundcategories/tags.h"
#include "songparts/record.h"
#include <unistd.h>
#include <pthread.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- the library: ids from 100 on, twenty songs an artist, ten an album; every album is called one of three names */
enum { N = 2000, FIRST = 100 };
static char s_artist[N / 20][30], s_title[N][30];
static const char *const ALBUM[] = { "Greatest Hits", "Live", "Blue" };
static uint64_t key_of(int k) { return 0x9e3779b97f4a7c15ull * (uint64_t)(k + 1); }
static int k_of(uint64_t key) { for (int k = 0; k < N; k++) if (key_of(k) == key) return k; return -1; }
static const char *genre(int k) { return k / 20 < 10 ? "Trip Hop" : k / 20 < 20 ? "trip-hop" : k == 700 ? "Polka" : k == 701 ? "Yodel" : k / 20 < 60 ? "Rock" : ""; }
static int s_loved = 5;                                      /* played most */
uint32_t library_next_file(uint32_t from, uint64_t *file, uint32_t *ms) { const int k = from < FIRST ? 0 : (int)from - FIRST; if (k >= N) return LIB_NONE; *file = key_of(k); *ms = 200000; return (uint32_t)k + FIRST; }
uint32_t library_lent_next(uint32_t from, uint64_t *file, uint32_t *ms) { (void)from; (void)file; (void)ms; return LIB_NONE; }      /* no other device's songs here */
/* the first 100 on compilations, one folder of them with an accent of its own; then 100 loose ones in Bands, and the others in folders of a folder there */
static const char *folder(int k)
{
    static char d[8][60];                                    /* they stay where they are, as the library's do */
    if (k < 200) return k < 60 ? "/sdcard/Music/My Compilations/Vol_1" : k < 100 ? "/sdcard/Music/compilations/Cafe\xcc\x81" : "/sdcard/Music/Bands";
    if (!*d[k / 250]) snprintf(d[k / 250], sizeof *d, "/sdcard/Music/Bands/Set %d/Disc %d", k / 500, k / 250 % 2);
    return d[k / 250];
}
const char *library_text(uint32_t id, lib_text_t w) { const int k = (int)id - FIRST; return w == LIB_FOLDER ? folder(k) : w == LIB_ARTIST ? s_artist[k / 20] : w == LIB_ALBUM ? k / 10 == 196 ? "" : ALBUM[k / 10 % 3] : w == LIB_GENRE ? genre(k) : ""; }
void library_titles(void (*on)(void *, uint32_t, const char *), void *arg) { for (uint32_t k = 0; k < N; k += 2) on(arg, k + FIRST, s_title[k]); }      /* the others one by one */
const char *library_title(uint32_t id, char *out) { return strcpy(out, s_title[id - FIRST]); }
void library_paths(void (*on)(void *, uint32_t, const char *), void *arg) { char p[LIB_PATH_MAX]; for (uint32_t k = 0; k < N; k += 2) on(arg, k + FIRST, library_path(k + FIRST, p)); }
const char *library_path(uint32_t id, char *out)
{
    const int k = (int)id - FIRST;
    snprintf(out, LIB_PATH_MAX, "%s/%04d.mp3", folder(k), k);
    return out;
}
void library_reading(bool on) { (void)on; }
uint16_t library_year(uint32_t id) { const int k = (int)id - FIRST; return k < 100 ? 1999 : k < 150 ? 1984 : 0; }
/* this device has all but the last 100, the phone every second song, and place 3, which nobody is at any more, all */
static bool s_group;
uint32_t library_decks(void) { return s_group ? 6 : 0; }
uint32_t library_on(uint32_t id) { const int k = (int)id - FIRST; return !s_group ? 1 : k < 0 || k >= N ? 0 : (k < N - 100) | (k % 2 == 0) << 2 | 1 << 3; }
bool library_deck(uint32_t place, char name[LIB_DECK_NAME]) { strcpy(name, !s_group ? "" : place == 0 ? "mac-1" : place == 2 ? "iphone-2" : place == 5 ? "deck-5" : ""); return *name; }
bool library_scape(uint32_t id) { (void)id; return false; }
uint64_t library_song_key(uint32_t id) { return key_of((int)id - FIRST); }
uint64_t library_song_now(uint64_t key) { return key; }
uint32_t library_of_file(uint64_t file) { const int k = k_of(file); return k < 0 ? LIB_NONE : (uint32_t)k + FIRST; }
void library_of_files(const uint64_t *f, uint32_t n, uint32_t *id) { for (uint32_t i = 0; i < n; i++) { OK(!i || f[i] >= f[i - 1]); id[i] = library_of_file(f[i]); } }
/* songs 1995 to 1999 came one after another, 40, 900 and 41 before; of the others nobody knows */
uint32_t library_came(uint64_t **file, uint32_t **at)
{
    static const struct { int k; uint32_t at; } C[] = { { 1995, 9 * 1440 + 5 }, { 1996, 9 * 1440 + 6 }, { 1997, 9 * 1440 + 7 }, { 1998, 9 * 1440 + 8 }, { 1999, 9 * 1440 + 9 }, { 40, 3 * 1440 + 1 }, { 41, 3 * 1440 + 90 }, { 900, 3 * 1440 + 50 } };
    enum { C_N = sizeof C / sizeof *C };
    *file = malloc(C_N * 8); *at = malloc(C_N * 4);
    for (int i = 0; i < C_N; i++) { int j = i; for (; j && (*file)[j - 1] > key_of(C[i].k); j--) { (*file)[j] = (*file)[j - 1]; (*at)[j] = (*at)[j - 1]; } (*file)[j] = key_of(C[i].k); (*at)[j] = C[i].at; }
    return C_N;
}
bool library_served(uint32_t id) { (void)id; return false; }
uint32_t library_of_song(uint64_t key) { return library_of_file(key); }
bool library_get(uint32_t id, lib_track_t *t) { memset(t, 0, sizeof *t); t->plays = (int)id - FIRST == s_loved ? 9 : id - FIRST == 777 ? 4 : 1; return true; }
uint32_t library_files(uint32_t id, uint32_t **ids) { *ids = malloc(4); return id == FIRST + 33 ? 2 : 1; }
uint32_t library_of_format(uint8_t f, bool lent, uint32_t **ids) { (void)lent; *ids = malloc(N * 4); uint32_t n = 0; for (uint32_t k = 0; k < N; k++) if (f == (k % 4 == 0 ? MF_FLAC : k % 40 == 2 ? MF_AIFF : k % 40 == 7 ? MF_WMA : MF_MP3)) (*ids)[n++] = k + FIRST; return n; }
static uint64_t s_mark = 1; uint64_t library_mark(void) { return s_mark; }
bool library_shelf_shown(lib_by_t by, lib_shelf_t *o)
{
    const uint32_t each = by == LIB_BY_ARTIST ? 20 : 10;
    *o = (lib_shelf_t){ .by = by, .ids = malloc(N * 4), .n = N, .g = malloc(N * sizeof *o->g), .ng = N / each };
    for (uint32_t k = 0; k < N; k++) { o->ids[k] = k + FIRST; o->g[k / each] = (lib_group_t){ k / each * each, each }; }
    if (by == LIB_BY_PLAYS) { o->n = 3; o->ids[0] = FIRST + (uint32_t)s_loved; o->ids[1] = FIRST + 777; o->ids[2] = FIRST + 1500; }
    return true;
}
void library_shelf_free(lib_shelf_t *s) { free(s->ids); free(s->g); memset(s, 0, sizeof *s); }
const char *library_shelf_name(const lib_shelf_t *s, uint32_t i, char *out) { (void)s; (void)i; return out; }
const uint32_t *library_shelf_songs(const lib_shelf_t *s, uint32_t i, uint32_t *n) { (void)i; *n = 0; return s->ids; }

/* ---- the sounds */
static uint32_t s_seed = 5; static float chance(void) { s_seed = s_seed * 1664525u + 1013904223u; return (float)(s_seed >> 8) / 8388608.f - 1; }
static int s_sad, s_bells, s_talk;
/* artists 0 to 9 are sad, 10 to 19 have bells, 21 to 30 talk, 20 has a sad album and one where they talk. The first part is so, the second one is anything */
static int like(int k) { const int a = k / 20; return a < 10 ? s_sad : a < 20 ? s_bells : a == 20 ? (k / 10 % 2 ? s_talk : s_sad) : a < 31 ? s_talk : -1; }
static uint8_t *record(int k, size_t *size)
{
    float x[2][SONGPARTS_SOUND];
    for (int i = 0; i < SONGPARTS_SOUND; i++) { x[0][i] = 40 * chance(); x[1][i] = 40 * chance(); if (like(k) >= 0) x[0][i] += .8f * (float)TAG_WAY[TAG_RULE[like(k)].way][i]; }
    const songparts_part_t p[3] = { { .from = 0, .to = 100 }, { .from = 100, .to = 140, .letter = 1 }, { .from = 140, .to = 200, .form = 0 } };
    return songparts_record_make(TAG_MODEL, p, (int[]){ 0, 1, 0 }, 3, x[0], 2, size);
}
static bool yes(void *c) { (void)c; return true; }
static int s_left; static bool few(void *c) { (void)c; return s_left-- > 0; }

static find_term_t term(int kind, const char *text) { return (find_term_t){ (uint8_t)kind, false, (char *)(uintptr_t)text }; }
static uint32_t of_kind(const uint32_t *id, uint32_t n, int tag) { uint32_t m = 0; for (uint32_t i = 0; i < n; i++) m += like((int)(id[i] & ~FIND_OUT) - FIRST) == tag; return m; }

/* what plays, each heading asked for by itself: finder_order answers the same out of one search */
static uint32_t slowly(finder_t *f, find_term_t *t, int n, const int *by, int left, bool whole, uint8_t *had, uint32_t *out, uint32_t at)
{
    uint32_t m;
    if (left) {
        find_head_t *h = finder_heads(f, t, n, (find_kind_t)*by, &m); OK(h);
        for (uint32_t i = 0; i < m; i++) { t[n] = h[i].term; at = slowly(f, t, n + 1, by + 1, left - 1, whole, had, out, at); }
        finder_heads_free(h, m);
        return at;
    }
    uint32_t *id = finder_songs(f, t, n, &m); OK(id);
    for (uint32_t i = 0; i < m; i++) { const uint32_t k = (id[i] & ~FIND_OUT) - FIRST; if ((id[i] & FIND_OUT && !whole) || had[k]) continue; had[k] = 1; out[at++] = k + FIRST; }
    free(id);
    return at;
}
/* a file's bytes, and back */
static char *whole_file(const char *path, long *size) { FILE *x = fopen(path, "rb"); OK(x); fseek(x, 0, SEEK_END); *size = ftell(x); rewind(x); char *b = malloc((size_t)*size + 1); OK(fread(b, 1, (size_t)*size, x) == (size_t)*size); fclose(x); return b; }
static void put_file(const char *path, const char *b, long size) { FILE *x = fopen(path, "wb"); OK(x && fwrite(b, 1, (size_t)size, x) == (size_t)size); fclose(x); }
static finder_t *anew(finder_t *f, const char *root) { finder_close(f); sounds_close(); f = finder_open(root); OK(f); return f; }
static void same_answer(finder_t *f, find_term_t *t, const uint32_t *id, uint32_t n) { uint32_t m, *now = finder_songs(f, t, 1, &m); OK(now && m == n && !memcmp(now, id, n * sizeof *id)); free(now); }
/* What sounds like something is kept on the card: the same answer comes without the sounds being read, and with what came since */
static finder_t *kept(finder_t *f, const char *root)
{
    char rec[400], tbl[400]; snprintf(rec, sizeof rec, "%s/Sync/dev-0/sounds.rec", root); snprintf(tbl, sizeof tbl, "%s/Tables/alike.tbl", root);
    const find_term_t who = term(FK_ARTIST, "Band 20");
    for (int kind = 0; kind < 3; kind++) {
        find_term_t t[1]; uint32_t n, hn; int parts; bool asked; find_head_t *h = NULL, *h2; long size;
        OK(kind == 0 ? finder_like(t, FIRST + 7, -1) : kind == 1 ? finder_like(t, FIRST + 250, 0) : finder_near(t, &who));
        const int like_it = kind ? 250 : 7; size_t rs, rs2; uint8_t *r = record(like_it, &rs), *r2 = record(1900, &rs2);
        OK(sounds_open(root) && sounds_add(key_of(like_it), 200000, TAG_MODEL, r, rs));
        remove(tbl); finder_close(f); f = finder_open(root); OK(f);      /* with the sounds open, as while songs are listened to */
        uint32_t *id = finder_songs(f, t, 1, &n); OK(id && n >= 300);
        h = finder_heads(f, t, 1, kind == 2 ? FK_ARTIST : FK_ALBUM, &hn); OK(h && hn);
        char *b = whole_file(rec, &size), *none = calloc(1, (size_t)size);
        put_file(rec, none, size); f = anew(f, root);         /* no sound can be read: the answer is the kept one */
        same_answer(f, t, id, n);
        uint32_t m; h2 = finder_heads(f, t, 1, kind == 2 ? FK_ARTIST : FK_ALBUM, &m); OK(h2 && m == hn); for (uint32_t i = 0; i < m; i++) OK(h[i].song == h2[i].song && h[i].songs == h2[i].songs); finder_heads_free(h2, m);
        put_file(rec, b, size); f = anew(f, root);
        find_part_t *q = finder_parts(f, id[3], t, 1, &parts, &asked); OK(q && asked); free(q);
        /* damaged: it is looked for again */
        { long k; char *x = whole_file(tbl, &k); OK(k <= 96 * 1024); x[k / 2] ^= 1; put_file(tbl, x, k); free(x); } f = anew(f, root); same_answer(f, t, id, n);
        /* other sounds, as many: not those it was made of any more */
        put_file(rec, b, size / 2); f = anew(f, root); uint32_t *less = finder_songs(f, t, 1, &m); OK(less && (m != n || memcmp(less, id, n * 4))); free(less);
        put_file(rec, b, size); remove(tbl); f = anew(f, root); same_answer(f, t, id, n); f = anew(f, root);
        if (kind < 2) {                                       /* a song comes that is the very same, and one that was near is something else now */
            const int other = (int)(id[5] - FIRST);
            OK(sounds_open(root) && sounds_add(key_of(1555), 200000, TAG_MODEL, r, rs) && sounds_add(key_of(other), 200000, TAG_MODEL, r2, rs2));
            char *now = whole_file(rec, &size); char *tail = calloc(1, (size_t)size);
            f = anew(f, root); uint32_t *id2 = finder_songs(f, t, 1, &m); OK(id2 && m == n && (id2[0] == FIRST + 1555 || id2[1] == FIRST + 1555)); OK(id2[5] != FIRST + (uint32_t)other || id2[4] != id[4]);
            put_file(rec, tail, size); f = anew(f, root); same_answer(f, t, id2, m);      /* and that was written down */
            put_file(rec, now, size); remove(tbl); f = anew(f, root); same_answer(f, t, id2, m);      /* as if it was all looked for anew */
            free(tail); free(now); free(id2);
        }
        free(r); free(r2);
        free(none); free(b); free(id); finder_heads_free(h, hn); finder_drop(t, 1);
    }
    return f;
}
/* What is found by sound is kept as well, whole and with how well each fits: the same songs in the same order, without the table being read for it */
static finder_t *kept_best(finder_t *f, const char *root)
{
    char tbl[400], grid[400]; snprintf(tbl, sizeof tbl, "%s/Tables/best.tbl", root); snprintf(grid, sizeof grid, "%s/Tables/fits.grid", root);
    remove(tbl);
    for (int c = 0; c < 4; c++) {
        find_term_t t[3] = { term(FK_MOOD, "Sad"), c == 1 ? term(FK_GENRE, "Trip Hop\x1fRock") : c == 2 ? term(FK_INSTRUMENT, "Percussion/Bells") : term(FK_PLAYS, NULL), term(FK_ALBUM, NULL) };
        const int k = c ? 2 : 1;
        uint32_t n, m, o, now; long size;
        f = anew(f, root);
        uint32_t *id = finder_songs(f, t, k, &n); OK(id && n);
        for (uint32_t i = 0; i < n; i++) if (c == 1) OK(genre((int)(id[i] - FIRST))[0]);      /* the filters still go together */
        t[k] = term(FK_ALBUM, NULL); uint32_t *all = finder_order(f, t, k + 1, true, &o); OK(all && o == n);
        char *b = whole_file(tbl, &size); free(b); const long had = size;
        /* nothing can be read of the table but what it is: only the kept answer can be this one */
        long gs; char *g = whole_file(grid, &gs), *bad = malloc((size_t)gs); memcpy(bad, g, (size_t)gs);
        finder_close(f); f = finder_open(root); OK(f);
        memset(bad + gs / 2, 0, (size_t)(gs - gs / 2)); put_file(grid, bad, gs);
        uint32_t *id2 = finder_songs(f, t, k, &m); OK(id2 && m == n && !memcmp(id, id2, n * sizeof *id)); free(id2);
        uint32_t *all2 = finder_order(f, t, k + 1, true, &m); OK(all2 && m == o && !memcmp(all, all2, o * sizeof *all)); free(all2);
        put_file(grid, g, gs); free(g); free(bad);
        free(whole_file(tbl, &size)); OK(size == had);              /* and it isn't written again */
        /* damaged: worked out again */
        { long s; char *x = whole_file(tbl, &s); x[s - 1] ^= 1; x[s / 2] ^= 1; put_file(tbl, x, s); free(x); } f = anew(f, root); id2 = finder_songs(f, t, k, &m); OK(id2 && m == n && !memcmp(id, id2, n * sizeof *id)); free(id2);
        /* a song's facts are other ones now: not the kept answer of before */
        if (c == 1) { char was[30]; strcpy(was, s_artist[7]); strcpy(s_artist[7], "Changed"); f = anew(f, root); id2 = finder_songs(f, t, k, &now); OK(id2 && now == n); free(id2); strcpy(s_artist[7], was); f = anew(f, root); }
        free(id); free(all);
    }
    return f;
}
static void places(const char *root)
{
    char path[400], name[20], big[KEPT_NAME + 2]; snprintf(path, sizeof path, "%s/kept.tbl", root); size_t n; long size; uint8_t *d = malloc(KEPT_DATA + 1); memset(d, 7, KEPT_DATA + 1);
    OK(!kept_get(path, "a", &n) && !kept_put("/nowhere/at/all", "a", d, 5) && !kept_put(path, "a", d, KEPT_DATA + 1));
    memset(big, 'x', sizeof big); big[KEPT_NAME + 1] = 0; OK(!kept_put(path, big, d, 5)); big[KEPT_NAME] = 0; OK(kept_put(path, big, d, KEPT_DATA)); uint8_t *x = kept_get(path, big, &n); OK(x && n == KEPT_DATA && !memcmp(x, d, n)); free(x);
    for (int i = 0; i < 100; i++) { snprintf(name, sizeof name, "result %d", i); d[0] = (uint8_t)i; OK(kept_put(path, name, d, 1000 + (size_t)i)); x = kept_get(path, "result 0", &n); OK(x && n == 1000 && !x[0]); free(x); }      /* one that is wanted all the time stays */
    for (int i = 1; i < 100; i++) { snprintf(name, sizeof name, "result %d", i); x = kept_get(path, name, &n); OK(!x == (i < 100 - KEPT_MOST + 1)); OK(!x || (n == 1000 + (size_t)i && x[0] == i)); free(x); }
    free(whole_file(path, &size)); OK(size <= KEPT_MOST * KEPT_ROOM); remove(path); free(d);
}
static _Atomic bool s_opened;
static void *opens(void *root) { finder_t *f = finder_open(root); s_opened = true; return f; }
int main(int argc, char **argv)
{
    OK(argc == 2);
    char p[400]; snprintf(p, sizeof p, "%s/Tables", argv[1]); mkdir(p, 0775);
    snprintf(p, sizeof p, "%s/device.txt", argv[1]); FILE *df = fopen(p, "wb"); OK(df); fprintf(df, "dev-0\n"); fclose(df);
    s_sad = tags_find("Mood/Sad"); s_bells = tags_find("Instrument/Percussion/Bells"); s_talk = tags_find("Voice/Talking"); OK(s_talk >= 0 && s_sad >= 0 && s_bells >= 0);
    for (int a = 0; a < N / 20; a++) snprintf(s_artist[a], sizeof *s_artist, a == 3 ? "The Lamps" : a == 97 ? "Band 96 feat. Guest" : "Band %02d", a);
    for (int k = 0; k < N; k++) snprintf(s_title[k], sizeof *s_title, k % 50 ? "Song %d" : "Midnight %d", k);
    static const char *const MIXED[] = { "Home (Album Version)", "Home (Lamp 69 Paper Express)", "Home (Lamp 69 Future Mix)", "Home (The Lark's Late Mix)", "Home (Tonwright Mix)", "Home (Band 05 Remix)", "Home (Live)" };
    for (int i = 0; i < 7; i++) strcpy(s_title[610 + i], MIXED[i]);          /* an album of band 30 */

    /* nothing was listened to yet: names work, sounds find nothing */
    uint32_t n; uint32_t *id;
    /* a search that comes before the library is there waits for it */
    pthread_t early; finder_t *f = NULL; OK(!pthread_create(&early, NULL, opens, argv[1])); usleep(200000); OK(!s_opened);
    fits_init(argv[1]); OK(!pthread_join(early, (void **)&f) && s_opened);
    OK(f && finder_songs_all(f) == N && !finder_heard(f));
    OK(finder_again(f));                                     /* nothing was listened to yet, and there are no tables either */
    find_term_t t[6] = { term(FK_MOOD, "Sad") };
    id = finder_songs(f, t, 1, &n); OK(id && !n); free(id);
    t[0] = term(FK_ARTIST, "lamps"); id = finder_songs(f, t, 1, &n); OK(id && n == 20 && id[0] == FIRST + 60); free(id);
    finder_close(f);

    OK(sounds_open(argv[1]));
    for (int k = 0; k < N; k++) { size_t s; uint8_t *r = record(k, &s); OK(sounds_add(key_of(k), 200000, TAG_MODEL, r, s)); free(r); }
    OK(fits_update(yes, NULL));
    f = finder_open(argv[1]); OK(f && finder_heard(f) == N);

    /* something came. Plays: the tables stay, and the plays are as they are now. Songs: they don't */
    { const find_term_t by[2] = { term(FK_ARTIST, "Band 05"), term(FK_PLAYS, NULL) };
      s_loved = 104; id = finder_songs(f, by, 2, &n); OK(id && n && (id[0] & ~FIND_OUT) == FIRST + 104); free(id);
      s_loved = 107; OK(finder_again(f) && finder_heard(f) == N); id = finder_songs(f, by, 2, &n); OK(id && n && (id[0] & ~FIND_OUT) == FIRST + 107); free(id);
      s_mark++; OK(!finder_again(f) && !finder_again(NULL)); finder_close(f); f = finder_open(argv[1]); OK(f && finder_again(f)); }

    /* ---- filters */
    t[0] = term(FK_MOOD, "Sad"); id = finder_songs(f, t, 1, &n); OK(id && n > 180 && n < 500 && of_kind(id, 100, s_sad) > 90); const uint32_t sad = n; s_loved = (int)id[50] - FIRST; free(id);
    t[1] = term(FK_FORMAT, "FLAC"); id = finder_songs(f, t, 2, &n); OK(id && n > sad / 8 && n < sad / 2); for (uint32_t i = 0; i < n; i++) OK((id[i] - FIRST) % 4 == 0); free(id);
    t[0] = term(FK_GENRE, "Trip Hop"); id = finder_songs(f, t, 1, &n); OK(id && n == 400); free(id);           /* both ways to spell it */
    t[0] = term(FK_GENRE, "Trip Hop\x1fRock"); id = finder_songs(f, t, 1, &n); OK(id && n == 1198); free(id);
    t[0].other = true; id = finder_songs(f, t, 1, &n); OK(id && n == 802); free(id);
    t[0] = term(FK_YEAR, "1984\x1f" "1999"); id = finder_songs(f, t, 1, &n); OK(id && n == 150); free(id);
    t[0] = term(FK_YEAR, "1984"); id = finder_songs(f, t, 1, &n); OK(id && n == 50 && id[0] >= FIRST + 100); free(id);
    { find_head_t *y = finder_heads(f, NULL, 0, FK_YEAR, &n); OK(y && n == 3 && !strcmp(y[0].term.text, "1984") && y[0].songs == 50 && y[1].songs == 100 && y[2].term.other && y[2].songs == N - 150); finder_heads_free(y, n); }
    { find_value_t *y = finder_values(f, NULL, 0, FK_YEAR, NULL, &n); OK(y && n == 2 && !strcmp(y[0].value, "1999") && y[0].songs == 100); finder_values_free(y, n); }
    { find_term_t *y = finder_about(f, FIRST + 7, NULL, 0, &n); bool has = false; for (uint32_t i = 0; i < n; i++) has |= y[i].kind == FK_YEAR && !strcmp(y[i].text, "1999"); OK(has); finder_drop(y, (int)n); free(y); }
    t[0] = term(FK_TITLE, "midni"); id = finder_songs(f, t, 1, &n); OK(id && n == 40); free(id);
    t[0] = term(FK_PATH, "Compilation"); id = finder_songs(f, t, 1, &n); OK(id && n == 100); free(id);
    t[1] = term(FK_PATH, "caf\xc3\xa9"); id = finder_songs(f, t, 2, &n); OK(id && n == 40); free(id);
    t[0] = term(FK_PATH, "compilations/vol 1"); id = finder_songs(f, t, 1, &n); OK(id && n == 60); free(id);
    t[0] = term(FK_PATH, "compilations/vol 1/"); id = finder_songs(f, t, 1, &n); OK(id && n == 60); free(id);        /* a folder of that name, and no other that begins so */
    t[0] = term(FK_PATH, "compilations/vol/"); id = finder_songs(f, t, 1, &n); OK(!n); free(id);
    t[0] = term(FK_PATH, "/"); id = finder_songs(f, t, 1, &n); OK(!n); free(id);
    t[0] = term(FK_ARTIST, "*band 1"); id = finder_songs(f, t, 1, &n); OK(id && n == 200); free(id);           /* Band 10 to 19 */
    t[0] = term(FK_COPY, "x"); id = finder_songs(f, t, 1, &n); OK(id && n == 1 && id[0] == FIRST + 33); free(id);

    /* an album is shown whole, those that don't fit marked; one of the same name by somebody else is another one */
    t[0] = term(FK_ALBUM, "Greatest Hits\x1d" "Band 00"); t[1] = term(FK_FORMAT, "FLAC"); id = finder_songs(f, t, 2, &n); OK(id && n == 10);
    for (uint32_t i = 0; i < n; i++) OK((id[i] & ~FIND_OUT) == FIRST + i && !(id[i] & FIND_OUT) == !(i % 4)); free(id);
    t[0] = term(FK_ALBUM, "Greatest Hits"); id = finder_songs(f, t, 1, &n); OK(id && n == 670); free(id);

    /* most played first, and nothing is left out */
    t[0] = term(FK_PLAYS, NULL); id = finder_songs(f, t, 1, &n); OK(id && n == N && id[0] == FIRST + (uint32_t)s_loved && id[1] == FIRST + 777 && id[2] == FIRST + 1500 && id[3] == FIRST); free(id);
    t[1] = term(FK_MOOD, "Sad"); id = finder_songs(f, t, 2, &n); OK(id && n == sad && id[0] == FIRST + (uint32_t)s_loved); free(id);
    find_head_t *h = finder_heads(f, t, 1, FK_ARTIST, &n); OK(h && n == 100 && !strcmp(h[0].term.text, s_artist[s_loved / 20]) && !strcmp(h[1].term.text, "Band 38")); finder_heads_free(h, n);

    /* what came last first, then what nobody knows of; an album is in its own order */
    t[0] = term(FK_ADDED, NULL); id = finder_songs(f, t, 1, &n); OK(id && n == N);
    static const int NEW[] = { 1999, 1998, 1997, 1996, 1995, 41, 900, 40, 0, 1 };
    for (int i = 0; i < 10; i++) OK(id[i] == FIRST + (uint32_t)NEW[i]);
    free(id);
    h = finder_heads(f, t, 1, FK_ARTIST, &n); OK(h && n == 100 && !strcmp(h[0].term.text, s_artist[99]) && !strcmp(h[1].term.text, s_artist[2]) && !strcmp(h[2].term.text, s_artist[45]) && !strcmp(h[3].term.text, s_artist[0])); finder_heads_free(h, n);

    t[1] = term(FK_ALBUM, "Live\x1d" "Band 99"); id = finder_songs(f, t, 2, &n); OK(id && n && n % 10 == 0); for (uint32_t i = 1; i < 10; i++) OK(id[i] == id[0] + i); free(id);

    /* a song of two artists is found by each of them, by both as they are written, and stands under both */
    t[0] = term(FK_ARTIST, "Guest"); id = finder_songs(f, t, 1, &n); OK(id && n == 20 && id[0] == FIRST + 97 * 20); free(id);
    t[0] = term(FK_ARTIST, "band 96"); id = finder_songs(f, t, 1, &n); OK(id && n == 40); free(id);
    t[0] = term(FK_ARTIST, "Band 96 feat. Guest"); id = finder_songs(f, t, 1, &n); OK(id && n == 20); free(id);
    h = finder_heads(f, NULL, 0, FK_ARTIST, &n); OK(h); uint32_t guest = 0, both = 0; for (uint32_t i = 0; i < n; i++) { if (!strcmp(h[i].term.text, "Guest")) guest = h[i].songs; if (!strcmp(h[i].term.text, "Band 96")) both = h[i].songs; OK(!strstr(h[i].term.text, "feat")); } OK(guest == 20 && both == 40); finder_heads_free(h, n);
    /* who a title names: a button on the track and on the album, and the filter finds the song */
    static const char *const ALL[] = { "Band 30", "Lamp 69", "The Lark", "Tonwright", "Band 05" };
    char al[80]; snprintf(al, sizeof al, "%s\x1d" "Band 30", ALBUM[610 / 10 % 3]); t[0] = term(FK_ALBUM, al);
    find_term_t *w0 = finder_about(f, LIB_NONE, t, 1, &n); OK(w0 && n >= 5); for (uint32_t i = 0; i < n; i++) OK((w0[i].kind == FK_ARTIST) == (i < 5) && (i >= 5 || !strcmp(w0[i].text, ALL[i]))); finder_drop(w0, (int)n); free(w0);
    w0 = finder_about(f, FIRST + 611, NULL, 0, &n); OK(w0 && n >= 2 && !strcmp(w0[0].text, "Band 30") && !strcmp(w0[1].text, "Lamp 69") && w0[1].kind == FK_ARTIST && (n == 2 || w0[2].kind != FK_ARTIST)); finder_drop(w0, (int)n); free(w0);
    w0 = finder_about(f, FIRST + 616, NULL, 0, &n); OK(w0 && n && w0[0].kind == FK_ARTIST && (n == 1 || w0[1].kind != FK_ARTIST)); finder_drop(w0, (int)n); free(w0);
    t[0] = term(FK_ARTIST, "Lamp 69"); id = finder_songs(f, t, 1, &n); OK(id && n == 2 && id[0] == FIRST + 611 && id[1] == FIRST + 612); free(id);
    t[0] = term(FK_ARTIST, "The Lark"); id = finder_songs(f, t, 1, &n); OK(id && n == 1 && id[0] == FIRST + 613); free(id);
    t[0] = term(FK_ARTIST, "Band 05"); id = finder_songs(f, t, 1, &n); OK(id && n == 21); free(id);
    find_value_t *of = finder_values(f, NULL, 0, FK_ARTIST, "gue", &n); OK(of && n == 1 && !strcmp(of[0].value, "Guest") && of[0].songs == 20); finder_values_free(of, n);
    find_term_t *ab = finder_about(f, FIRST + 97 * 20, NULL, 0, &n); OK(ab && n >= 2 && ab[0].kind == FK_ARTIST && !strcmp(ab[0].text, "Band 96") && !strcmp(ab[1].text, "Guest")); finder_drop(ab, (int)n); free(ab);

    /* ---- headings: every song is under one, or under Other */
    static const find_kind_t BY[] = { FK_MOOD, FK_STYLE, FK_GENRE, FK_FORMAT, FK_DECADE, FK_GROUP, FK_INSTRUMENT };
    for (size_t b = 0; b < sizeof BY / sizeof *BY; b++) {
        static uint8_t had[N]; memset(had, 0, sizeof had);
        h = finder_heads(f, NULL, 0, BY[b], &n); OK(h && n > 1);
        for (uint32_t i = 0; i < n; i++) {
            uint32_t m; id = finder_songs(f, &h[i].term, 1, &m); OK(id && m == h[i].songs && m); bool first = false;
            for (uint32_t k = 0; k < m; k++) { had[id[k] - FIRST] = 1; first |= id[k] == h[i].song; } free(id); OK(first && (!h[i].term.other || i == n - 1));
        }
        uint32_t all = 0; for (int k = 0; k < N; k++) all += had[k]; OK(all == N); finder_heads_free(h, n);
    }
    h = finder_heads(f, NULL, 0, FK_GENRE, &n); OK(n == 3 && !strcmp(h[0].term.text, "Rock") && h[0].songs == 798 && !strcmp(h[1].term.text, "Trip Hop") && h[1].songs == 400 && h[2].term.other && h[2].songs == 802); finder_heads_free(h, n);
    /* each kind of file has a heading, can be asked for, and is in the list to pick from */
    h = finder_heads(f, NULL, 0, FK_FORMAT, &n); OK(h && n == 4 && !strcmp(h[0].term.text, "MP3"));
    uint32_t kinds = 0; for (uint32_t i = 0; i < n; i++) kinds += (!strcmp(h[i].term.text, "AIFF") || !strcmp(h[i].term.text, "WMA")) && h[i].songs == N / 40;
    OK(kinds == 2); finder_heads_free(h, n);
    t[0] = term(FK_FORMAT, "WMA"); id = finder_songs(f, t, 1, &n); OK(id && n == N / 40); for (uint32_t i = 0; i < n; i++) OK((id[i] - FIRST) % 40 == 7); free(id);
    t[0] = term(FK_FORMAT, "AIFF"); id = finder_songs(f, t, 1, &n); OK(id && n == N / 40); for (uint32_t i = 0; i < n; i++) OK((id[i] - FIRST) % 40 == 2); free(id);
    of = finder_values(f, NULL, 0, FK_FORMAT, "", &n); OK(of && n == 4); kinds = 0; for (uint32_t i = 0; i < n; i++) kinds += (!strcmp(of[i].value, "AIFF") || !strcmp(of[i].value, "WMA")) && of[i].songs == N / 40;
    OK(kinds == 2); finder_values_free(of, n);
    /* the devices of the group: a song is under each that has it, and plays once */
    h = finder_heads(f, NULL, 0, FK_DECK, &n); OK(h && !n); finder_heads_free(h, n);
    s_group = true; s_mark++; finder_close(f); f = finder_open(argv[1]); OK(f);
    h = finder_heads(f, NULL, 0, FK_DECK, &n); OK(h && n == 3 && !strcmp(h[0].term.text, "mac-1") && h[0].songs == N - 100 && h[0].song == FIRST && !strcmp(h[1].term.text, "iphone-2") && h[1].songs == N / 2 && h[2].term.other && h[2].songs == 50);
    OK(finder_under(f, h, n, FIRST + 2) == 0 && finder_under(f, h, n, FIRST + N - 2) == 1 && finder_under(f, h, n, FIRST + N - 1) == 2); finder_heads_free(h, n);
    t[0] = term(FK_DECK, "iphone-2"); id = finder_songs(f, t, 1, &n); OK(id && n == N / 2); for (uint32_t i = 0; i < n; i++) OK((id[i] - FIRST) % 2 == 0); free(id);
    t[1] = term(FK_DECK, "mac-1"); id = finder_songs(f, t, 2, &n); OK(id && n == N / 2 - 50); free(id);                       /* on both */
    h = finder_heads(f, t, 1, FK_DECK, &n); OK(h && n == 2 && !strcmp(h[0].term.text, "mac-1") && h[0].songs == N / 2 - 50 && h[1].term.other && h[1].songs == 50); finder_heads_free(h, n);
    t[0] = term(FK_DECK, "mac-1\x1fiphone-2"); id = finder_songs(f, t, 1, &n); OK(id && n == N - 50); free(id);               /* on one of them */
    t[0] = term(FK_DECK, "deck-9"); id = finder_songs(f, t, 1, &n); OK(!n); free(id);                                        /* one that has left */
    t[0] = term(FK_DECK, NULL); id = finder_order(f, t, 1, false, &n); OK(id && n == N); free(id);
    of = finder_values(f, NULL, 0, FK_DECK, NULL, &n); OK(of && n == 2); for (uint32_t i = 0; i < n; i++) OK(of[i].songs == (strcmp(of[i].value, "mac-1") ? N / 2 : N - 100)); finder_values_free(of, n);
    /* what is said about a song: each device that has it, not the others */
    for (uint32_t k = 1; k < 3; k++) { find_term_t *y = finder_about(f, FIRST + 200 + k, NULL, 0, &n); bool mac = false, phone = false; OK(y); for (uint32_t i = 0; i < n; i++) if (y[i].kind == FK_DECK) { mac |= !strcmp(y[i].text, "mac-1"); phone |= !strcmp(y[i].text, "iphone-2"); } OK(mac && phone == (k == 2)); finder_drop(y, (int)n); free(y); }
    { char w[200]; t[0] = term(FK_DECK, "iphone-2"); OK(finder_write(t, 1, w, sizeof w) && !strcmp(w, "Sync group=iphone-2")); find_term_t r[FIND_TERMS]; OK(finder_read(w, r) == 1 && finder_same(&r[0], &t[0])); finder_drop(r, 1);
      finder_says(t, w, sizeof w); OK(!strcmp(w, "Songs that are on that device")); t[0] = term(FK_DECK, "mac-1"); finder_says(t, w, sizeof w); OK(!strcmp(w, "Songs that are on this device")); }
    s_group = false; s_mark++; finder_close(f); f = finder_open(argv[1]); OK(f);
    /* inside of Sad there are its own kinds, and those beside it, but not itself */
    t[0] = term(FK_MOOD, "Sad"); h = finder_heads(f, t, 1, FK_MOOD, &n); OK(h); bool in = false; for (uint32_t i = 0; i < n; i++) { OK(strcmp(h[i].term.text, "Sad")); in |= !strcmp(h[i].term.text, "Sad/Bittersweet"); } OK(in); finder_heads_free(h, n);
    /* the sad ones first; an artist's covers are of different albums */
    h = finder_heads(f, t, 1, FK_ARTIST, &n); OK(h && n > 10); int right = 0; for (int i = 0; i < 10; i++) right += like((int)h[i].song - FIRST) == s_sad; OK(right >= 10 && h[0].covers[0] != LIB_NONE && h[0].covers[1] != LIB_NONE && h[0].covers[2] == LIB_NONE); finder_heads_free(h, n);
    h = finder_heads(f, t, 1, FK_ALBUM, &n); OK(h && strchr(h[0].term.text, FIND_BY)); uint32_t m; id = finder_songs(f, &h[0].term, 1, &m); OK(m == 10); free(id); finder_heads_free(h, n);
    h = finder_heads(f, NULL, 0, FK_ARTIST, &n); OK(n == 100 && !strcmp(h[0].term.text, "Band 00") && !strcmp(h[3].term.text, "The Lamps")); finder_heads_free(h, n);
    h = finder_heads(f, NULL, 0, FK_COPY, &n); OK(n == 1 && h[0].songs == 2 && h[0].song == FIRST + 33); finder_heads_free(h, n);

    /* ---- playing: each song once, though it is under several headings */
    /* the heading a song stands under is the first one that has it */
    for (int k = 0; k < 4; k++) {
        const find_kind_t by[] = { FK_MOOD, FK_ARTIST, FK_ALBUM, FK_GENRE };
        uint32_t m, seen = 0; find_head_t *h = finder_heads(f, NULL, 0, by[k], &m); OK(h && m);
        for (uint32_t i = 0; h && i < m; i++) { uint32_t c; uint32_t *in = finder_songs(f, &h[i].term, 1, &c); for (uint32_t j = 0; in && j < c; j += 7) { const int u = finder_under(f, h, m, in[j] & ~FIND_OUT); OK(u >= 0 && u <= (int)i); seen += u == (int)i; } free(in); }
        OK(seen >= m / 2 && finder_under(f, h, m, 99999999) == -1); finder_heads_free(h, m);
    }
    /* an album's heading says how many are on it, too; the songs of no album come last, and of those only what fits */
    t[0] = term(FK_FORMAT, "FLAC"); h = finder_heads(f, t, 1, FK_ALBUM, &n); OK(h && n > 2 && h[0].of == 10 && h[0].songs < 10);
    OK(h[n - 1].of == 0 && h[n - 1].songs == 3); finder_name(&h[n - 1].term, p, sizeof p); OK(!strcmp(p, "No album")); finder_says(&h[n - 1].term, p, sizeof p); OK(*p);
    id = finder_songs(f, (find_term_t[]){ t[0], h[n - 1].term }, 2, &m); OK(id && m == 3 && !((id[0] | id[1] | id[2]) & FIND_OUT)); free(id); finder_heads_free(h, n);
    /* an album plays whole, from its first song on, whatever else is asked for, and so do all that the list is divided into; by artist only what fits */
    { char one[80]; snprintf(one, sizeof one, "%s\x1d%s", ALBUM[0], s_artist[0]); t[0] = term(FK_FORMAT, "FLAC"); t[1] = term(FK_ALBUM, one); id = finder_order(f, t, 2, false, &n); OK(id && n == 10); for (uint32_t i = 0; i < n; i++) OK(id[i] == FIRST + i); free(id); }
    t[1] = term(FK_ALBUM, NULL); id = finder_order(f, t, 2, false, &n); OK(id && n == N - 7);      /* but of the ten of no album those three */
    { int next = 0; for (uint32_t i = 1; i < n; i++) next += id[i] == id[i - 1] + 1; OK(next >= N - N / 10); } free(id);
    t[1] = term(FK_ARTIST, NULL); id = finder_order(f, t, 2, false, &n); OK(id && n == N / 4); free(id);
    /* the finer kinds in one: Percussion may be divided once more, Bells and Album not; all of it still plays, each song once */
    t[0] = term(FK_INSTRUMENT, "Percussion"); OK(finder_finer(&t[0])); t[0] = term(FK_MOOD, "Sad"); OK(finder_finer(&t[0])); h = finder_inner(f, t, 1, &n); OK(h && finder_worth(h, n)); for (uint32_t i = 0; i < n; i++) OK(h[i].term.other || !strncmp(h[i].term.text, "Sad/", 4)); finder_heads_free(h, n);
    t[0] = term(FK_INSTRUMENT, "Percussion/Bells"); OK(!finder_finer(&t[0])); t[0] = term(FK_ALBUM, NULL); OK(!finder_finer(&t[0])); t[0] = term(FK_INSTRUMENT, NULL); OK(finder_finer(&t[0]));
    t[1] = term(FK_ALBUM, NULL); id = finder_order(f, t, 2, false, &n); OK(id && n == N); { static uint8_t had[N]; for (uint32_t i = 0; i < n; i++) OK(!had[id[i] - FIRST]++); } free(id);
    { t[0] = term(FK_MOOD, "Sad"); id = finder_songs(f, t, 1, &n); free(id); const uint32_t sad = n; t[1] = (find_term_t){ FK_MOOD, true, NULL }; id = finder_order(f, t, 2, false, &n); OK(id && n == sad); free(id); }
    /* only: what fits, also of albums; else those whole */
    t[0] = term(FK_FORMAT, "FLAC"); t[1] = term(FK_ALBUM, NULL); id = finder_order(f, t, 2, true, &n); OK(id && n == N / 4); for (uint32_t i = 0; i < n; i++) OK((id[i] - FIRST) % 4 == 0); free(id);
    t[1] = term(FK_ARTIST, NULL); t[2] = term(FK_ALBUM, NULL); id = finder_order(f, t, 3, true, &n); OK(id && n == N / 4); free(id); id = finder_order(f, t, 3, false, &n); OK(id && n == N - 7); free(id);
    t[0] = term(FK_MOOD, NULL); t[1] = term(FK_ALBUM, NULL); id = finder_order(f, t, 2, false, &n); OK(id && n == N); { static uint8_t had[N]; for (uint32_t i = 0; i < n; i++) OK(!had[id[i] - FIRST]++); } free(id);

    /* newest or most played first, divided by album, artist or both: the same songs in the same order as heading by heading */
    for (int c = 0; c < 36; c++) {
        static const int BY[3][2] = { { FK_ALBUM }, { FK_ARTIST }, { FK_ARTIST, FK_ALBUM } };
        static uint8_t had[N]; static uint32_t want[N];
        const int how = c % 3, parts = how == 2 ? 2 : 1, first = c / 3 % 3; const bool flac = c / 9 % 2, only = c / 18;
        find_term_t a[8]; int k = 0;
        if (first != 1) a[k++] = term(FK_ADDED, NULL);
        if (first != 0) a[k++] = term(FK_PLAYS, NULL);
        if (flac) a[k++] = term(FK_FORMAT, "FLAC");
        memset(had, 0, sizeof had);
        const uint32_t m = slowly(f, a, k, BY[how], parts, !only && how != 1, had, want, 0);
        for (int i = 0; i < parts; i++) a[k + i] = term(BY[how][i], NULL);
        id = finder_order(f, a, k + parts, only, &n); OK(id && n && n == m && !memcmp(id, want, n * sizeof *id)); free(id);
    }

    /* and the same of what sounds like a song, an artist or a word, where the best comes first */
    { find_term_t l[3]; const find_term_t who = term(FK_ARTIST, "Band 20"); OK(finder_like(&l[0], FIRST + 7, -1) && finder_near(&l[1], &who)); l[2] = term(FK_MOOD, "Sad");
      for (int c = 0; c < 72; c++) {
        static const int BY[3][2] = { { FK_ALBUM }, { FK_ARTIST }, { FK_ARTIST, FK_ALBUM } };
        static uint8_t had[N]; static uint32_t want[N];
        const int how = c % 3, parts = how == 2 ? 2 : 1, also = c / 9 % 4; const bool only = c / 36;
        find_term_t a[8]; int k = 0;
        a[k++] = l[c / 3 % 3];
        if (also == 1) a[k++] = term(FK_PLAYS, NULL);
        if (also == 2) a[k++] = term(FK_ADDED, NULL);
        if (also == 3) a[k++] = term(FK_FORMAT, "FLAC");
        memset(had, 0, sizeof had);
        const uint32_t m = slowly(f, a, k, BY[how], parts, !only && how != 1, had, want, 0);
        for (int i = 0; i < parts; i++) a[k + i] = term(BY[how][i], NULL);
        id = finder_order(f, a, k + parts, only, &n); OK(id && n && n == m && !memcmp(id, want, n * sizeof *id)); free(id);
      }
      finder_drop(l, 2); }

    /* ---- folders, a layer at a time: each song is in one of them, or loose beside them */
    { find_head_t *a = finder_heads(f, NULL, 0, FK_PATH, &n), *b, *c; uint32_t bn, cn; OK(a && n == 1 && !strcmp(a[0].term.text, "\x1dsdcard") && a[0].songs == N && finder_finer(&a[0].term));
      b = finder_inner(f, &a[0].term, 1, &bn); OK(b && bn == 1 && !strcmp(b[0].term.text, "\x1dsdcard/Music")); finder_heads_free(b, bn);
      t[0] = term(FK_PATH, "\x1dsdcard/Music"); b = finder_inner(f, t, 1, &bn); OK(b && bn == 3 && finder_worth(b, bn) && !strcmp(b[0].term.text, "\x1dsdcard/Music/My Compilations") && b[0].songs == 60 && b[1].songs == 40 && b[2].songs == N - 100 && b[2].song == FIRST + 100);
      finder_name(&b[2].term, p, sizeof p); OK(!strcmp(p, "Bands")); finder_says(&b[2].term, p, sizeof p); OK(!strcmp(p, "In sdcard/Music")); finder_heads_free(a, n);
      c = finder_inner(f, &b[2].term, 1, &cn); OK(c && cn == 5 && !strcmp(c[0].term.text, "\x1dsdcard/Music/Bands/Set 0") && c[0].songs == 300 && c[1].songs == 500 && !strcmp(c[4].term.text, "\x1dsdcard/Music/Bands/") && c[4].songs == 100 && c[4].song == FIRST + 100 && !finder_finer(&c[4].term));
      finder_name(&c[4].term, p, sizeof p); OK(!strcmp(p, "Not in a folder"));
      for (uint32_t i = 0; i < cn; i++) { uint32_t m; id = finder_songs(f, &c[i].term, 1, &m); OK(id && m == c[i].songs && id[0] == c[i].song); for (uint32_t k = 0; k < m; k++) OK(finder_under(f, c, cn, id[k]) == (int)i); free(id); }
      OK(finder_under(f, c, cn, FIRST + 5) == -1);
      { char w[200]; find_term_t r[FIND_TERMS]; OK(finder_write(&c[4].term, 1, w, sizeof w) && finder_read(w, r) == 1 && finder_same(r, &c[4].term)); finder_drop(r, 1); }
      finder_heads_free(b, bn); finder_heads_free(c, cn);
      /* Set 1 only: a folder that begins with the same name isn't it; nothing in Disc 0 is in a folder, so that is no heading */
      t[0] = term(FK_PATH, "\x1dsdcard/Music/Bands/Set"); id = finder_songs(f, t, 1, &n); OK(!n); free(id);
      t[0] = term(FK_PATH, "\x1dsdcard/Music/Bands/Set 1/Disc 0"); b = finder_inner(f, t, 1, &bn); OK(b && bn == 1 && b[0].songs == 250 && !finder_worth(b, bn)); finder_heads_free(b, bn);
      /* played as they are shown: the folders first and then the loose ones, each song once. The same as asking heading by heading, which is done when albums are in the folders */
      t[0] = term(FK_PATH, NULL); id = finder_order(f, t, 1, false, &n); OK(id && n == N && id[0] == FIRST && id[100] == FIRST + 200 && id[N - 1] == FIRST + 199); { static uint8_t had[N]; for (uint32_t i = 0; i < n; i++) OK(!had[id[i] - FIRST]++); } free(id);
      t[1] = term(FK_ALBUM, NULL); id = finder_order(f, t, 2, false, &n); OK(id && n == N); free(id);
      t[0] = term(FK_PATH, "\x1dsdcard/Music/Bands"); t[1] = (find_term_t){ FK_PATH, true, NULL }; id = finder_order(f, t, 2, false, &n); OK(id && n == N - 100 && id[0] == FIRST + 200 && id[n - 1] == FIRST + 199); free(id);
      /* with a filter only what fits is counted, and what fits best brings its folder first */
      t[0] = term(FK_MOOD, "Sad"); a = finder_heads(f, t, 1, FK_PATH, &n); id = finder_songs(f, t, 1, &bn); OK(a && n == 1 && id && a[0].songs == bn && a[0].song == id[0]); free(id); finder_heads_free(a, n); }

    /* ---- parts: the first and third are sad, the second isn't */
    int parts; bool asked; t[0] = term(FK_MOOD, "Sad"); right = 0;
    for (int k = 0; k < 20; k++) { find_part_t *q = finder_parts(f, FIRST + (uint32_t)k, t, 1, &parts, &asked); OK(q && parts == 3 && asked && q[0].fits == q[2].fits && (q[0].fits || q[1].fits)); right += q[0].fits && !q[1].fits; free(q); } OK(right > 15);
    t[0] = term(FK_ARTIST, "Band 00"); find_part_t *q = finder_parts(f, FIRST, t, 1, &parts, &asked); OK(q && !asked && q[1].fits); free(q);
    { char a[4], u[4]; const struct { songparts_part_t p; const char *a, *u; } E[] = { { { .letter = 0 }, "A", "" }, { { .letter = 1, .form = 1 }, "B", "'" }, { { .letter = 0, .form = 2 }, "A", "''" }, { { .letter = 0, .form = 3 }, "A", "3" }, { { .letter = 26 }, "27", "" } };
      for (size_t i = 0; i < sizeof E / sizeof *E; i++) { finder_letter(&E[i].p, a, u); OK(!strcmp(a, E[i].a) && !strcmp(u, E[i].u)); } }

    /* ---- what sounds like something */
    OK(finder_like(&t[0], FIRST + 7, -1)); id = finder_songs(f, t, 1, &n); OK(id && n >= 300 && of_kind(id, 100, s_sad) > 95); for (uint32_t i = 0; i < n; i++) OK(id[i] != FIRST + 7); free(id); finder_name(&t[0], p, sizeof p); OK(!strcmp(p, "Like Song 7")); finder_drop(t, 1);
    OK(finder_like(&t[0], FIRST + 250, 0)); id = finder_songs(f, t, 1, &n); OK(id && of_kind(id, 100, s_bells) > 95 && id[0] == FIRST + 250); q = finder_parts(f, id[3], t, 1, &parts, &asked); OK(q && asked && q[0].fits && !q[1].fits && q[2].fits); free(q); free(id); finder_drop(t, 1);
    /* an artist of two styles brings both, not something in between; and isn't among them */
    { const find_term_t who = term(FK_ARTIST, "Band 20"); OK(finder_near(&t[0], &who)); }
    id = finder_songs(f, t, 1, &n); OK(id); const uint32_t a = of_kind(id, 60, s_sad), b = of_kind(id, 60, s_talk); printf("like an artist of two styles: %u of one and %u of the other among 60\n", a, b); OK(a > 20 && b > 20); for (uint32_t i = 0; i < n; i++) OK((id[i] - FIRST) / 20 != 20); free(id);
    h = finder_heads(f, t, 1, FK_ARTIST, &n); OK(h && n > 20); int one = 0, two = 0; for (int i = 0; i < 12; i++) { one += like((int)h[i].song - FIRST) == s_sad; two += like((int)h[i].song - FIRST) == s_talk; } OK(one > 3 && two > 3); finder_heads_free(h, n); finder_drop(t, 1);

    places(argv[1]);
    /* ---- what it is like */
    find_term_t *w = finder_about(f, FIRST + 7, NULL, 0, &n); OK(w && n > 2 && w[0].kind == FK_ARTIST && w[1].kind == FK_GENRE); in = false; for (uint32_t i = 0; i < n; i++) in |= w[i].kind == FK_MOOD && !strcmp(w[i].text, "Sad"); OK(in); finder_drop(w, (int)n); free(w);
    t[0] = term(FK_ARTIST, "Band 12"); w = finder_about(f, LIB_NONE, t, 1, &n); OK(w && n && !strcmp(w[0].text, "Trip Hop")); in = false; for (uint32_t i = 0; i < n; i++) in |= w[i].kind == FK_INSTRUMENT && !strcmp(w[i].text, "Percussion/Bells"); OK(in); finder_drop(w, (int)n); free(w);

    /* ---- what can be chosen */
    find_value_t *v = finder_values(f, NULL, 0, FK_ARTIST, "band 1", &n); OK(v && n == 10 && v[0].songs == 20); finder_values_free(v, n);
    v = finder_values(f, NULL, 0, FK_TITLE, "midnight 100", &n); OK(v && n == 2 && !strcmp(v[0].value, "Midnight 100") && v[0].song == FIRST + 100 && v[1].song == FIRST + 1000); finder_values_free(v, n);      /* the very name first */
    v = finder_values(f, NULL, 0, FK_TITLE, "ong 1", &n); OK(!v || !n || strstr(v[0].value, "ong")); finder_values_free(v, n);
    v = finder_values(f, NULL, 0, FK_TITLE, "song", &n); OK(v && n == TITLES_MOST); finder_values_free(v, n);
    v = finder_values(f, NULL, 0, FK_TITLE, "", &n); OK(!n); finder_values_free(v, n);
    v = finder_values(f, NULL, 0, FK_ARTIST, "lamps", &n); OK(v && n == 1 && !strcmp(v[0].value, "The Lamps")); finder_values_free(v, n);
    v = finder_values(f, NULL, 0, FK_GENRE, NULL, &n); OK(v && n == 4 && !strcmp(v[0].value, "Polka")); finder_values_free(v, n);
    v = finder_values(f, NULL, 0, FK_INSTRUMENT, NULL, &n); OK(v && n == 23); finder_values_free(v, n);

    /* ---- a set as text, and back */
    char s[700]; t[0] = term(FK_MOOD, "Dreamy\x1f" "Calm/Mellow"); t[1] = term(FK_ALBUM, "50% = |A;B|\x1d" "!Who~"); t[2] = term(FK_STYLE, "Rock"); t[2].other = true; t[3] = term(FK_ARTIST, NULL); t[4] = term(FK_PLAYS, NULL);
    OK(finder_write(t, 5, s, sizeof s)); find_term_t back[FIND_TERMS]; OK(finder_read(s, back) == 5); for (int i = 0; i < 5; i++) OK(finder_same(&t[i], &back[i])); for (const char *c = s; *c; c++) OK((uint8_t)*c >= ' '); finder_drop(back, 5);
    OK(!finder_write(t, 5, s, 40) && !finder_read("Mood=Sad;Smell=Roses", back) && !finder_read("Like", back) && finder_read("", back) == 0);
    finder_name(&t[0], p, sizeof p); OK(!strcmp(p, "Dreamy or Mellow | Calm")); finder_name(&t[3], p, sizeof p); OK(!strcmp(p, "By artist"));
    for (int k = 0; k < FK_CHOICES; k++) { const find_term_t by = { (uint8_t)k, false, NULL }; finder_says(&by, p, sizeof p); OK(!*p == (k == FK_TITLE)); }
    finder_says(&t[2], p, sizeof p); OK(!strcmp(p, "Everything that is none of these: Rock")); finder_says(&t[0], p, sizeof p); OK(strstr(p, "Mellow | Calm: Relaxed")); finder_says(&t[4], p, 10); OK(strlen(p) == 9);

    /* ---- nobody waits for it any more: no answer, and the next one is right */
    OK(finder_like(&t[0], FIRST + 9, -1)); s_left = 5; finder_on(f, few, NULL); id = finder_songs(f, t, 1, &n); OK(!id && !n); finder_on(f, NULL, NULL); id = finder_songs(f, t, 1, &n); OK(id && n >= 300); free(id); finder_drop(t, 1);
    f = kept(f, argv[1]);
    f = kept_best(f, argv[1]);
    /* the tables were made anew meanwhile */
    s_title[0][0] = 0; snprintf(p, sizeof p, "%s/Tables/fits.grid", argv[1]); remove(p); t[0] = term(FK_TEMPO, "Slow"); id = finder_songs(f, t, 1, &n); OK(!id && finder_old(f));
    finder_close(f); sounds_close(); printf("finder: OK\n"); return 0;
}
