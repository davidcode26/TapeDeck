/* What songs sound like, kept by several devices, and the tables of which songs fit which tags: new songs, other genres, songs that went, a record
 * cut short by the power, damaged files. The songs are made of the tags' own directions, so what they should fit is known */
#include "shape.h"
#include "lib/fits.h"
#include "lib/library.h"
#include "lib/sounds.h"
#include "soundcategories/tags.h"
#include "songparts/record.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- the library: files 1 … s_songs, ids from 100 on */
enum { MOST = 6000 };
static int s_songs; static bool s_gone[MOST + 1]; static const char *s_genre[MOST + 1];
static uint64_t file_of(int k) { return 0x9e3779b97f4a7c15ull * (uint64_t)k; }
uint32_t library_next_file(uint32_t from, uint64_t *file, uint32_t *ms) { for (int k = from < 100 ? 1 : (int)from - 99; k <= s_songs; k++) if (!s_gone[k]) { *file = file_of(k); *ms = 200000 + (uint32_t)k; return (uint32_t)k + 99; } return LIB_NONE; }
const char *library_text(uint32_t id, lib_text_t what) { return what == LIB_GENRE && s_genre[id - 99] ? s_genre[id - 99] : ""; }
uint64_t library_song_key(uint32_t id) { return file_of((int)id - 99); }                       /* one file each */
static uint64_t s_was, s_is; uint64_t library_song_now(uint64_t key) { return key == s_was ? s_is : key; }      /* two that turned out to be one */
/* and those that another deck of the group has: files LENT + 1 … LENT + s_lent */
enum { LENT = 5000 }; static int s_lent;
uint32_t library_lent_next(uint32_t from, uint64_t *file, uint32_t *ms) { const int k = from < LENT + 100 ? LENT + 1 : (int)from - 99; if (k > LENT + s_lent) return LIB_NONE; *file = file_of(k); *ms = 200000 + (uint32_t)k; return (uint32_t)k + 99; }
uint32_t library_of_file(uint64_t file) { for (int k = 1; k <= LENT + s_lent; k++) if ((k <= s_songs || k > LENT) && file_of(k) == file) return s_gone[k] ? LIB_NONE : (uint32_t)k + 99; return LIB_NONE; }
void library_of_files(const uint64_t *f, uint32_t n, uint32_t *id) { for (uint32_t i = 0; i < n; i++) { OK(!i || f[i] >= f[i - 1]); id[i] = library_of_file(f[i]); } }

static uint32_t s_seed = 5; static float chance(void) { s_seed = s_seed * 1664525u + 1013904223u; return (float)(s_seed >> 8) / 8388608.f - 1; }
static int s_sad, s_bells, s_rock;
/* one or two sounds, most of it the one that is wanted. like: a tag, -1 for none */
static uint8_t *record(int like, size_t *size)
{
    float x[2][SONGPARTS_SOUND];
    for (int i = 0; i < SONGPARTS_SOUND; i++) { x[0][i] = 40 * chance(); x[1][i] = 40 * chance(); if (like >= 0) x[0][i] += .8f * (float)TAG_WAY[TAG_RULE[like].way][i]; }
    const songparts_part_t p[2] = { { .from = 0, .to = 150 }, { .from = 150, .to = 200, .letter = 1 } };
    uint8_t *r = songparts_record_make(TAG_MODEL, p, (int[]){ 0, 1 }, 2, x[0], 2, size);
    OK(r && songparts_record_ok(r, *size));
    return r;
}
static int kind_of(int k) { return k % 10 == 3 ? s_sad : k % 10 == 7 ? s_bells : -1; }
static void hear(int from, int to) { for (int k = from; k <= to; k++) { size_t n; uint8_t *r = record(kind_of(k), &n); OK(sounds_add(file_of(k), 200000 + (uint32_t)k, TAG_MODEL, r, n)); free(r); } }

static int s_left = -1; static bool on(void *ctx) { (void)ctx; return s_left < 0 || s_left-- > 0; }
static uint32_t find(int tag, uint32_t *of_kind) { uint32_t n; fits_hit_t *h = fits_find(&tag, 1, &n); OK(h); *of_kind = 0; for (uint32_t i = 0; i < n; i++) { *of_kind += kind_of((int)h[i].id - 99) == tag; OK(!i || h[i].like <= h[i - 1].like); } free(h); return n; }
static bool among(int tag, int k) { uint32_t n; bool is = false; fits_hit_t *h = fits_find(&tag, 1, &n); OK(h); for (uint32_t i = 0; i < n; i++) is |= h[i].id == (uint32_t)k + 99; free(h); return is; }
static char s_at[200]; static const char *at(int d, const char *f) { static char p[4][300]; static int i; i = (i + 1) % 4; snprintf(p[i], sizeof *p, "%s/%d%s", s_at, d, f); return p[i]; }
static long size_of(const char *p) { struct stat st; return stat(p, &st) ? -1 : (long)st.st_size; }
static void scribble(const char *p, long where, const char *what, size_t n) { FILE *f = fopen(p, "r+b"); OK(f); OK(!fseek(f, where, where < 0 ? SEEK_END : SEEK_SET)); OK(fwrite(what, 1, n, f) == n); OK(!fclose(f)); }

