/* Host test for src/lib/library.c:  test_library OUT_DIR */
#include "lib/library.h"
#include "songs_files.h"
#include "lib/playlist.h"
#include "rec/rec_files.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static void cp(const char *from, const char *to)
{
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "mkdir -p \"$(dirname '%s')\" && cp '%s' '%s'", to, from, to);
    CHECK(system(cmd) == 0);
}

/* made by another program */
static void others(const char *p)
{
    static char b[4 << 20];
    FILE *f = fopen(p, "r+b");
    CHECK(f);
    const size_t n = fread(b, 1, sizeof b, f);
    int hits = 0;
    for (size_t i = 0; i + 9 <= n; i++) if (!memcmp(b + i, "Tape Deck", 9)) { CHECK(fseek(f, (long)i, SEEK_SET) == 0 && fwrite("Some Prog", 1, 9, f) == 9); hits++; }
    CHECK(fclose(f) == 0 && hits);
}

static int s_told;
static void told_of(const lib_track_t *t) { CHECK(t->path[0] && t->title[0] && !t->ours); s_told++; }

/* a song without tags: its path says what it is */
static void plain(const char *lib, const char *path, int salt)
{
    char p[700], d[800];
    snprintf(p, sizeof p, "%s/%s", lib, path);
    snprintf(d, sizeof d, "mkdir -p \"$(dirname '%s')\"", p);
    CHECK(system(d) == 0);
    uint8_t w[44 + 800] = "RIFF\0\0\0\0WAVEfmt \20\0\0\0\1\0\1\0\100\37\0\0\200\76\0\0\2\0\20\0data";
    w[4] = (36 + 800) & 255; w[5] = (36 + 800) >> 8; w[40] = 800 & 255; w[41] = 800 >> 8;
    for (int i = 44; i < 844; i++) w[i] = (uint8_t)(i * salt);
    FILE *f = fopen(p, "wb");
    CHECK(f && fwrite(w, 1, sizeof w, f) == sizeof w && fclose(f) == 0);
}
/* an album that lies in several folders is one, in the order of its tracks; two that both have a track 1 come one after the other */
static void folders(const char *out)
{
    char lib[500], idx[500], cmd[600], t[LIB_TITLE_MAX];
    snprintf(lib, sizeof lib, "%s/libsplit/Library", out);
    snprintf(idx, sizeof idx, "%s/libsplit/index.bin", out);
    snprintf(cmd, sizeof cmd, "rm -rf '%s/libsplit'", out);
    CHECK(system(cmd) == 0);
    static const char *const at[] = { "a/Crew/Harbor/01 One.wav", "a/Crew/Harbor/02 Two.wav", "a/Crew/Harbor/05 Five.wav", "b/Crew/Harbor/03 Three.wav", "b/Crew/Harbor/04 Four.wav", "c/Lamps/Harbor/01 Other.wav",
        "a/Crew/Tides/01 A.wav", "a/Crew/Tides/02 B.wav", "b/Crew/Tides/01 C.wav", "b/Crew/Tides/02 D.wav" };
    for (int i = 0; i < 10; i++) plain(lib, at[i], i + 3);
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 10);
    /* how long all of it plays: the same when the songs are only looked at again */
    { uint64_t ms = 0; static lib_track_t t; for (uint32_t i = 0; library_at(i, &t); i++) ms += t.duration_ms; fprintf(stderr, "all songs: %llu ms, %llu\n", (unsigned long long)library_ms(), (unsigned long long)ms); CHECK(ms && library_ms() == ms); CHECK(library_scan(NULL) == 0 && library_ms() == ms); }
    lib_shelf_t s;
    CHECK(library_shelf_shown(LIB_BY_ALBUM, &s) && s.n == 10);
    for (uint32_t g = 0; g < s.ng; g++) {
        uint32_t n;
        const uint32_t *id = library_shelf_songs(&s, g, &n);
        printf("  %s:", library_shelf_name(&s, g, t));
        for (uint32_t i = 0; i < n; i++) printf(" %s", library_title(id[i], t));
        puts("");
    }
    CHECK(s.ng == 3);
    int five = 0, discs = 0;
    for (uint32_t g = 0; g < s.ng; g++) {
        uint32_t n;
        const uint32_t *id = library_shelf_songs(&s, g, &n);
        char all[200] = "";
        for (uint32_t i = 0; i < n; i++) strcat(all, library_title(id[i], t));
        five += !strcmp(all, "OneTwoThreeFourFive");
        discs += !strcmp(all, "ABCD");
    }
    CHECK(five == 1 && discs == 1);
    library_shelf_free(&s);

    /* a compilation in a library sorted by artist, one song lies beside the artists; and an album that many have */
    CHECK(system(cmd) == 0);
    static const char *const by[] = { "m/Ada/Night Bus/04 D.wav", "m/Finch/Night Bus/02 B.wav", "m/Marlow/Night Bus/01 A.wav", "m/Thrush/Night Bus/03 C.wav", "n/Lamps/Night Bus/01 E.wav",
        "m/Ada/Greatest Hits/01 F.wav", "m/Finch/Greatest Hits/02 G.wav", "m/Marlow/Greatest Hits/03 H.wav", "m/Ada/Tides/01 I.wav", "m/Finch/Tides/02 J.wav" };
    for (int i = 0; i < 10; i++) plain(lib, by[i], i + 3);
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 10 && library_shelf_shown(LIB_BY_ALBUM, &s) && s.n == 10);
    CHECK(s.ng == 7);                           /* the bus, the one of the Lamps, three of hits, two of tides */
    int bus = 0;
    for (uint32_t g = 0; g < s.ng; g++) {
        uint32_t n;
        const uint32_t *id = library_shelf_songs(&s, g, &n);
        char all[200] = "";
        for (uint32_t i = 0; i < n; i++) strcat(all, library_title(id[i], t));
        bus += !strcmp(all, "ABCD");
    }
    CHECK(bus == 1);
    library_shelf_free(&s);

    /* the year it came out: read once, kept in the table */
    char dated[600];
    snprintf(dated, sizeof dated, "%s/%s", lib, by[4]);
    FILE *f = fopen(dated, "r+b");
    CHECK(f && !fseek(f, 0, SEEK_END) && fwrite("LIST\26\0\0\0INFOICRD\12\0\0\0" "1999-05-31", 1, 30, f) == 30 && !fseek(f, 4, SEEK_SET) && fwrite((uint8_t[]){ (836 + 30) & 255, (836 + 30) >> 8 }, 1, 2, f) == 2 && !fclose(f));
    for (int again = 0; again < 2; again++) {
        CHECK(library_init_at(lib, idx) == 0 && library_count() == 10 && library_probe_count() == (again ? 0 : 1));
        for (uint32_t i = 0; i < 10; i++) { lib_track_t x; CHECK(library_at(i, &x) && library_year(x.id) == (strcmp(x.path, dated) ? 0 : 1999)); }
    }
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    const char *out = argv[1];
    char lib[400], idx[400], a[600], b[600];
    snprintf(lib, sizeof lib, "%s/libtest/Library", out);
    snprintf(idx, sizeof idx, "%s/libtest/index.bin", out);
    snprintf(a, sizeof a, "rm -rf '%s/libtest'", out);
    CHECK(system(a) == 0);

    /* three tagged files + one untagged Apple file + a non-audio file */
    snprintf(a, sizeof a, "%s/full.m4a", out);  snprintf(b, sizeof b, "%s/The Dial Tones/FM Summer/03 Midnight Static.m4a", lib); cp(a, b);
    snprintf(a, sizeof a, "%s/full.opus", out); snprintf(b, sizeof b, "%s/The Dial Tones/Late Night FM/03 Radio Song.opus", lib); cp(a, b);
    snprintf(a, sizeof a, "%s/crash.opus", out); snprintf(b, sizeof b, "%s/Abba Tribute/Tape 07/Recovered.opus", lib); cp(a, b);
    snprintf(a, sizeof a, "%s/ref.m4a", out);   snprintf(b, sizeof b, "%s/Unknown Artist/Tape 07/Track 01.m4a", lib); cp(a, b);
    snprintf(a, sizeof a, "%s/cover.jpg", out); snprintf(b, sizeof b, "%s/The Dial Tones/FM Summer/cover.jpg", lib); cp(a, b);

    CHECK(library_init_at(lib, idx) == 0);
    CHECK(library_count() == 4 && library_probe_count() == 4);

    lib_track_t t;
    const char *want[] = { "Midnight Static", "Radio Song", "Radio Song", "Track 01" };
    for (uint32_t i = 0; i < 4; i++) {
        CHECK(library_at(i, &t));
        printf("  %u. %-16s | %-14s | %-13s | #%u %u ms %s%s%s\n", i, t.title, t.artist, t.album, t.track_no,
               t.duration_ms, t.format == 1 ? "m4a" : "opus", t.has_art ? " art" : "", t.partial ? " partial" : "");
        CHECK(!strcmp(t.title, want[i]));      /* tags win over folders; "The Dial Tones" sorts as "Dial" < "Unknown" */
    }
    CHECK(!library_at(4, &t));

    /* second boot: everything comes from the index */
    CHECK(library_init_at(lib, idx) == 0);
    CHECK(library_count() == 4 && library_probe_count() == 0);
    CHECK(library_at(0, &t) && !strcmp(t.album, "FM Summer") && t.has_art && t.track_total == 11);
    CHECK(library_at(1, &t) && t.partial && strstr(t.path, "Recovered"));   /* same tags: ordered by path */

    /* the power went between removing the old table and renaming the new one */
    songs_file(idx, "songs.tbl", b, sizeof b);
    snprintf(a, sizeof a, "%s.tmp", b);
    CHECK(rename(b, a) == 0);
    CHECK(library_init_at(lib, idx) == 0);
    CHECK(library_count() == 4 && library_probe_count() == 0);
    CHECK(access(b, F_OK) == 0 && access(a, F_OK) != 0);

    /* a new recording arrives */
    snprintf(a, sizeof a, "%s/full.m4a", out); snprintf(b, sizeof b, "%s/Blondie/Parallel/01 Hanging.m4a", lib); cp(a, b);
    uint32_t id = library_add(b);
    CHECK(id != LIB_NONE && library_count() == 5 && library_pos_of(id) == 0);   /* same tags as track 0, its path sorts first */
    CHECK(library_add(b) == id && library_count() == 5);                        /* no duplicates */
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 5 && library_probe_count() == 0);

    /* queues */
    uint32_t q[8], n;
    CHECK(library_at(2, &t));
    uint32_t start = t.id;
    n = library_queue(q, 8, false, 0, start);
    CHECK(n == 3 && q[1] == start);            /* in its place, with the others round it; two songs are there twice, and come once */
    for (uint32_t i = 1; i < n; i++) CHECK(library_pos_of(q[i]) > library_pos_of(q[i - 1]));
    n = library_queue(q, 8, true, 1234, start);
    CHECK(n == 3 && q[0] == start);
    uint32_t seen = 0;
    for (uint32_t i = 0; i < n; i++) seen |= 1u << q[i];
    CHECK(__builtin_popcount(seen) == 3);      /* a permutation */
    uint32_t q2[8];
    library_queue(q2, 8, true, 1234, start);
    CHECK(!memcmp(q, q2, sizeof(uint32_t) * 3));   /* same seed, same order */

    /* shelves */
    lib_shelf_t sh, in;
    CHECK(library_shelf(LIB_BY_GENRE, NULL, 0, &sh) && sh.n == 5);
    CHECK(!strcmp(library_shelf_name(&sh, 0, LIB_ROOM), "Synthpop"));
    CHECK(sh.ng == 1 || (sh.ng == 2 && !*library_shelf_name(&sh, 1, LIB_ROOM)));          /* no genre: last */
    library_shelf_free(&sh);
    CHECK(library_shelf(LIB_BY_ARTIST, NULL, 0, &sh));
    uint32_t dt = library_shelf_letter(&sh, 'D');
    CHECK(!strcmp(library_shelf_name(&sh, dt, LIB_ROOM), "The Dial Tones") && library_shelf_letter(&sh, '#') == 0);
    const uint32_t *songs = library_shelf_songs(&sh, dt, &n);
    CHECK(n == 4 && library_shelf(LIB_BY_ALBUM, songs, n, &in) && in.n == 4);
    for (uint32_t i = 0; i < in.ng; i++) { uint32_t c; library_shelf_songs(&in, i, &c); printf("  %s: %u\n", library_shelf_name(&in, i, LIB_ROOM), c); }
    CHECK(in.ng == 4);                          /* the same two albums, each in two folders */
    library_shelf_free(&in);
    library_shelf_free(&sh);

    /* a removed file goes, everyone else keeps their id, here and after a restart */
    CHECK(library_at(4, &t));
    uint32_t keep = t.id;
    char title[128];
    strcpy(title, t.title);
    CHECK(library_at(0, &t) && remove(t.path) == 0);
    uint32_t gone = t.id;
    CHECK(library_scan(NULL) == 0 && library_count() == 4 && !library_get(gone, &t) && library_pos_of(gone) == LIB_NONE);
    CHECK(library_get(keep, &t) && !strcmp(t.title, title));
    CHECK(library_init_at(lib, idx) == 0 && library_probe_count() == 0 && library_get(keep, &t) && !strcmp(t.title, title));

    /* the note of a new song is cut off by a power failure: what is whole is used, the rest is read again */
    struct stat st;
    char notes[600];
    CHECK(library_init_at(lib, idx) == 0);
    snprintf(b, sizeof b, "%s/Blondie/Parallel/02 New.m4a", lib);
    snprintf(a, sizeof a, "%s/full.m4a", out);
    cp(a, b);
    CHECK(library_add(b) != LIB_NONE && library_count() == 5);
    CHECK(stat(songs_file(idx, "songs.notes", notes, sizeof notes), &st) == 0 && truncate(notes, st.st_size - 30) == 0);
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 5 && library_probe_count() == 1);
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 5 && library_probe_count() == 0);

    /* put on the card by a computer: told of, once; not what the deck has added, what has changed, or a whole card at first sight */
    s_told = 0;
    library_on_new(told_of);
    CHECK(library_scan(NULL) == 0 && !s_told);
    char fresh[600];
    snprintf(fresh, sizeof fresh, "%s/Blondie/Parallel/09 Late.m4a", lib);
    cp(a, fresh);
    CHECK(library_scan(NULL) == 0 && library_count() == 6 && !s_told && library_get(library_find(fresh), &t) && t.ours);      /* a recording of its own */
    CHECK(remove(fresh) == 0 && library_scan(NULL) == 0);
    cp(a, fresh);
    others(fresh);
    CHECK(library_scan(NULL) == 0 && library_count() == 6 && s_told == 1 && library_scan(NULL) == 0 && s_told == 1);
    s_told = 0;
    struct timespec back[2] = { { .tv_sec = 1000000000 }, { .tv_sec = 1000000000 } };
    CHECK(utimensat(AT_FDCWD, fresh, back, 0) == 0 && library_scan(NULL) == 0 && !s_told);
    songs_forget(idx);
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 6 && !s_told);
    CHECK(remove(fresh) == 0 && library_scan(NULL) == 0 && library_count() == 5);
    library_on_new(NULL);

    /* mixes: saved, listed, loaded back in the same order */
    char tapes[400];
    snprintf(tapes, sizeof tapes, "%s/libtest/Tapes", out);
    mkdir(tapes, 0755);
    n = library_queue(q, 8, true, 77, LIB_NONE);
    playlist_t made, *lists;
    CHECK(playlist_save_mix(tapes, q, n, &made) == 0 && !strcmp(made.name, "Mix 01"));
    CHECK(playlist_save_mix(tapes, q, 1, &made) == 0 && !strcmp(made.name, "Mix 02"));
    CHECK(playlist_list(tapes, &lists) == 2 && !strcmp(lists[1].name, "Mix 02"));
    uint32_t *got;
    CHECK(playlist_load(tapes, "Mix 01", &got) == n && !memcmp(got, q, n * 4));
    free(got);
    free(lists);

    /* a recording gets a name and a place: the same song under the same id, in its new place in every order, and in the index */
    id = library_find(b);
    CHECK(library_get(id, &t) && t.ours && !t.place[0]);
    CHECK(!library_label(b, "", "x", false) && !library_label("/nowhere.m4a", "a", "b", false));
    CHECK(library_label(b, "AAA Rehearsal", "Kitchen", false) && library_find(b) == id && library_count() == 5 && library_named(id));
    CHECK(library_get(id, &t) && !strcmp(t.title, "AAA Rehearsal") && !strcmp(library_text(id, LIB_PLACE), "Kitchen"));
    CHECK(library_init_at(lib, idx) == 0 && library_probe_count() == 0 && library_count() == 5);
    CHECK(library_get(library_find(b), &t) && !strcmp(t.title, "AAA Rehearsal") && !strcmp(t.place, "Kitchen") && t.ours);
    snprintf(a, sizeof a, "%s", b); strcpy(strrchr(a, '.'), ".wav");       /* as it was called before it was converted */
    CHECK(library_find(a) == LIB_NONE && library_find_any(a) == library_find(b) && library_find_any("/x/y") == LIB_NONE);

    /* tapes with names: the recorder still finds its own, and the songs stay in */
    CHECK(rf_tape_append(tapes, 7, "../a.opus", 3, "x", "a") == 0 && playlist_rename(tapes, "Tape 07", "Choir", &made) == 0 && !strcmp(made.name, "Tape 07 Choir") && !strcmp(playlist_title(made.name), "Choir"));
    CHECK(rf_tape_append(tapes, 7, "../b.opus", 3, "x", "b") == 0 && playlist_list(tapes, &lists) == 3 && !strcmp(lists[2].name, "Tape 07 Choir")); free(lists);
    { char p[500], text[400] = ""; snprintf(p, sizeof p, "%s/Tape 07 Choir.m3u8", tapes); FILE *f = fopen(p, "rb"); CHECK(f && fread(text, 1, sizeof text - 1, f) && strstr(text, "a.opus") && strstr(text, "b.opus")); fclose(f); }
    CHECK(playlist_rename(tapes, "Tape 07 Choir", "Band: 1/2?", &made) == 0 && !strncmp(made.name, "Tape 07 Band", 12) && !strpbrk(made.name, ":/?"));
    char now[64]; snprintf(now, sizeof now, "%s", made.name);
    CHECK(playlist_rename(tapes, now, "", &made) == 0 && !strcmp(made.name, "Tape 07") && !strcmp(playlist_title("Tape 07"), "Tape 07"));
    CHECK(playlist_rename(tapes, "Mix 01", "Tape 07", &made) != 0 && playlist_rename(tapes, "Mix 01", "", &made) != 0 && playlist_rename(tapes, "Gone", "a", &made) != 0);
    CHECK(playlist_rename(tapes, "Mix 01", "Mix 02", &made) == 0 && !strcmp(made.name, "Mix 02 (2)"));       /* taken: both stay */
    CHECK(playlist_rename(tapes, "Mix 02 (2)", "Road trip", &made) == 0 && !strcmp(made.name, "Road trip") && playlist_load(tapes, "Road trip", &got) == n); free(got);
    CHECK(playlist_rename(tapes, "Road trip", "road trip", &made) == 0 && playlist_list(tapes, &lists) == 3); free(lists);
    folders(out);
    puts("test_library OK");
    return 0;
}
