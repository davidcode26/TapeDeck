/* Host test for a music server's songs in the library (src/lib/library.c):  test_served OUT_DIR */
#include "lib/library.h"
#include "lib/pick.h"
#include "lib/playlist.h"
#include "audiofiles/media_read.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static char lib[400], idx[400], tapes[400], songs[3][600];

static void wav(const char *path, uint32_t seconds)          /* its title is its name, artist and album its folders */
{
    char cmd[1000];
    snprintf(cmd, sizeof cmd, "mkdir -p \"$(dirname '%s')\"", path);
    CHECK(system(cmd) == 0);
    const uint32_t n = seconds * 16000;
    uint8_t h[44] = "RIFF....WAVEfmt \x10\0\0\0\1\0\1\0\x40\x1f\0\0\x80\x3e\0\0\2\0\x10\0data";
    const uint32_t all = n + 36;
    memcpy(h + 4, &all, 4);
    memcpy(h + 40, &n, 4);
    FILE *f = fopen(path, "wb");
    uint8_t *z = calloc(1, n);
    CHECK(f && z && fwrite(h, 1, 44, f) == 44 && fwrite(z, 1, n, f) == n && fclose(f) == 0);
    free(z);
}

static lib_track_t song(const char *album_id, unsigned no, const char *artist, const char *album, const char *title, uint32_t s)
{
    lib_track_t t = { .track_no = (uint16_t)no, .duration_ms = s * 1000, .size = s * 40000, .format = MF_MP3, .mtime = 99 };       /* up to LIB_DECKS it would be another Tape Deck's */
    snprintf(t.path, sizeof t.path, LIB_SERVED "%s/%s-%u", album_id, album_id, no);
    snprintf(t.artist, sizeof t.artist, "%s", artist);
    snprintf(t.album, sizeof t.album, "%s", album);
    snprintf(t.title, sizeof t.title, "%s", title);
    snprintf(t.place, sizeof t.place, "cover-%s", album_id);
    return t;
}

static void in_order(void)                                   /* every one once, where the search for it looks */
{
    lib_track_t t;
    uint32_t served = 0;
    for (uint32_t i = 0; i < library_count(); i++) { CHECK(library_at(i, &t) && library_pos_of(t.id) == i && library_find(t.path) == t.id && t.served == library_served(t.id)); served += t.served; }
    CHECK(!library_at(library_count(), &t) && served == library_served_count());
}

static uint32_t shown(lib_from_t from, lib_by_t by)
{
    lib_shelf_t s;
    library_show(from);
    CHECK(library_shelf_shown(by, &s));
    const uint32_t n = s.ng;
    library_shelf_free(&s);
    uint32_t q[16], k = library_queue(q, 16, true, 5, LIB_NONE);
    if (by == LIB_BY_SONG && n <= 16) CHECK(k == n);
    return n;
}

