/* Searching the library: how names are compared, and what is found in which order. */
#include "lib/search.h"
#include "audiofiles/flac_file.h"
#include "rec/rec_files.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static char s_lib[400];
static void make(const char *title, const char *artist, const char *album)
{
    static int no;
    static const int16_t z[960];
    char d[900];
    snprintf(d, sizeof d, "%s/%s", s_lib, album);
    CHECK(!rf_mkdirs(d));
    snprintf(d + strlen(d), sizeof d - strlen(d), "/%d.flac", no++);
    const wav_fmt_t f = { 48000, 1, 16, false };
    const rec_tags_t g = { .title = title, .artist = artist, .album = album };
    flac_writer_t *w = flac_open(d, &f, &g);
    CHECK(w && !flac_write(w, z, sizeof z) && !flac_close(w, &g));
}
static search_t s_s;
static search_hit_t s_h[240];
static uint32_t s_n;
static const char *name(uint32_t i) { static char t[4][LIB_TITLE_MAX]; static int k; return i < s_n ? library_shelf_name(&s_s.shelf[s_h[i].kind], s_h[i].item, t[k++ & 3]) : ""; }
static uint32_t kind(search_kind_t k) { uint32_t n = 0; for (uint32_t i = 0; i < s_n; i++) n += s_h[i].kind == k; return n; }
static uint32_t find(const char *w, uint32_t cap) { return s_n = search_for(&s_s, w, s_h, cap); }

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    static const char *const yes[][2] = { { "Beyoncé", "bey" }, { "Beyonce\xCC\x81", "beyonce" }, { "BEYONCE", "beyoncé" }, { "AC/DC", "acdc" }, { "AC/DC", "dc ac" }, { "Don’t Stop", "dont" }, { "Don't Stop", "don’t st" },
        { "R.E.M.", "rem" }, { "k.d. lang", "KD Lang" }, { "The Dial Tones", "tones the" }, { "Hoppípolla", "hoppip" }, { "Weiß", "weiss" }, { "Æther", "aeth" }, { "Dvořák", "dvorak" }, { "Łódź", "lodz" }, { "Sigur Rós", "sigurros" },
        { "宇多田ヒカル", "多田" }, { "Кино", "Кино" }, { "99 Luftballons", "99" }, { "\"Heroes\"", "heroes" }, { "Hello – Live", "hello live" } };
    static const char *const no[][2] = { { "Beyoncé", "yon" }, { "Hello", "hello live" }, { "Hello", "" }, { "Hello", " - " }, { "", "a" }, { "The Dial Tones", "ones" }, { "Hello", "hellos" } };
    for (size_t i = 0; i < sizeof yes / sizeof *yes; i++) if (!search_same(yes[i][0], yes[i][1])) { fprintf(stderr, "%s: %s isn't found\n", yes[i][0], yes[i][1]); exit(1); }
    for (size_t i = 0; i < sizeof no / sizeof *no; i++) if (search_same(no[i][0], no[i][1])) { fprintf(stderr, "%s: %s is found\n", no[i][0], no[i][1]); exit(1); }
    char l[2000];
    memset(l, 'a', sizeof l - 1); l[sizeof l - 1] = 0; CHECK(search_same(l, "aaa") && search_same(l, l));
    for (size_t i = 0; i < sizeof l - 1; i++) l[i] = i & 1 ? '\xBF' : '\xC3';
    search_same(l, l); search_same("\xC3", "\xC3"); search_same("\xE2\x80", "\xE5"); search_same("\xF0\x9F", "\xF0\x9F");      /* cut short */

    snprintf(s_lib, sizeof s_lib, "%s/Library", argv[1]);
    CHECK(!rf_mkdirs(s_lib));
    make("Hello", "Adele", "25"); make("Skyfall", "Adele", "Skyfall"); make("Someone Like You", "Adele", "21"); make("Hello Adele", "A Fan", "Letters"); make("Zebra", "Beach House", "Teen Dream");
    CHECK(!library_init_at(s_lib, NULL) && search_open(&s_s));
    CHECK(find("adele", 240) == 5 && s_h[0].kind == SEARCH_ARTIST && !strcmp(name(0), "Adele") && !strcmp(name(1), "Hello Adele"));       /* the title first … */
    CHECK(!strcmp(name(2), "Hello") && !strcmp(name(3), "Skyfall") && !strcmp(name(4), "Someone Like You"));                                /* … then by name */
    CHECK(find("adele sky", 240) == 2 && s_h[0].kind == SEARCH_ALBUM && s_h[1].kind == SEARCH_SONG);
    CHECK(find("teen", 240) == 2 && s_h[0].kind == SEARCH_ALBUM && !strcmp(name(1), "Zebra"));
    CHECK(!find("", 240) && !find("  ", 240) && !find("nobody", 240));
    search_close(&s_s);

    /* more than there is room for: songs with it in the title go first, and are never pushed out by others */
    for (int i = 0; i < 60; i++) { char a[40], t[40], al[40]; snprintf(a, sizeof a, "Many %02d", i); snprintf(t, sizeof t, i % 3 ? "Other %02d" : "Many Song %02d", i); snprintf(al, sizeof al, "Many Album %02d", i); make(t, a, al); }
    CHECK(!library_init_at(s_lib, NULL) && search_open(&s_s));
    CHECK(find("many", 48) == 48 && kind(SEARCH_ARTIST) == 6 && kind(SEARCH_ALBUM) == 10 && kind(SEARCH_SONG) == 32);
    for (int i = 0; i < 32; i++) CHECK(strstr(name(16 + (uint32_t)i), i < 20 ? "Many Song" : "Other"));
    CHECK(!strcmp(name(16), "Many Song 00") && !strcmp(name(36), "Other 01"));
    CHECK(find("many", 24) == 24 && kind(SEARCH_SONG) == 16 && strstr(name(23), "Many Song"));
    CHECK(find("many", 240) == 30 + 50 + 60);
    search_close(&s_s);
    puts("search: ok");
}
