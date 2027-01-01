/* Host test for src/lib/library.c:  test_library OUT_DIR */
#include "../lend.h"
#include "lib/library.h"
#include "songs_files.h"
#include "lib/playlist.h"
#include "rec/rec_files.h"
#include "streamdb/flow.h"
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
/* The last look's list, Tables/walk.tbl: the next look goes by it, finds every change all the same, and writes it only then */
static void looked(const char *lib, uint32_t songs, uint32_t added, uint32_t removed, uint32_t same, const char *list, bool rewritten)
{
    struct stat a = { 0 }, b = { 0 };
    lib_status_t st;
    FILE *old = fopen(list, "rb");                                /* held open, or Linux gives its number to the next file */
    stat(list, &a);
    CHECK(library_scan(NULL) == 0);
    library_status(&st);
    CHECK(stat(list, &b) == 0);
    if (old) fclose(old);
    if (library_count() != songs || st.added != added || st.removed != removed || st.same != same || (a.st_ino != b.st_ino) != rewritten)
        { fprintf(stderr, "FAIL: %u songs, %u added, %u removed, %u the same, list %s\n", library_count(), st.added, st.removed, st.same, a.st_ino != b.st_ino ? "rewritten" : "kept"); exit(1); }
    CHECK(library_scan(NULL) == 0);                               /* and after that all is as it was */
    library_status(&st);
    CHECK(stat(list, &a) == 0 && a.st_ino == b.st_ino && library_count() == songs && st.same == songs && !st.added && !st.removed && st.whole);
    char tmp[700];
    snprintf(tmp, sizeof tmp, "%s.tmp", list);
    CHECK(access(tmp, F_OK) != 0);
    (void)lib;
}
/* The list with everything in each folder the other way round, as if the card had it so */
typedef struct { flow_row_t *r; char **text; uint32_t n; } rows_t;
static uint32_t turned(const rows_t *t, uint32_t at, flow_out_t *o)       /* the rows from at to the end of their folder; returns where that is */
{
    uint32_t begin[2000], n = 0;
    while (at < t->n && t->r[at].key != 0x334B4C57) {
        CHECK(n < 2000);
        begin[n++] = at;
        for (int deep = 0;;) { const uint64_t k = t->r[at++].key; deep += (k == 0x324B4C57) - (k == 0x334B4C57); if (!deep) break; }
    }
    while (n--) {
        const uint32_t b = begin[n];
        CHECK(flow_put(o, &t->r[b]));
        if (t->r[b].key == 0x324B4C57) { const uint32_t e = turned(t, b + 1, o); CHECK(flow_put(o, &t->r[e])); }
    }
    return at;
}
static void turn(const char *list)
{
    rows_t t = { calloc(20000, sizeof *t.r), calloc(20000, sizeof *t.text), 0 };
    flow_row_t r;
    flow_t *f = flow_table(list, NULL, 0);
    CHECK(f && t.r && t.text);
    while (flow_next(f, &r)) { CHECK(t.n < 20000); t.text[t.n] = malloc(r.len + 1u); memcpy(t.text[t.n], r.text, r.len); t.r[t.n] = r; t.r[t.n].text = t.text[t.n]; t.n++; }
    CHECK(flow_ok(f));
    flow_free(f);
    flow_out_t *o = flow_out_list(list, NULL, 0);
    CHECK(o && turned(&t, 0, o) == t.n && flow_done(o, true));
    for (uint32_t i = 0; i < t.n; i++) free(t.text[i]);
    free(t.r); free(t.text);
}
static uint32_t s_paths_seen;
static void path_is(void *arg, uint32_t id, const char *path) { char p[LIB_PATH_MAX]; (void)arg; CHECK(!strcmp(library_path(id, p), path) && library_find(path) == id); s_paths_seen++; }
static uint32_t lcg(uint32_t *s) { return (*s = *s * 1103515245u + 12345u) >> 16; }
/* Opening doesn't look at the rows of the lists but the titles'. A damaged one shows when it is asked: no song is lost, or taken for a new one */
static void damaged(const char *lib, const char *idx, const char *dir, uint32_t n)
{
    static const char *const name[] = { "order", "titles", "tracks", "albums", "genres", "origins", "files", "paths", "songs" };
    char (*path)[LIB_PATH_MAX] = malloc(n * sizeof *path), f[700], p[LIB_PATH_MAX];
    uint64_t *file = malloc(n * sizeof *file);
    static lib_track_t t;
    CHECK(path && file);
    for (int k = 0; k < 18; k++) {
        CHECK(library_init_at(lib, idx) == 0 && library_scan(NULL) == 0 && library_count() == n);
        for (uint32_t i = 0; i < n; i++) { CHECK(library_at(i, &t)); strcpy(path[i], t.path); file[i] = library_file_key(t.id); }
        snprintf(f, sizeof f, "%s/%s.tbl", dir, name[k / 2]);
        FILE *g = fopen(f, "r+b");                           /* there again, whatever happened to the last one */
        struct stat st;
        CHECK(g && !fstat(fileno(g), &st));
        for (int j = 0; j < 3; j++) {                        /* in the rows; the other time it is cut off */
            const long at = st.st_size * (j + 2) / 8;
            CHECK(!fseek(g, at, SEEK_SET));
            const int c = fgetc(g);
            CHECK(c != EOF && !fseek(g, at, SEEK_SET) && fputc(c ^ 0x41, g) != EOF);
        }
        fclose(g);
        if (k % 2) CHECK(!truncate(f, st.st_size / 2));
        CHECK(library_init_at(lib, idx) == 0);               /* which looks through the card, too */
        lib_status_t s;
        library_status(&s);
        if (library_count() != n || !s.whole || (k / 2 != 8 && (s.added || s.removed || s.same != n)))
            { fprintf(stderr, "FAIL: %s %d: %u songs, %u added, %u removed, %u the same\n", name[k / 2], k % 2, library_count(), s.added, s.removed, s.same); exit(1); }
        for (uint32_t i = 0; i < n; i++) CHECK(library_find(path[i]) != LIB_NONE && !strcmp(library_path(library_find(path[i]), p), path[i]));
        for (uint32_t i = 0; i < n; i++) { library_at(i, &t); library_of_file(file[i]); }     /* the first time they may be short */
        for (uint32_t i = 0; i < n; i++) CHECK(library_at(i, &t) && !strcmp(t.path, path[i]) && library_of_file(file[i]) == t.id);
        CHECK(library_scan(NULL) == 0);
        library_status(&s);
        CHECK(library_count() == n && !s.added && !s.removed && s.same == n);
    }
    free(path); free(file);
    puts("  every table damaged, and cut off: no song lost, none twice OK");
}
/* Large folders, whole cards that change, and changes by chance: no more than a few rows are ever kept, and nothing is missed */
static void last_look_large(const char *out)
{
    char lib[500], idx[500], list[600], cmd[1600], p[700];
    snprintf(lib, sizeof lib, "%s/libwalk2/Library", out);
    snprintf(idx, sizeof idx, "%s/libwalk2/index.bin", out);
    snprintf(list, sizeof list, "%s/libwalk2/Tables/walk.tbl", out);
    snprintf(cmd, sizeof cmd, "rm -rf '%s/libwalk2'", out);
    CHECK(system(cmd) == 0);
    int salt = 1;
    plain(lib, "Many/0000.wav", salt++); plain(lib, "Few/one.wav", salt++);
    char src[700];
    snprintf(src, sizeof src, "%s/libwalk2/one.wav", out);
    snprintf(p, sizeof p, "%s/Few/one.wav", lib);
    cp(p, src);
#define SONG(...) do { char at_[300]; snprintf(at_, sizeof at_, __VA_ARGS__); snprintf(p, sizeof p, "%s/%s", lib, at_); FILE *f_ = fopen(p, "wb"), *g_ = fopen(src, "rb"); static char b_[844]; \
        CHECK(f_ && g_ && fread(b_, 1, 844, g_) == 844); salt++; memcpy(b_ + 60, &salt, 4); CHECK(fwrite(b_, 1, 844, f_) == 844 && !fclose(f_) && !fclose(g_)); } while (0)
    for (int i = 1; i < 900; i++) SONG("Many/%04d.wav", i);
    for (int i = 0; i < 600; i++) { snprintf(p, sizeof p, "%s/Few/%03d", lib, i); CHECK(!mkdir(p, 0755)); SONG("Few/%03d/a.wav", i); }
    uint32_t n = 900 + 1 + 600;
    CHECK(library_init_at(lib, idx) == 0 && library_count() == n);
    looked(lib, n, 0, 0, n, list, false);
    SONG("Many/new.wav"); n++;                                                                /* one new song costs the others nothing */
    looked(lib, n, 1, 0, n - 1, list, true);
    snprintf(p, sizeof p, "%s/Few/new", lib); CHECK(!mkdir(p, 0755)); SONG("Few/new/a.wav"); n++;
    looked(lib, n, 1, 0, n - 1, list, true);
    turn(list);                                                                               /* the same card, in another order; more than are set aside */
    CHECK(library_scan(NULL) == 0 && library_count() == n);
    looked(lib, n, 0, 0, n, list, false);
    snprintf(p, sizeof p, "%s/libwalk2/Tables", out);
    damaged(lib, idx, p, n);
    snprintf(p, sizeof p, "%s/Few/bad.mp3", lib); FILE *f = fopen(p, "wb"); CHECK(f && fputs("no song", f) >= 0 && !fclose(f));       /* what can't be read isn't news each time */
    CHECK(library_scan(NULL) == 0);
    looked(lib, n, 0, 0, n, list, false);
    snprintf(cmd, sizeof cmd, "cd '%s/Many' && rm 01*.wav 02*.wav 03*.wav 04*.wav && rm -r ../Few/1* ../Few/2* ../Few/3*", lib); CHECK(system(cmd) == 0);
    n -= 400 + 300;
    CHECK(library_scan(NULL) == 0 && library_count() == n);
    lib_status_t s;
    library_status(&s);
    CHECK(s.removed == 700 && !s.added && s.whole);
    looked(lib, n, 0, 0, n, list, false);

    snprintf(cmd, sizeof cmd, "mv '%s' '%s.first'", lib, lib); CHECK(system(cmd) == 0);       /* another card */
    plain(lib, "Other/x.wav", salt++);
    snprintf(p, sizeof p, "%s/Many", lib); CHECK(!mkdir(p, 0755));
    for (int i = 0; i < 700; i++) SONG("Many/other %d.wav", i);
    CHECK(library_scan(NULL) == 0 && library_count() == 701);
    library_status(&s);
    CHECK(s.removed == n && s.added == 701);
    looked(lib, 701, 0, 0, 701, list, false);
    snprintf(cmd, sizeof cmd, "rm -r '%s' && mkdir '%s'", lib, lib); CHECK(system(cmd) == 0); /* an empty one, and the first one again */
    CHECK(library_scan(NULL) == 0 && library_count() == 0);
    snprintf(cmd, sizeof cmd, "rmdir '%s' && mv '%s.first' '%s'", lib, lib, lib); CHECK(system(cmd) == 0);
    CHECK(library_scan(NULL) == 0 && library_count() == n);
    looked(lib, n, 0, 0, n, list, false);

    /* by chance: songs come, go, change and move in small folders in folders */
    snprintf(cmd, sizeof cmd, "rm -r '%s' && mkdir '%s'", lib, lib); CHECK(system(cmd) == 0);
    plain(lib, "Few/one.wav", salt++);
    static bool is[4][4][8];
    memset(is, 0, sizeof is);
    uint32_t seed = 7;
    n = 1;
    for (int a = 0; a < 4; a++) for (int b = 0; b < 4; b++) { snprintf(cmd, sizeof cmd, "mkdir -p '%s/d%d/e%d'", lib, a, b); CHECK(system(cmd) == 0); }
    for (int round = 0; round < 150; round++) {
        for (uint32_t k = lcg(&seed) % 6; k--;) {
            const uint32_t a = lcg(&seed) % 4, b = lcg(&seed) % 4, c = lcg(&seed) % 8;
            if (is[a][b][c] && lcg(&seed) % 3) { snprintf(p, sizeof p, "%s/d%u/e%u/%u.wav", lib, a, b, c); CHECK(!remove(p)); is[a][b][c] = false; n--; }
            else { SONG("d%u/e%u/%u.wav", a, b, c); n += !is[a][b][c]; is[a][b][c] = true; struct timespec when[2] = { { .tv_sec = 1000000000 + salt }, { .tv_sec = 1000000000 + salt } }; CHECK(!utimensat(AT_FDCWD, p, when, 0)); }
        }
        if (lcg(&seed) % 8 == 0) turn(list);
        if (lcg(&seed) % 10 == 0) { struct stat st; CHECK(!stat(list, &st) && !truncate(list, lcg(&seed) % (st.st_size + 1))); }
        if (lcg(&seed) % 10 == 0) CHECK(library_init_at(lib, idx) == 0); else CHECK(library_scan(NULL) == 0);
        library_status(&s);
        CHECK(library_count() == n && s.whole);
        for (int a = 0; a < 4; a++) for (int b = 0; b < 4; b++) for (int c = 0; c < 8; c++) { snprintf(p, sizeof p, "%s/d%d/e%d/%d.wav", lib, a, b, c); CHECK((library_find(p) != LIB_NONE) == is[a][b][c]); }
        CHECK(library_scan(NULL) == 0);
        library_status(&s);
        CHECK(s.same == n && !s.added && !s.removed);
        s_paths_seen = 0;
        library_paths(path_is, NULL);
        CHECK(s_paths_seen <= n);
    }
    CHECK(s_paths_seen > 0);
    puts("  the last look's list: large folders, other cards, changes by chance OK");
}
static void last_look(const char *out)
{
    char lib[500], idx[500], list[600], cmd[1400], p[700], q[700];
    snprintf(lib, sizeof lib, "%s/libwalk/Library", out);
    snprintf(idx, sizeof idx, "%s/libwalk/index.bin", out);
    snprintf(list, sizeof list, "%s/libwalk/Tables/walk.tbl", out);
    snprintf(cmd, sizeof cmd, "rm -rf '%s/libwalk'", out);
    CHECK(system(cmd) == 0);
    /* names that sort one way as paths and another way as names: a space, a point and a minus come before a slash, letters after it */
    static const char *const dir[] = { "", "A/", "A B/", "A-B/", "A.B/", "A/B/", "A/B C/", "A/B/C/D/", "a/", "AB/", "\303\204rger/", "Z/", "Z/A/", "Z!/" };
    static const char *const name[] = { "01 One.wav", "A.wav", "A B.wav", "B.wav", "\303\234ber.wav" };
    enum { DIRS = sizeof dir / sizeof *dir, NAMES = sizeof name / sizeof *name };
    const bool folds = (snprintf(p, sizeof p, "%s/case", out), snprintf(q, sizeof q, "%s/CASE", out), mkdir(p, 0755), access(q, F_OK) == 0);      /* a and A are one there */
    int salt = 1;
    uint32_t n = 0;
    for (int d = 0; d < DIRS; d++) for (int i = 0; i < NAMES; i++) if (!folds || strcmp(dir[d], "a/")) { snprintf(p, sizeof p, "%s%s", dir[d], name[i]); plain(lib, p, salt++); n++; }
    CHECK(library_init_at(lib, idx) == 0);
    struct stat st;
    CHECK(library_count() == n && stat(list, &st) == 0);
    looked(lib, n, 0, 0, n, list, false);
    CHECK(library_init_at(lib, idx) == 0 && library_probe_count() == 0);                      /* after a restart as well */
    looked(lib, n, 0, 0, n, list, false);

    snprintf(p, sizeof p, "%s/A B/B.wav", lib); CHECK(remove(p) == 0);                        /* one is gone, in the middle; the first; the last */
    n--;
    looked(lib, n, 0, 1, n, list, true);
    snprintf(cmd, sizeof cmd, "rm '%s/01 One.wav' && rm -r '%s/Z!'", lib, lib); CHECK(system(cmd) == 0);
    n -= 1 + NAMES;
    looked(lib, n, 0, 1 + NAMES, n, list, true);
    plain(lib, "A/B/C/New.wav", salt++);                                                      /* one is new, in a folder that had none */
    n++;
    looked(lib, n, 1, 0, n - 1, list, true);
    plain(lib, "0/New.wav", salt++); plain(lib, "zz/New.wav", salt++);                        /* before all others, and after them */
    n += 2;
    looked(lib, n, 2, 0, n - 2, list, true);
    snprintf(p, sizeof p, "%s/A/A.wav", lib);                                                 /* one has another date: read once more */
    struct timespec back[2] = { { .tv_sec = 1000000000 }, { .tv_sec = 1000000000 } };
    CHECK(utimensat(AT_FDCWD, p, back, 0) == 0);
    looked(lib, n, 1, 0, n - 1, list, true);
    snprintf(cmd, sizeof cmd, "mv '%s/AB' '%s/Moved'", lib, lib); CHECK(system(cmd) == 0);    /* a folder has another name */
    CHECK(library_scan(NULL) == 0 && library_count() == n);
    looked(lib, n, 0, 0, n, list, false);

    CHECK(remove(list) == 0); looked(lib, n, 0, 0, 0, list, true);                            /* no list; half of one; one with a wrong byte in it */
    CHECK(stat(list, &st) == 0 && truncate(list, st.st_size / 2) == 0); looked(lib, n, 0, 0, 0, list, true);
    FILE *f = fopen(list, "r+b");
    CHECK(f && fseek(f, (long)st.st_size / 2, SEEK_SET) == 0);
    const int was = fgetc(f);
    CHECK(fseek(f, (long)st.st_size / 2, SEEK_SET) == 0 && fputc(was ^ 1, f) != EOF && fclose(f) == 0);
    CHECK(library_scan(NULL) == 0);
    lib_status_t s;
    library_status(&s);
    CHECK(library_count() == n && !s.added && !s.removed && s.same < n && s.whole);
    looked(lib, n, 0, 0, n, list, false);

    /* a list of another library: the same ids for other songs. Nothing is taken from it, nothing is lost */
    snprintf(cmd, sizeof cmd, "cp '%s' '%s.kept' && rm '%s'/A/*.wav", list, list, lib); CHECK(system(cmd) == 0);
    songs_forget(idx);
    CHECK(library_init_at(lib, idx) == 0);
    n = library_count();
    snprintf(cmd, sizeof cmd, "mv '%s.kept' '%s'", list, list); CHECK(system(cmd) == 0);
    CHECK(library_scan(NULL) == 0 && library_count() == n);
    library_status(&s);
    CHECK(!s.removed && !s.added && s.whole);
    looked(lib, n, 0, 0, n, list, false);
    puts("  the last look's list OK");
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
    /* what the shelves are made of: the same as long as no song comes, goes or is called something else. Being played is nothing to it */
    uint64_t mark = library_mark();
    library_played(b, "", "", "", 7000, 3);
    CHECK(library_mark() == mark && library_scan(NULL) == 0 && library_mark() == mark);
    library_lend_name(0, "deck-1"); library_lend_name(2, "iphone-2"); CHECK(library_mark() == mark); library_lend_name(0, ""); library_lend_name(2, ""); CHECK(library_mark() == mark);      /* what the others are called */
    CHECK(library_label(b, "AAA Rehearsal", "Kitchen", false) && library_find(b) == id && library_count() == 5 && library_named(id));
    CHECK(library_mark() != mark); mark = library_mark();
    CHECK(library_label(b, "AAB Rehearsal", "Kitchen", false) && library_mark() != mark); mark = library_mark();      /* the title alone */
    CHECK(library_label(b, "AAA Rehearsal", "Garden", false) && library_mark() != mark); mark = library_mark();
    CHECK(library_label(b, "AAA Rehearsal", "Kitchen", false) && library_mark() == library_mark());
    {
        static lib_track_t far = { .path = LIB_LENT "b7c6a1de-0a15-4c55-8f10-2a7c0d1e9f01", .mtime = 1, .title = "From afar", .artist = "Elsewhere", .album = "Far", .duration_ms = 1000 };
        mark = library_mark();
        lend_begin(); CHECK(lend_put(&far, 1) == 1); lend_end();
        const uint64_t with = library_mark(); CHECK(with != mark);
        lend_begin(); CHECK(lend_put(&far, 1) == 1); lend_end(); CHECK(library_mark() == with);      /* the same one again: a sync that brings nothing */
        strcpy(far.title, "From near");
        lend_begin(); CHECK(lend_put(&far, 1) == 1); lend_end(); CHECK(library_mark() != with);
        lend_begin(); lend_end(); CHECK(library_mark() != with && library_count() == 5);
    }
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
    /* "play something": shuffled, but a song played 18 times comes before one played twice in 9 of 10 shuffles */
    {
        uint32_t two[2], k = 0;
        lib_shelf_t all;
        CHECK(library_shelf(LIB_BY_SONG, NULL, 0, &all) && all.n >= 2);
        lib_shuffle_t *any = library_shuffle(1, false);                   /* two files of one song have one place */
        two[0] = two[1] = all.ids[0];
        for (uint32_t i = 1; i < all.n && two[1] == two[0]; i++) if (library_shuffle_pos(any, all.ids[i]) != library_shuffle_pos(any, two[0])) two[1] = all.ids[i];
        library_shuffle_free(any);
        CHECK(two[0] != two[1]);
        library_unheard();
        for (; k < 2; k++) { char at[LIB_PATH_MAX]; library_played(library_path(two[k], at), "", "", "", 5000 + k, k ? 2 : 18); }
        library_heard_done();
        library_shelf_free(&all);
        CHECK(library_shelf(LIB_BY_PLAYS, NULL, 0, &all) && all.n >= 2 && all.ids[0] == two[0]);
        library_shelf_free(&all);
        /* the same history again: the table isn't written anew. Another play: it is. And more plays than are kept in memory */
        {
            char tbl[700], in[700], at[LIB_PATH_MAX];
            snprintf(tbl, sizeof tbl, "%s/libtest/Tables/heard.tbl", out); snprintf(in, sizeof in, "%s/libtest/Tables/heard.in.tmp", out);
            struct stat was, is;
            lib_track_t t;
            CHECK(stat(tbl, &was) == 0);
            for (int turn = 0; turn < 3; turn++) {
                library_unheard();
                for (k = 0; k < 2; k++) library_played(library_path(two[k], at), "", "", "", 5000 + k, (k ? 2 : 18) + (turn == 1 && !k));
                CHECK(access(in, F_OK) != 0);
                library_heard_done();
                CHECK(stat(tbl, &is) == 0 && (is.st_ino == was.st_ino && is.st_mtime == was.st_mtime) == !turn);
                was = is;
                CHECK(library_get(two[0], &t) && t.plays == 18 + (turn == 1));
            }
            library_unheard();
            for (k = 0; k < 20000; k++) library_played(library_path(two[k & 1], at), "", "", "", 5000 + k, 1);
            CHECK(access(in, F_OK) == 0);
            library_heard_done();
            CHECK(access(in, F_OK) != 0 && library_get(two[0], &t) && t.plays == 10000 && library_get(two[1], &t) && t.plays == 10000);
            library_unheard();
            for (k = 0; k < 2; k++) library_played(library_path(two[k], at), "", "", "", 5000 + k, k ? 2 : 18);
            library_heard_done();
            CHECK(library_get(two[0], &t) && t.plays == 18);
        }
        int sooner = 0, evenly = 0;
        for (uint32_t seed = 1; seed <= 4000; seed++) for (int often = 0; often < 2; often++) {
            lib_shuffle_t *s = library_shuffle(seed * 2654435761u, often);
            const bool is = library_shuffle_pos(s, two[0]) < library_shuffle_pos(s, two[1]);
            if (often) sooner += is; else evenly += is;
            library_shuffle_free(s);
        }
        printf("18 plays before 2: in %d of 4000 shuffles for what is played most, %d of others\n", sooner, evenly);
        CHECK(sooner > 3500 && sooner < 3700 && evenly > 1800 && evenly < 2200);
    }
    folders(out);
    last_look(out);
    last_look_large(out);
    puts("test_library OK");
    return 0;
}
