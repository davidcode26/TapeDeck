/* Songs on a card, some of them there more than once: the real library, printer and file of prints:  test_printer  (its folder is TD_ROOT) */
#include "lib/history.h"
#include "lib/library.h"
#include "songs_files.h"
#include "lib/prints.h"
#include "songid/song_id.h"
#define AUDIOPRINTS_OLD_PRINTS                /* still in use here, knowingly: audioprints/old.h */
#include "audioprints/tones.h"
#include "rec/recorder.h"
#include "audiofiles/wav_file.h"
#include "work/printer.h"
#include "work/render.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool s_ready;                        /* the lists of the other decks are read */
bool decks_ready(void) { return s_ready; }
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#define RATE 16000

static double s_f[20][3][400];
static uint32_t s_seed; static double chance(void) { s_seed = s_seed * 1664525u + 1013904223u; return s_seed / 4294967296.0; }

/* song `which`: `gap` seconds of silence and then the music, `loud` as loud, `fast` times as fast, with a little noise */
static void make(const char *rel, int which, double gap, double secs, double loud, double fast, const char *title, const char *artist, const char *album, const char *from)
{
    char p[600], c[1300];
    snprintf(p, sizeof p, "%s/%s", TD_LIB_DIR, rel);
    snprintf(c, sizeof c, "mkdir -p \"$(dirname '%s')\"", p); CHECK(!system(c));
    const wav_fmt_t f = { .rate = RATE, .channels = 1, .bits = 16 };
    const rec_tags_t g = { .title = title, .artist = artist, .album = album, .encoder = from ? "Tape Deck 0.2" : "Another", .from = from, .source = from ? "Zoom" : NULL };
    wav_writer_t *w = wav_open(p, &f); CHECK(w);
    static int16_t b[RATE];
    const size_t all = (size_t)((gap + secs) * RATE);
    for (size_t at = 0; at < all; ) {
        size_t n = 0;
        for (; n < RATE && at < all; n++, at++) {
            const double t = ((double)at / RATE - gap) * fast, beat = 0.25 + which % 7 * 0.03;
            double x = 0;
            if (t >= 0) for (int v = 0; v < 3; v++) for (int h = 1; h < 4; h++) x += sin(6.283185307 * fmod(s_f[which][v][(int)(t / beat / (v + 1)) % 400] * h * t, 1)) / h;
            b[n] = (int16_t)(x * 2500 * loud + (chance() - 0.5) * 60);
        }
        CHECK(wav_write(w, b, n * 2) == 0);
    }
    CHECK(wav_close(w, &g) == 0);
}

/* instead of the decoders: these files are WAV. render_print itself is tried in test_jobs */
static uint8_t *s_out; static int s_have, s_cap, s_made;
static void keep(void *a, uint32_t n, const float v[TONES]) { (void)a; if (n % TONES_STEP || (int)(n / TONES_STEP) >= s_cap) return; print_pack(v, s_out + n / TONES_STEP * PRINT_STEP); s_have = (int)(n / TONES_STEP) + 1; }
rn_result_t render_print(const char *in, uint8_t *steps, int cap, int *n, rn_tick_t tick, void *ctx)
{
    static int16_t b[8000];
    FILE *f = fopen(in, "rb"); CHECK(f);
    fseek(f, 44, SEEK_SET);
    tones_t *t = tones_create(RATE, 1, keep, NULL); CHECK(t);
    s_out = steps; s_cap = cap; s_have = 0; *n = 0;
    rn_result_t r = strstr(in, "broken") ? RN_ERR_CODEC : RN_OK;
    for (size_t k; r == RN_OK && (k = fread(b, 2, 8000, f)); tones_feed(t, b, k)) if (!tick(ctx, 0)) r = RN_STOPPED;
    fclose(f); tones_destroy(t);
    if (r == RN_OK) { *n = s_have; s_made++; }
    return r;
}