static uint32_t s_jazz[2];
static uint32_t jazz(const char *name, uint32_t **ids)      /* the server's playlists: one */
{
    *ids = NULL;
    if (strcmp(name, "Jazz") || !(*ids = malloc(sizeof s_jazz))) return 0;
    memcpy(*ids, s_jazz, sizeof s_jazz);
    return 2;
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    char cmd[1000];
    snprintf(cmd, sizeof cmd, "rm -rf '%s/served' && mkdir -p '%s/served/Library' '%s/served/Tapes'", argv[1], argv[1], argv[1]);
    CHECK(system(cmd) == 0);
    snprintf(lib, sizeof lib, "%s/served/Library", argv[1]);
    snprintf(idx, sizeof idx, "%s/served/index.bin", argv[1]);
    snprintf(tapes, sizeof tapes, "%s/served/Tapes", argv[1]);
    static const char *const names[] = { "Blondie/Parallel Lines/Hanging.wav", "Abba/Arrival/Tiger.wav", "Zappa/Hot Rats/Peaches.wav" };
    for (int i = 0; i < 3; i++) { snprintf(songs[i], sizeof songs[i], "%s/%s", lib, names[i]); wav(songs[i], 10); }
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 3 && !library_served_count());

    /* a server has two of the three, one of them another version, and more */
    lib_track_t t[6] = { song("p", 1, "Blondie", "Parallel Lines", "Hanging", 11), song("p", 2, "Blondie", "Parallel Lines", "One Way", 9),
                         song("a", 1, "Abba", "Arrival", "Tiger", 60), song("m", 1, "Miles", "Kind", "So What", 9), song("m", 2, "Miles", "Kind", "Blue", 9), song("e", 1, "The Eels", "Kind", "Fresh", 9) };
    library_serve_begin();
    CHECK(library_serve(t, 4) == 4 && library_serve(t + 4, 2) == 2);
    library_serve_end();
    CHECK(library_count() == 9 && library_served_count() == 6);
    {   /* what the server has goes on a mix as picks (lib/pick.h): all of it, one of its playlists, one of its songs */
        uint32_t id, n = 0, k = 0;
        const uint32_t miles = library_find(t[3].path), blue = library_find(t[4].path);
        CHECK(miles != LIB_NONE && blue != LIB_NONE);
        s_jazz[0] = blue; s_jazz[1] = miles;
        pick_tapes(tapes); pick_server(jazz);
        pick_t sv[3]; memset(sv, 0, sizeof sv); sv[0].by = PICK_SERVER;
        bool has = false;
        picks_view_t *v = picks_view(sv, 1, false); while (picks_view_next(v, &id)) { CHECK(library_served(id) && pick_takes(&sv[0], id)); has |= id == miles; n++; } picks_view_free(v);
        CHECK(has && n >= 4 && n <= 6);
        CHECK(pick_named(&sv[1], PICK_SERVER_TAPE, "Jazz", NULL) && pick_takes(&sv[1], blue) && !pick_takes(&sv[1], library_find(t[5].path)));
        v = picks_view(sv + 1, 1, false); CHECK(picks_view_next(v, &id) && id == blue && picks_view_next(v, &id) && id == miles && !picks_view_next(v, &id) && picks_view_prev(v, &id) && id == miles); picks_view_free(v);
        CHECK(pick_song(&sv[2], miles) && (sv[2].by == PICK_PATH || sv[2].by == PICK_TRACK) && pick_takes(&sv[2], miles) && !pick_takes(&sv[2], blue));
        v = picks_view(sv + 2, 1, false); CHECK(picks_view_next(v, &id) && id == miles && !picks_view_next(v, &id)); picks_view_free(v);
        pick_t two[2] = { sv[1], sv[0] };                    /* the playlist first, in its order, then the rest of the server: each once */
        v = picks_view(two, 2, false); CHECK(picks_view_next(v, &id) && id == blue && picks_view_next(v, &id) && id == miles); k = 2; while (picks_view_next(v, &id)) { CHECK(id != blue && id != miles); k++; } picks_view_free(v); CHECK(k == n);
        pick_t less[2] = { sv[0], sv[2] }; less[1].except = true;       /* all of it without that song */
        v = picks_view(less, 2, false); k = 0; while (picks_view_next(v, &id)) { CHECK(id != miles); k++; } picks_view_free(v); CHECK(k == n - 1);
        char f[600]; snprintf(f, sizeof f, "%s/served/picks", argv[1]);
        uint32_t m = 0; pick_t *r;
        CHECK(pick_save(f, sv, 3) && (r = pick_load(f, &m)) && m == 3 && pick_same(&r[0], &sv[0]) && pick_same(&r[1], &sv[1]) && pick_same(&r[2], &sv[2]));
        pick_free(r, m);
        pick_server(NULL); CHECK(!pick_takes(&sv[1], blue));              /* nobody to ask: it has none */
        v = picks_view(sv + 1, 1, false); CHECK(!picks_view_next(v, &id)); picks_view_free(v);
        pick_drop(&sv[1]); pick_drop(&sv[2]);
    }
    in_order();
    CHECK(shown(LIB_CARD, LIB_BY_SONG) == 3 && shown(LIB_SERVER, LIB_BY_SONG) == 6 && shown(LIB_BOTH, LIB_BY_SONG) == 8);      /* Hanging is there already, the long Tiger isn't */
    CHECK(shown(LIB_BOTH, LIB_BY_ARTIST) == 5 && shown(LIB_SERVER, LIB_BY_ALBUM) == 4 && shown(LIB_CARD, LIB_BY_ALBUM) == 3);
    lib_shelf_t s;
    CHECK(library_shelf(LIB_BY_SONG, NULL, 0, &s) && s.n == 3);                                                                  /* the workbench only gets files */
    library_shelf_free(&s);
    const uint32_t blue = library_find(t[4].path), what = library_find(t[3].path), tiger = library_find(songs[1]);
    CHECK(library_served(blue) && !library_served(tiger) && !library_served(LIB_NONE) && library_find_song("Abba", "tiger") == tiger && library_find_song("Miles", "Blue") == blue);
    CHECK(!strcmp(library_text(blue, LIB_COVER), "cover-m") && !*library_text(blue, LIB_PLACE) && !*library_text(tiger, LIB_COVER));

    /* a mix of both, as a tape */
    const uint32_t mix[3] = { blue, tiger, what };
    playlist_t made;
    uint32_t *got;
    CHECK(playlist_save_mix(tapes, mix, 3, &made) == 0 && playlist_load(tapes, made.name, &got) == 3 && !memcmp(got, mix, sizeof mix));
    free(got);

    /* gone: the tape has the rest; back: the same ids, nothing made anew. A scan and a new file don't mind them. */
    library_unserve();
    CHECK(library_count() == 3 && !library_served_count() && !library_has(blue) && library_find(t[4].path) == LIB_NONE && !strcmp(library_title(blue, LIB_ROOM), "Blue"));
    CHECK(playlist_load(tapes, made.name, &got) == 1 && got[0] == tiger); free(got);
    library_serve_begin(); CHECK(library_serve(t, 6) == 6); library_serve_end();
    CHECK(library_find(t[4].path) == blue && library_count() == 9);
    CHECK(library_scan(NULL) == 0 && library_count() == 9);
    in_order();
    CHECK(library_label(songs[2], "Aaa", "", false) && library_count() == 9);
    in_order();

    /* it changes its mind about one, and no longer has another */
    snprintf(t[4].title, sizeof t[4].title, "Blue in Green");
    library_serve_begin(); CHECK(library_serve(t, 5) == 5); library_serve_end();
    CHECK(library_count() == 8 && !library_has(blue) && library_find(t[4].path) != LIB_NONE && !strcmp(library_title(library_find(t[4].path), LIB_ROOM), "Blue in Green"));
    in_order();

    /* the index is as if they had never been there */
    const uint32_t zappa = library_find(songs[2]);
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 3 && !library_probe_count() && library_find(songs[2]) == zappa);

    /* many, in pages, again and again, with other ones each time */
    enum { N = 9000, PAGE = 100 };
    lib_track_t *many = calloc(PAGE, sizeof *many);
    for (int round = 0; round < 4; round++) {
        library_serve_begin();
        for (int at = 0; at < N; at += PAGE) {
            for (int i = 0; i < PAGE; i++) {
                const unsigned k = (unsigned)(at + i) * 7919u % N;
                char al[20], ar[20], ti[20];
                snprintf(al, sizeof al, "al%u", k / 12); snprintf(ar, sizeof ar, "Artist %u", k / 60); snprintf(ti, sizeof ti, "S %u", k * 31 % 1000 + (k % 50 ? 0 : (unsigned)round));
                many[i] = song(al, k % 12, ar, al, ti, 5 + k % 7);
            }
            CHECK(library_serve(many, PAGE) == PAGE);
        }
        library_serve_end();
        CHECK(library_served_count() == N && library_count() == N + 3);
        if (round == 2) { library_unserve(); CHECK(library_count() == 3); }
    }
    free(many);
    in_order();
    CHECK(shown(LIB_BOTH, LIB_BY_SONG) == N + 3 && shown(LIB_SERVER, LIB_BY_ALBUM) == N / 12);
    puts("test_served OK");
    return 0;
}