int main(int argc, char **argv)
{
    OK(argc == 2); snprintf(s_at, sizeof s_at, "%s", argv[1]);
    for (int d = 0; d < 2; d++) { mkdir(at(d, ""), 0775); mkdir(at(d, "/Tables"), 0775); FILE *f = fopen(at(d, "/device.txt"), "wb"); OK(f); fprintf(f, "dev-%d\n", d); fclose(f); }
    s_sad = tags_find("Mood/Sad"); s_bells = tags_find("Instrument/Percussion/Bells"); s_rock = tags_find("Style/Rock"); OK(s_sad >= 0 && s_bells >= 0 && s_rock >= 0 && tags_find("Mood/Purple") < 0 && !tags_path(TAGS));

    /* ---- the records */
    OK(sounds_open(at(0, ""))); OK(!sounds_count()); hear(1, 20); OK(sounds_count() == 20);
    bool none; size_t n, m; uint8_t *r, *q = record(s_sad, &n);
    OK(sounds_add(77, 5, TAG_MODEL, NULL, 0) && sounds_has(77, TAG_MODEL, &none) && none && !sounds_get(77, TAG_MODEL) && !sounds_has(77, TAG_MODEL + 1, NULL));
    OK(sounds_add(file_of(4), 200004, TAG_MODEL, q, n)); r = sounds_get(file_of(4), TAG_MODEL); OK(r && !memcmp(r, q, n)); free(r); OK(sounds_count() == 21);      /* the later one */
    OK(!sounds_add(1, 1, TAG_MODEL, q, n - 1));                                        /* no record */
    sounds_close(); OK(sounds_open(at(0, "")) && sounds_count() == 21); r = sounds_get(file_of(4), TAG_MODEL); OK(r && !memcmp(r, q, n)); free(r); OK(sounds_has(77, TAG_MODEL, &none) && none); sounds_close();
    /* the power goes while one is written: after any number of bytes. The ones before and after it stay */
    const long whole = size_of(at(0, "/Sync/dev-0/sounds.rec"));
    {   /* the one that says there was nothing to be heard in song 77, as other devices know it: a head of 32 bytes, and nothing after it */
        static const uint8_t was[] = { 'S', 'N', 'D', '2', 5, 0, 0, 0, 77, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, TAG_MODEL & 255, TAG_MODEL >> 8, 0, 0 };
        FILE *f = fopen(at(0, "/Sync/dev-0/sounds.rec"), "rb"); OK(f); uint8_t *b = malloc((size_t)whole); OK(fread(b, 1, (size_t)whole, f) == (size_t)whole); fclose(f);
        bool is = false; for (long i = 0; i + 32 <= whole; i++) is |= !memcmp(b + i, was, sizeof was); OK(is); OK(!memcmp(b, "SND2", 4)); free(b);
    }
    for (long cut = whole + 1; cut < whole + 32 + (long)n; cut += cut < whole + 40 ? 1 : 97) {
        OK(sounds_open(at(0, "")) && sounds_add(500, 1, TAG_MODEL, q, n)); sounds_close(); OK(!truncate(at(0, "/Sync/dev-0/sounds.rec"), cut));
        OK(sounds_open(at(0, "")) && sounds_count() == 21 && !sounds_has(500, TAG_MODEL, NULL)); OK(sounds_add(501, 1, TAG_MODEL, q, n) && sounds_add(502, 1, TAG_MODEL, q, n)); sounds_close();
        OK(sounds_open(at(0, ""))); OK(sounds_count() == 23); r = sounds_get(501, TAG_MODEL); OK(r && !memcmp(r, q, n)); free(r); r = sounds_get(file_of(4), TAG_MODEL); OK(r); free(r); sounds_close(); OK(!truncate(at(0, "/Sync/dev-0/sounds.rec"), whole));
    }
    /* another device's come along; this one's own count more than theirs, and any more than none */
    OK(sounds_open(at(1, ""))); OK(sounds_add(77, 5, TAG_MODEL, q, n) && sounds_add(78, 5, TAG_MODEL, q, n)); uint8_t *o = record(-1, &m); OK(sounds_add(file_of(4), 200004, TAG_MODEL, o, m)); sounds_close();
    char c[900]; snprintf(c, sizeof c, "cp -r '%s' '%s'", at(1, "/Sync/dev-1"), at(0, "/Sync/")); OK(!system(c));
    OK(sounds_open(at(0, "")) && sounds_count() == 22 && sounds_has(77, TAG_MODEL, &none) && !none); r = sounds_get(file_of(4), TAG_MODEL); OK(r && !memcmp(r, q, n)); free(r); r = sounds_get(78, TAG_MODEL); OK(r); free(r);
    /* who listens: the same list on both, each at its own place; and what the others have, in bytes */
    { uint64_t w[2][SOUNDS_DEVICES]; int me[2]; OK(sounds_devices(w[0], &me[0]) == 2); OK(sounds_others(at(0, "")) == (uint64_t)size_of(at(1, "/Sync/dev-1/sounds.rec"))); sounds_close();
      snprintf(c, sizeof c, "cp -r '%s' '%s'", at(0, "/Sync/dev-0"), at(1, "/Sync/")); OK(!system(c)); OK(sounds_open(at(1, "")) && sounds_devices(w[1], &me[1]) == 2 && me[0] + me[1] == 1 && w[0][0] == w[1][0] && w[0][1] == w[1][1] && w[0][0] < w[0][1]); sounds_close(); }
    /* two songs turned out to be one: what is known of the one is known of the other */
    s_was = 78; s_is = 4711; OK(sounds_open(at(0, "")) && sounds_count() == 22 && !sounds_has(78, TAG_MODEL, NULL)); r = sounds_get(4711, TAG_MODEL); OK(r && !memcmp(r, q, n)); free(r); sounds_close(); s_was = 0; OK(sounds_open(at(0, "")));
    /* damaged in the middle: that one isn't given out */
    scribble(at(0, "/Sync/dev-1/sounds.rec"), -200, "xyz", 3); r = sounds_get(file_of(4), TAG_MODEL); OK(r); free(r); sounds_close();
    free(q); free(o); snprintf(c, sizeof c, "rm -r '%s'", at(0, "/Sync")); OK(!system(c));

    /* ---- the tables */
    fits_init(at(0, "")); OK(sounds_open(at(0, ""))); uint32_t all, good; OK(!fits_find(&s_sad, 1, &all));
    s_songs = 100; OK(fits_update(on, NULL) && !fits_count()); hear(1, 100); OK(fits_update(on, NULL) && fits_count() == 100);
    s_songs = 3000; hear(101, 3000); s_left = 120; OK(!fits_update(on, NULL)); s_left = -1; OK(fits_count() == 100 && fits_update(on, NULL) && fits_count() == 3000);
    all = find(s_sad, &good); printf("sad: %u, of them really %u of 300\n", all, good); OK(good > 290 && all < 330);
    all = find(s_bells, &good); printf("bells: %u, really %u of 300\n", all, good); OK(good > 290 && all < 330 && among(tags_find("Instrument/Percussion"), 7));       /* bells are percussion */
    { const int two[2] = { s_sad, s_bells }; fits_hit_t *h = fits_find(two, 2, &all); OK(h && all < 60); free(h); }
    /* nothing new: nothing is written */
    const long big = size_of(at(0, "/Tables/fits.grid")); OK(size_of(at(0, "/Tables/fits-new.grid")) < 0 && fits_update(on, NULL) && size_of(at(0, "/Tables/fits-new.grid")) < 0);
    /* some new ones, another genre, and one that went: beside it */
    s_songs = 3040; hear(3001, 3040); OK(!among(s_rock, 11)); s_genre[11] = "Hard Rock"; s_gone[13] = true; OK(among(s_sad, 23) && fits_update(on, NULL) && fits_count() == 3039);
    OK(size_of(at(0, "/Tables/fits.grid")) == big && size_of(at(0, "/Tables/fits-new.grid")) > 0 && among(s_rock, 11) && !among(s_sad, 13) && among(s_sad, 3033) && among(s_sad, 23)); s_genre[11] = NULL; OK(fits_update(on, NULL) && !among(s_rock, 11));
    { fits_hit_t *h = fits_find(&s_sad, 1, &all); OK(h); for (uint32_t i = 0; i < all; i++) for (uint32_t k = 0; k < i; k++) OK(h[i].id != h[k].id); free(h); }
    /* many: all of it anew */
    s_songs = 3600; hear(3041, 3600); OK(fits_update(on, NULL) && fits_count() == 3599 && size_of(at(0, "/Tables/fits.grid")) > big && size_of(at(0, "/Tables/fits-new.grid")) < 0 && !among(s_sad, 13));
    /* damaged, or gone: made again */
    scribble(at(0, "/Tables/fits.grid"), 3, "????", 4); OK(!fits_find(&s_sad, 1, &all)); OK(fits_update(on, NULL) && among(s_sad, 23)); remove(at(0, "/Tables/fits.grid")); OK(fits_update(on, NULL) && among(s_sad, 23) && fits_count() == 3599);
    /* the songs of another deck of the group are in the tables as well, once they have a record; and out of them when that deck's songs are gone */
    s_lent = 20; OK(fits_update(on, NULL) && fits_count() == 3599 && !among(s_sad, LENT + 3)); hear(LENT + 1, LENT + 20);
    OK(fits_update(on, NULL) && fits_count() == 3619 && among(s_sad, LENT + 3) && among(s_bells, LENT + 7) && !among(s_sad, LENT + 4) && among(s_sad, 23));
    s_lent = 0; OK(fits_update(on, NULL) && fits_count() == 3599 && !among(s_sad, LENT + 3) && among(s_sad, 23));
    sounds_close(); printf("fits: OK\n"); return 0;
}