static int s_go;                            /* asked that often it says yes; -1: always */
static bool on(void *c) { (void)c; return s_go < 0 || s_go-- > 0; }
static void work(void) { s_go = -1; for (int i = 0; printer_work(on, NULL); i++) CHECK(i < 200); }
static uint32_t id(const char *rel) { char p[600]; snprintf(p, sizeof p, "%s/%s", TD_LIB_DIR, rel); const uint32_t i = library_find(p); if (i == LIB_NONE) { fprintf(stderr, "%s?\n", rel); exit(1); } return i; }
static lib_track_t *get(const char *rel) { static lib_track_t t[2]; static int k; k ^= 1; CHECK(library_get(id(rel), &t[k])); return &t[k]; }
static uint64_t fid(const char *rel) { char t[SONG_ID_TEXT], f[FILE_ID_TEXT], p[600]; snprintf(p, sizeof p, "%s/%s", TD_LIB_DIR, rel); library_ids(p, t, f); return strtoull(f, NULL, 16); }
static bool one(const char *a, const char *b)
{
    char ta[SONG_ID_TEXT], tb[SONG_ID_TEXT], f[FILE_ID_TEXT], p[600];
    snprintf(p, sizeof p, "%s/%s", TD_LIB_DIR, a); library_ids(p, ta, f);
    snprintf(p, sizeof p, "%s/%s", TD_LIB_DIR, b); library_ids(p, tb, f);
    return !strcmp(ta, tb);
}
static uint32_t on_album(const char *name)
{
    lib_shelf_t s; uint32_t n = 0, k;
    CHECK(library_shelf_shown(LIB_BY_ALBUM, &s));
    for (uint32_t i = 0; i < s.ng; i++) if (!strcmp(library_shelf_name(&s, i, LIB_ROOM), name)) { library_shelf_songs(&s, i, &k); n += k; }
    library_shelf_free(&s);
    return n;
}
static uint32_t songs(void) { lib_shelf_t s; CHECK(library_shelf_shown(LIB_BY_SONG, &s)); const uint32_t n = s.n; library_shelf_free(&s); return n; }

/* 13 files, 8 songs: what is a copy is one song and still on its album */
static void as_wanted(void)
{
    CHECK(one("a/1.wav", "b/2.wav") && one("a/1.wav", "c/9.wav") && one("a/3.wav", "b/3.wav"));
    CHECK(!one("a/1.wav", "a/live.wav") && !one("a/1.wav", "m/me.wav") && !one("a/1.wav", "a/1 (edited).wav") && !one("a/1.wav", "a/cut.wav") && !one("a/1.wav", "a/2.wav") && !one("a/2.wav", "b/1.wav"));
    CHECK(library_count() == 13 && songs() == 10);
    CHECK(on_album("First") == 5 && on_album("Best Of") == 3 && on_album("Sampler") == 2);
    uint32_t q[32], n = library_queue(q, 32, false, 0, LIB_NONE); CHECK(n == 13);          /* in order: whole albums */
    CHECK(library_queue(q, 32, true, 5, LIB_NONE) == 10);
}

