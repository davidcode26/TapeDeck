/* Searching the library: how names are compared, and what is found in which order. */
#include "lib/search.h"
#include "lib/pick.h"
#include "audiofiles/flac_file.h"
#include "rec/rec_files.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static char s_lib[400];
static const char *s_made;                        /* the file made last */
static void make(const char *title, const char *artist, const char *album)
{
    static int no;
    static const int16_t z[960];
    static char d[900];
    s_made = d;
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
static uint32_t s_tape[4], s_tape_n;
uint32_t playlist_load(const char *dir, const char *name, uint32_t **ids)
{
    (void)dir;
    *ids = NULL;
    if (strcmp(name, "Summer") || !s_tape_n) return 0;
    *ids = malloc(sizeof s_tape);
    memcpy(*ids, s_tape, sizeof s_tape);
    return s_tape_n;
}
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

    /* the items of a shelf, forwards and backwards, from where one stands: nothing is listed */
    {
        char t[LIB_TITLE_MAX];
        pick_row_t r, first, last;
        uint32_t ids[8];
        pick_rows_t *v = pick_rows(LIB_BY_ARTIST, NULL, 0);
        CHECK(v && pick_rows_next(v, &first) && first.n == 1 && !strcmp(library_item_name(LIB_BY_ARTIST, first.song, t), "A Fan"));
        CHECK(pick_rows_next(v, &r) && r.n == 3 && !strcmp(library_item_name(LIB_BY_ARTIST, r.song, t), "Adele"));
        CHECK(pick_rows_songs(v, &r, ids, 8) == 3 && ids[0] == r.song && !strcmp(library_text(ids[2], LIB_ARTIST), "Adele"));
        CHECK(pick_rows_next(v, &last) && last.n == 1 && !strcmp(library_item_name(LIB_BY_ARTIST, last.song, t), "Beach House") && !pick_rows_next(v, &r));
        CHECK(pick_rows_prev(v, &r) && r.song == last.song && r.n == 1 && pick_rows_prev(v, &r) && r.n == 3 && pick_rows_prev(v, &r) && r.song == first.song && !pick_rows_prev(v, &r));
        CHECK(pick_rows_next(v, &r) && r.song == first.song);                 /* and on again from there */
        pick_rows_letter(v, 'B'); CHECK(pick_rows_next(v, &r) && r.song == last.song);
        pick_rows_letter(v, 'Z'); CHECK(!pick_rows_next(v, &r) && pick_rows_prev(v, &r) && r.song == last.song);
        pick_rows_letter(v, 0); CHECK(pick_rows_next(v, &r) && r.song == first.song);
        CHECK(pick_rows_song(v, ids[2]) && pick_rows_next(v, &r) && r.n == 3 && r.song == ids[0]);      /* to where the item of a song begins */
        pick_rows_seek(v, last.at); CHECK(pick_rows_next(v, &r) && r.song == last.song);
        pick_rows_free(v);
        v = pick_rows(LIB_BY_ALBUM, NULL, 0);
        static const char *const al[] = { "21", "25", "Letters", "Skyfall", "Teen Dream" };
        for (int i = 0; i < 5; i++) CHECK(pick_rows_next(v, &r) && r.n == 1 && !strcmp(library_item_name(LIB_BY_ALBUM, r.song, t), al[i]));
        CHECK(!pick_rows_next(v, &r));
        for (int i = 4; i >= 0; i--) CHECK(pick_rows_prev(v, &r) && !strcmp(library_item_name(LIB_BY_ALBUM, r.song, t), al[i]));
        pick_rows_letter(v, 'S'); CHECK(pick_rows_next(v, &r) && !strcmp(library_item_name(LIB_BY_ALBUM, r.song, t), "Skyfall"));
        pick_rows_free(v);
        v = pick_rows(LIB_BY_SONG, NULL, 0);
        static const char *const so[] = { "Hello", "Hello Adele", "Skyfall", "Someone Like You", "Zebra" };
        for (int i = 0; i < 5; i++) CHECK(pick_rows_next(v, &r) && r.n == 1 && !strcmp(library_title(r.song, t), so[i]));
        for (int i = 4; i >= 0; i--) CHECK(pick_rows_prev(v, &r) && !strcmp(library_title(r.song, t), so[i]));
        pick_rows_letter(v, 'S'); CHECK(pick_rows_next(v, &r) && !strcmp(library_title(r.song, t), "Skyfall"));
        pick_rows_free(v);
        /* with a filter: only what all of its blanks take, and an item has only those songs */
        const pick_t f[2] = { { .by = PICK_TITLE, .part = true, .text = "hello" }, { .by = PICK_ARTIST, .part = true, .text = "adele" } };
        v = pick_rows(LIB_BY_ARTIST, f, 1);
        CHECK(pick_rows_next(v, &r) && r.n == 1 && !strcmp(library_item_name(LIB_BY_ARTIST, r.song, t), "A Fan"));
        CHECK(pick_rows_next(v, &r) && r.n == 1 && !strcmp(library_title(r.song, t), "Hello") && !pick_rows_next(v, &r));
        CHECK(pick_rows_prev(v, &r) && r.n == 1 && !strcmp(library_title(r.song, t), "Hello") && pick_rows_prev(v, &r) && !pick_rows_prev(v, &r));
        pick_rows_free(v);
        v = pick_rows(LIB_BY_GENRE, f, 2);
        CHECK(pick_rows_next(v, &r) && r.n == 1 && !strcmp(library_title(r.song, t), "Hello") && !pick_rows_next(v, &r) && pick_rows_prev(v, &r) && r.n == 1);
        pick_rows_free(v);
        v = pick_rows(LIB_BY_ORIGIN, NULL, 0);
        CHECK(pick_rows_next(v, &r) && r.n == 5 && !pick_rows_next(v, &r));
        pick_rows_free(v);
    }

    /* what plays, said and not listed: by artist, by words, by a tape, by a list; a song of two of them comes once */
    {
        uint32_t ids[16], n = 0, id, zebra = LIB_NONE, sky = LIB_NONE;
        char t[LIB_TITLE_MAX];
        pick_t p[4] = { { .by = PICK_ARTIST, .text = "adele" } };
        picked_t *c = picked_open(p, 1);
        while (picked_next(c, &id)) { CHECK(n < 16 && !strcmp(library_text(id, LIB_ARTIST), "Adele") && pick_takes(&p[0], id)); ids[n++] = id; if (!strcmp(library_title(id, t), "Skyfall")) sky = id; }
        picked_close(c); CHECK(n == 3 && sky != LIB_NONE);
        p[0].part = true; p[0].text = "ade";                    /* the beginning of a word of it */
        for (c = picked_open(p, 1), n = 0; picked_next(c, &id); n++) { } picked_close(c); CHECK(n == 3);
        p[0].text = "dele";
        for (c = picked_open(p, 1), n = 0; picked_next(c, &id); n++) { } picked_close(c); CHECK(!n);
        p[0] = (pick_t){ .by = PICK_ANY, .text = "hello" };
        p[1] = (pick_t){ .by = PICK_ARTIST, .text = "Adele" };
        p[2] = (pick_t){ .by = PICK_TAPE, .text = "Summer" };
        p[3] = (pick_t){ .by = PICK_ALBUM, .text = "teen dream" };
        s_tape_n = 2; s_tape[0] = sky; s_tape[1] = sky;                                    /* the tape has one of Adele's, twice */
        for (c = picked_open(p, 4), n = 0; picked_next(c, &id); ) { CHECK(n < 16); for (uint32_t i = 0; i < n; i++) CHECK(ids[i] != id); ids[n++] = id; if (!strcmp(library_title(id, t), "Zebra")) zebra = id; }
        picked_close(c);
        CHECK(n == 5 && zebra == ids[4] && !strncmp(library_title(ids[0], t), "Hello", 5) && !strncmp(library_title(ids[1], t), "Hello", 5));       /* pick after pick */
        /* the same songs in the order of a shelf: all of them together, as that shelf has them, and each once */
        {
            static const char *const al[] = { "21", "25", "Letters", "Skyfall", "Teen Dream" }, *const so[] = { "Hello", "Hello Adele", "Skyfall", "Someone Like You", "Zebra" };
            pick_t *o = picks_in_order(p, 4, LIB_BY_ALBUM);
            uint32_t m = 0, rows = 0;
            CHECK(o && o[0].order && pick_same(&o[1], &p[1]));
            for (c = picked_open(o, 4); picked_next(c, &id); m++) CHECK(m < 5 && !strcmp(library_text(id, LIB_ALBUM), al[m]));
            picked_close(c); CHECK(m == 5);
            picks_view_t *w = picks_view(o, 4, false);
            for (m = 0; picks_view_next(w, &id); m++) CHECK(m < 5 && !strcmp(library_text(id, LIB_ALBUM), al[m]));
            CHECK(m == 5 && picks_view_rows(w, &rows) && rows == 5);
            for (; picks_view_prev(w, &id); m--) CHECK(m && !strcmp(library_text(id, LIB_ALBUM), al[m - 1]));
            CHECK(!m);
            picks_view_free(w);
            w = picks_view(o, 4, true);
            for (m = 5; picks_view_prev(w, &id); m--) CHECK(m && !strcmp(library_text(id, LIB_ALBUM), al[m - 1]));
            CHECK(!m);
            picks_view_free(w);
            pick_free(o, 4);
            o = picks_in_order(p, 4, LIB_BY_SONG);
            for (c = picked_open(o, 4), m = 0; picked_next(c, &id); m++) CHECK(m < 5 && !strcmp(library_title(id, t), so[m]));
            picked_close(c); CHECK(m == 5);
            o[0].except = true;                                 /* what one leaves out stays out */
            for (c = picked_open(o, 4), m = 0; picked_next(c, &id); m++) CHECK(strncmp(library_title(id, t), "Hello", 5));
            picked_close(c); CHECK(m == 3);
            pick_free(o, 4);
            o = picks_in_order(p, 4, -1);                       /* and pick after pick again */
            CHECK(o && !o[0].order);
            for (c = picked_open(o, 4), m = 0; picked_next(c, &id); m++) CHECK(m < 5 && id == ids[m]);
            picked_close(c); CHECK(m == 5);
            pick_free(o, 4);
        }
        CHECK(pick_takes(&p[2], sky) && !pick_takes(&p[2], zebra) && pick_takes(&p[3], zebra) && !pick_takes(&p[1], zebra) && !pick_takes(&p[1], 99999));
        {   /* the same four picks as one list for the screen: to the end, all the way back, and on again; and turning in the middle */
            picks_view_t *w = picks_view(p, 4, false);
            uint32_t g[8], m = 0, back[8], b = 0;
            uint32_t c, row;
            CHECK(w && !picks_view_prev(w, &id) && !picks_view_count(w, 0, &c) && !picks_view_rows(w, &c) && picks_view_row(w, &row) && !row);
            while (picks_view_next(w, &id)) { CHECK(m < 8 && picks_view_row(w, &row) && row == m + 1); g[m++] = id; if (m == 3) CHECK(picks_view_count(w, 0, &c) && c == 2 && !picks_view_count(w, 1, &c)); }
            CHECK(m == n && !memcmp(g, ids, n * sizeof *g));
            /* each pick's count is known once it has been passed: the two with hello, Adele's other two, none new on the tape, one album */
            CHECK(picks_view_count(w, 0, &c) && c == 2 && picks_view_count(w, 1, &c) && c == 2 && picks_view_count(w, 2, &c) && !c && picks_view_count(w, 3, &c) && c == 1 && picks_view_rows(w, &c) && c == 5);
            picks_view_changed(w, zebra, false); CHECK(picks_view_count(w, 3, &c) && !c && picks_view_rows(w, &c) && c == 4);
            picks_view_changed(w, zebra, true); CHECK(picks_view_rows(w, &c) && c == 5 && !picks_view_row(w, &row));        /* into a pick that had none: before or behind where it stands, isn't known */
            {   /* from the other end: the picks are counted from there, and the row is how many are behind */
                picks_view_t *z = picks_view(p, 4, true); uint32_t zc;
                CHECK(z && !picks_view_next(z, &id) && picks_view_row(z, &row) && !row && !picks_view_count(z, 3, &zc));
                CHECK(picks_view_prev(z, &id) && id == ids[4] && picks_view_row(z, &row) && row == 1);
                CHECK(picks_view_prev(z, &id) && id == ids[3] && picks_view_count(z, 3, &zc) && zc == 1 && picks_view_count(z, 2, &zc) && !zc && !picks_view_count(z, 1, &zc) && picks_view_row(z, &row) && row == 2);
                CHECK(picks_view_next(z, &id) && id == ids[3] && picks_view_row(z, &row) && row == 1 && picks_view_prev(z, &id) && id == ids[3]);
                while (picks_view_prev(z, &id)) { }
                CHECK(picks_view_rows(z, &zc) && zc == 5 && picks_view_row(z, &row) && row == 5 && picks_view_count(z, 0, &zc) && zc == 2);
                picks_view_free(z);
                pick_view_t *o = pick_view(&p[1], true);                   /* one pick, from its end */
                CHECK(o && !pick_view_next(o, &id) && pick_view_prev(o, &id) && !strcmp(library_text(id, LIB_ARTIST), "Adele"));
                pick_view_free(o);
            }
            /* a song comes to the library: the pick that takes it has one more, without anyone telling the view */
            { make("Rolling", "Adele", "30");
              const uint32_t fresh = library_add(s_made); CHECK(fresh != LIB_NONE);
              picks_view_sync(w); CHECK(picks_view_count(w, 1, &c) && c == 3 && picks_view_count(w, 0, &c) && c == 2 && picks_view_rows(w, &c) && c == 6);
              CHECK(library_remove(s_made)); picks_view_sync(w); CHECK(!picks_view_rows(w, &c) && !picks_view_count(w, 1, &c)); }       /* one went: counted again as it goes */
            while (picks_view_prev(w, &id)) { CHECK(b < 8); back[b++] = id; }
            CHECK(b == n); for (uint32_t i = 0; i < n; i++) CHECK(back[i] == ids[n - 1 - i]);
            for (uint32_t i = 0; i < 3; i++) CHECK(picks_view_next(w, &id) && id == ids[i]);
            CHECK(picks_view_prev(w, &id) && id == ids[2] && picks_view_prev(w, &id) && id == ids[1] && picks_view_next(w, &id) && id == ids[1]);
            for (uint32_t i = 2; i < n; i++) CHECK(picks_view_next(w, &id) && id == ids[i]);
            CHECK(!picks_view_next(w, &id) && picks_view_prev(w, &id) && id == ids[n - 1]);
            picks_view_free(w);
        }
        /* written down and read again */
        char f[300]; snprintf(f, sizeof f, "%s/picks", argv[1]);
        pick_t *q = NULL, *r; uint32_t k = 9;
        free(q); q = calloc(4, sizeof *q);
        CHECK(pick_named(&q[0], PICK_ARTIST, "Adele", NULL) && pick_named(&q[3], PICK_ALBUM, "25", "Library/25")); q[1].by = PICK_SONGS; q[1].ids = malloc(8); q[1].ids[0] = zebra; q[1].ids[1] = sky; q[1].n = 2;
        /* one song as a pick: by what it is, so that it is found again after the library was read anew */
        CHECK(pick_song(&q[2], sky) && (q[2].by == PICK_TRACK || q[2].by == PICK_FILE) && q[2].key && pick_takes(&q[2], sky) && !pick_takes(&q[2], zebra) && sizeof(pick_t) <= 40);
        { picks_view_t *o = picks_view(q + 2, 1, false); CHECK(o && picks_view_next(o, &id) && id == sky && !picks_view_next(o, &id) && picks_view_prev(o, &id) && id == sky); picks_view_free(o);
          pick_t two[2] = { q[2], q[0] }; uint32_t g2[8], m2 = 0;           /* that song, then all of its artist: it comes once, first */
          o = picks_view(two, 2, false); while (picks_view_next(o, &id)) { CHECK(m2 < 8); g2[m2++] = id; } picks_view_free(o);
          CHECK(m2 == 3 && g2[0] == sky && g2[1] != sky && g2[2] != sky);
          picked_t *pc = picked_open(two, 2); m2 = 0; while (picked_next(pc, &id)) { CHECK(m2 < 8 && (m2 || id == sky)); m2++; } picked_close(pc); CHECK(m2 == 3); }
        {   /* the second step: what a pick that leaves out takes is dropped from what the others give, wherever it stands */
            pick_t x[3]; memset(x, 0, sizeof x);
            x[0] = q[2]; x[0].except = true; x[1].by = PICK_ALL; x[2] = q[0]; x[2].except = true;      /* without one song; everything; without an artist */
            uint32_t all = 0, left = 0, ad = 0, cnt = 0, row = 9, rows = 0;
            pick_t every = { .by = PICK_ALL };
            picks_view_t *o = picks_view(&every, 1, false); while (picks_view_next(o, &id)) { all++; ad += pick_takes(&q[0], id); } picks_view_free(o);
            CHECK(ad == 3 && all > ad && pick_takes(&x[0], sky) && !picks_take(x, 3, sky) && picks_take(x, 3, zebra) && picks_take(x, 1 + 1, zebra) && !picks_take(x, 1, zebra));
            o = picks_view(x, 3, false);
            while (picks_view_next(o, &id)) { CHECK(!pick_takes(&q[0], id) && id != sky && picks_take(x, 3, id)); left++; }
            CHECK(left == all - ad && picks_view_count(o, 1, &cnt) && cnt == left && picks_view_count(o, 0, &cnt) && !cnt && picks_view_rows(o, &rows) && rows == left);
            uint32_t back = 0; while (picks_view_prev(o, &id)) { CHECK(!pick_takes(&q[0], id)); back++; } CHECK(back == left && picks_view_row(o, &row) && !row);
            picks_view_changed(o, sky, true); CHECK(picks_view_count(o, 1, &cnt) && cnt == left);          /* a song that is left out comes: no count moves */
            picks_view_free(o);
            picked_t *pc = picked_open(x, 3); back = 0; while (picked_next(pc, &id)) { CHECK(!pick_takes(&q[0], id)); back++; } picked_close(pc); CHECK(back == left);
            o = picks_view(x, 3, true); back = 0; while (picks_view_prev(o, &id)) back++; picks_view_free(o); CHECK(back == left);
            pick_t only[2]; memset(only, 0, sizeof only); only[0] = q[0]; only[1] = q[2]; only[1].except = true;       /* an artist without one of their songs */
            o = picks_view(only, 2, false); back = 0; while (picks_view_next(o, &id)) { CHECK(id != sky); back++; } picks_view_free(o); CHECK(back == 2);
            only[0].except = true; only[1].except = false; o = picks_view(only, 2, false); CHECK(!picks_view_next(o, &id)); picks_view_free(o);   /* what leaves out wins */
            q[0].except = true; CHECK(pick_save(f, q, 4) && (r = pick_load(f, &k)) && k == 4 && r[0].except && !r[0].part && !r[1].except && pick_same(&r[0], &q[0]));
            pick_free(r, k); q[0].except = false; CHECK(!pick_same(&q[0], &(pick_t){ .by = PICK_ARTIST, .text = "Adele", .except = true }));
        }
        CHECK(pick_save(f, q, 4) && (r = pick_load(f, &k)) && k == 4);
        for (int i = 0; i < 4; i++) CHECK(pick_same(&r[i], &q[i]));
        CHECK(!pick_same(&r[0], &r[1]) && r[2].key == q[2].key && !strcmp(r[3].dir, "Library/25"));
        pick_t *d = pick_copy(r, 4); CHECK(d && pick_same(&d[1], &q[1]) && d[1].ids != r[1].ids && d[0].text != r[0].text && pick_same(&d[3], &q[3]));
        pick_free(d, 4); pick_free(r, k);
        FILE *x = fopen(f, "r+b"); CHECK(x); fseek(x, 12, SEEK_SET); fputc('9', x); fclose(x);            /* damaged: nothing, and no half of it */
        CHECK(!pick_load(f, &k) && !k);
        CHECK(pick_save(f, q, 0) && !pick_load(f, &k));
        pick_free(q, 4);
        /* a list that is looked at: forwards, back again, and forwards again, with the same songs */
        p[0] = (pick_t){ .by = PICK_ANY, .part = true, .text = "adele" };
        pick_view_t *v = pick_view(&p[0], false);
        uint32_t f4[8], m = 0;
        CHECK(v && !pick_view_prev(v, &id));
        while (pick_view_next(v, &id)) { CHECK(m < 8); f4[m++] = id; }
        CHECK(m == 4 && !pick_view_next(v, &id));
        CHECK(pick_view_prev(v, &id) && id == f4[3] && pick_view_prev(v, &id) && id == f4[2] && pick_view_next(v, &id) && id == f4[2] && pick_view_next(v, &id) && id == f4[3]);
        CHECK(pick_view_prev(v, &id) && id == f4[3] && pick_view_prev(v, &id) && id == f4[2] && pick_view_prev(v, &id) && id == f4[1] && pick_view_prev(v, &id) && id == f4[0] && !pick_view_prev(v, &id) && pick_view_next(v, &id) && id == f4[0]);
        pick_view_free(v);
        puts("  picks ok");
    }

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