static void start(void) { char i[600]; snprintf(i, sizeof i, "%s/index.bin", TD_ROOT); CHECK(library_init_at(TD_LIB_DIR, i) == 0); }
int main(void)
{
    char c[700];
    snprintf(c, sizeof c, "rm -rf '%s'; mkdir -p '%s/Sync'", TD_ROOT, TD_ROOT); CHECK(!system(c));
    snprintf(c, sizeof c, "%s/device.txt", TD_ROOT); { FILE *f = fopen(c, "wb"); CHECK(f && fputs("kitchen-3f2a\n", f) >= 0 && !fclose(f)); }
    for (int s = 0; s < 20; s++) { s_seed = (uint32_t)s * 7919 + 1; for (int n = 0; n < 400; n++) for (int v = 0; v < 3; v++) s_f[s][v][n] = 220 * pow(2, v + chance()); }
    make("a/1.wav", 1, 0, 75, 1, 1, "One", "The Band", "First", NULL);
    make("a/2.wav", 2, 0, 75, 1, 1, "Two", "The Band", "First", NULL);
    make("a/3.wav", 3, 0, 90, 1, 1, "Three", "The Band", "First", NULL);
    make("a/live.wav", 1, 0, 75, 1, 1.03, "One (live)", "The Band", "First", NULL);          /* 3 % faster */
    make("a/cut.wav", 1, 0, 40, 1, 1, "One, cut", "The Band", "First", NULL);
    make("b/1.wav", 4, 0, 75, 1, 1, "Four", "Somebody", "Best Of", NULL);
    make("b/2.wav", 1, 1.3, 75, 0.4, 1, "One - remastered", "The Band", "Best Of", NULL);     /* silence before it, quieter, another name */
    make("b/3.wav", 3, 0, 87, 0.8, 1, "Three!", "The Band", "Best Of", NULL);                 /* faded out sooner */
    make("m/me.wav", 1, 0, 75, 1, 1, "Rehearsal", "Me", "Tape 01", "live");                  /* the deck's own recording of the same */
    make("a/1 (edited).wav", 1, 0, 75, 1, 1, "One (edited)", "The Band", "Tape 02", "radio");
    make("x/broken.wav", 5, 0, 75, 1, 1, "Broken", "Nobody", "", NULL);
    start(); CHECK(library_scan(NULL) == 0 && library_count() == 11 && songs() == 11);

    /* a message in the middle of a song: begun again later, and nothing is half done */
    uint32_t done, all; CHECK(!printer_count(&done, &all));
    s_go = 3; CHECK(printer_work(on, NULL) && !s_made && !prints_count()); s_go = 0; CHECK(printer_work(on, NULL) && !prints_count());
    /* both were heard before anyone knew */
    char p1[600], p2[600]; snprintf(p1, sizeof p1, "%s/a/1.wav", TD_LIB_DIR); snprintf(p2, sizeof p2, "%s/b/2.wav", TD_LIB_DIR);
    char t1[SONG_ID_TEXT], f1[FILE_ID_TEXT], t2[SONG_ID_TEXT], f2[FILE_ID_TEXT];
    library_ids(p1, t1, f1); library_ids(p2, t2, f2);
    library_heard(p1, t1, "", "", 5); library_heard(p1, t1, "", "", 6); library_heard(p2, t2, "", "", 9);
    work();
    CHECK(prints_count() == 11 && s_made == 10 && get("a/1.wav")->plays == 3 && get("b/2.wav")->plays == 3 && !get("a/live.wav")->plays);
    CHECK(printer_count(&done, &all) && done == 11 && all == 11);
    CHECK(!printer_work(on, NULL) && s_made == 10);         /* nothing left, and the broken one isn't tried again */

    /* songs come while it is on */
    make("c/9.wav", 1, 0.4, 75, 0.7, 1, "Untitled", "", "Sampler", NULL); make("c/8.wav", 6, 0, 75, 1, 1, "Eight", "Else", "Sampler", NULL);
    CHECK(library_scan(NULL) == 0 && printer_work(on, NULL) && printer_count(&done, &all) && done == 11 && all == 13);
    work(); CHECK(s_made == 12 && prints_count() == 13); as_wanted(); CHECK(get("c/9.wav")->plays == 3);
    print_info_t q; CHECK(prints_get(prints_find(fid("c/9.wav"), get("c/9.wav")->duration_ms), &q) && q.twin && q.steps > 150);

    /* after a start; with the index gone; */
    start(); CHECK(library_scan(NULL) == 0); as_wanted();
    /* that two are one is a pair in a file of its own, and no file's row was written anew for it */
    { char sp[700]; struct stat st; snprintf(c, sizeof c, "%s/index.bin", TD_ROOT); CHECK(!stat(songs_file(c, "same.notes", sp, sizeof sp), &st) && st.st_size >= 56 && st.st_size % 56 == 0); }
    snprintf(c, sizeof c, "%s/index.bin", TD_ROOT); songs_forget(c); start(); CHECK(library_scan(NULL) == 0); as_wanted();

    /* prints of songs that aren't there are thrown away, but not before everybody has been asked: the start of an app emptied the file */
    static uint8_t steps[20 * PRINT_STEP];
    const uint32_t ours = prints_count();
    for (uint64_t i = 1; i <= 60; i++) CHECK(prints_add(i, 9600, 0, steps, 20));
    work(); CHECK(prints_count() == ours + 60);                                           /* another deck may have them */
    char away[600]; snprintf(away, sizeof away, "%s.away", TD_LIB_DIR);
    songs_forget(c); CHECK(!rename(TD_LIB_DIR, away)); { char i[600]; snprintf(i, sizeof i, "%s/index.bin", TD_ROOT); library_init_at(TD_LIB_DIR, i); }
    s_ready = true; CHECK(!library_count()); work(); CHECK(prints_count() == ours + 60);  /* the card wasn't read */
    rmdir(TD_LIB_DIR); CHECK(!rename(away, TD_LIB_DIR) && library_scan(NULL) == 0);
    work(); CHECK(prints_count() == 13 && prints_find(1, 9600) == PRINTS_NONE);
    as_wanted(); CHECK(prints_find(fid("c/9.wav"), get("c/9.wav")->duration_ms) != PRINTS_NONE);
    puts("printer: OK");
    return 0;
}
