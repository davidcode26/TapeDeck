/* test_plays DIR: the table of plays against reading the whole history, after everything that can happen to either */
#include "streamdb/flow.h"
#include "lib/history.h"
#include "lib/plays.h"

#include <dirent.h>
#include "heap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
extern time_t hist_test_now;
extern uint32_t hist_test_up;

static uint32_t s_seed = 7;
static uint32_t chance(uint32_t n) { s_seed = s_seed * 1664525u + 1013904223u; return (uint32_t)((uint64_t)s_seed * n >> 32); }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

/* what a library would have: added up by text in a big open table */
#define SLOTS (1u << 18)
typedef struct { uint64_t key; uint32_t n, at; } sum_t;
static sum_t s_a[SLOTS], s_b[SLOTS], *s_to;
static uint32_t s_begun;

static void times(const char *path, const char *track, const char *artist, const char *title, uint32_t order, uint32_t n)
{
    char t[2000];
    if (!*path) return;
    const int len = snprintf(t, sizeof t, "%s\n%s\n%s\n%s", path, track, artist, title);
    const uint64_t k = flow_key(t, (size_t)len);
    sum_t *s = &s_to[k % SLOTS];
    while (s->key && s->key != k) s = s == s_to + SLOTS - 1 ? s_to : s + 1;
    s->key = k;
    s->n += n - (order > 1 && order == s->at);
    if (order > s->at) s->at = order;
}
static void once(const char *path, const char *track, const char *artist, const char *title, uint32_t order) { times(path, track, artist, title, order, 1); }
static void begin(void) { s_begun++; memset(s_b, 0, sizeof s_b); }

static bool s_back_ok;
static int cmp(const void *a, const void *b) { return memcmp(a, b, sizeof(sum_t)); }
static plays_info_t same(void)
{
    plays_info_t i;
    s_to = s_a; memset(s_a, 0, sizeof s_a);
    history_played_all(once, NULL);
    s_to = s_b; s_begun = 0;
    CHECK(plays_all(begin, times) && s_begun);
    for (uint32_t k = 0; k < SLOTS; k++) { if (!s_a[k].n) s_a[k] = (sum_t){ 0 }; if (!s_b[k].n) s_b[k] = (sum_t){ 0 }; }
    qsort(s_a, SLOTS, sizeof *s_a, cmp);
    qsort(s_b, SLOTS, sizeof *s_b, cmp);
    /* a count that was taken back may leave a last moment that is a little later */
    for (uint32_t i = 0; i < SLOTS; i++) CHECK(s_a[i].key == s_b[i].key && s_a[i].n == s_b[i].n && (s_a[i].at == s_b[i].at || (s_back_ok && s_a[i].at < s_b[i].at)));
    plays_last(&i);
    return i;
}

static void sync_name(char *o, const char *dir, const char *dev, int m) { snprintf(o, 500, "%s/Sync/%s/%04d-%02d.tsv", dir, dev, 2027 + m / 12, m % 12 + 1); }
static int s_clock;
/* n lines of month m; every kind of line there is */
static void lines(const char *file, int m, int n, int songs)
{
    FILE *f = fopen(file, "ab");
    CHECK(f);
    for (int i = 0; i < n; i++) {
        const int at = s_clock++ % (28 * 86400), song = (int)((uint64_t)chance(songs) * chance(songs) / songs), kind = chance(20);
        fprintf(f, "%04d-%02d-%02d\t%02d:%02d:%02d\t", 2027 + m / 12, m % 12 + 1, at / 86400 + 1, at % 86400 / 3600, at % 3600 / 60, at % 60);
        if (kind == 0) fprintf(f, "played\t180\tOn Air %d\tSomebody\tA Station\t\t\t\t\t0\n", song);
        else if (kind == 1) fprintf(f, "added\t200\tTitle %d\tArtist\tAlbum\tLibrary/%d.opus\tAlbum\t\t\t0\n", song, song);
        else if (kind == 2) fprintf(f, "played\t180\tTitle %d\tArtist\tAlbum\tLibrary/%d.opus\n", song, song);      /* old */
        else fprintf(f, "%s\t180\tTitle %d\tArtist %d\tAlbum\tLibrary/Artist %d/A long enough album name/%d.opus\t\t%08x-0000-5000-8000-000000000000\t0123456789abcdef\t180000\n",
                     kind == 3 ? "played+recorded" : kind == 4 ? "recorded" : "played", song, song % 97, song % 97, song, song);
    }
    fclose(f);
}

static void damage(const char *p, long at, int how)
{
    struct stat st;
    CHECK(!stat(p, &st));
    if (how) { CHECK(!truncate(p, at)); return; }
    FILE *f = fopen(p, "r+b");
    CHECK(f && !fseek(f, at, SEEK_SET));
    const int c = fgetc(f);
    fseek(f, at, SEEK_SET);
    fputc(c ^ 0x10, f);
    fclose(f);
}

static int files_in(const char *dir) { int n = 0; DIR *d = opendir(dir); struct dirent *e; while (d && (e = readdir(d))) n += e->d_name[0] != '.'; if (d) closedir(d); return n; }

/* ---- the steps by themselves ------------------------------------------------------------------------- */
typedef struct { uint32_t left, texts; char t[60]; } gen_t;
static bool gen(void *arg, flow_row_t *r)
{
    gen_t *g = arg;
    if (!g->left) return false;
    g->left--;
    const int n = snprintf(g->t, sizeof g->t, "%u%.*s", chance(g->texts), (int)chance(40), "........................................") + 1;
    *r = (flow_row_t){ flow_key(g->t, (size_t)n), 1, 2 + g->left, (uint16_t)n, g->t };
    return true;
}
static uint32_t drain(flow_t *f, uint32_t *rows)
{
    static char last[FLOW_TEXT];
    flow_row_t r, was = { .text = last };
    uint32_t n = 0;
    for (*rows = 0; flow_next(f, &r); ++*rows) {
        if (*rows) CHECK(was.key < r.key || (was.key == r.key && (was.len != r.len || memcmp(last, r.text, r.len))));
        was = r; memcpy(last, r.text, r.len); was.text = last;
        n += r.n;
    }
    return n;
}

static void steps(const char *dir)
{
    char tmp[300], tab[300];
    snprintf(tmp, sizeof tmp, "%s/t-", dir);
    snprintf(tab, sizeof tab, "%s/t.tbl", dir);
    static const uint32_t many[] = { 0, 1, 2, 50, 3000, 40000 };
    for (int i = 0; i < 6; i++) for (int k = 0; k < 3; k++) {
        gen_t g = { many[i], (uint32_t[]){ 3, 500, 1000000 }[k], "" };
        flow_out_t *o = flow_out(tab, "head", 4);
        flow_t *f = flow_tee(flow_sum(flow_sort(flow_calls(gen, &g), (size_t[]){ 0, 9000, 65536 }[i % 3], tmp)), flow_put, o);
        uint32_t rows, rows2;
        CHECK(drain(f, &rows) == many[i] && flow_ok(f));
        flow_free(f);
        CHECK(flow_done(o, true));
        CHECK(files_in(dir) == 1);                                       /* no run is left */
        char h[4];
        f = flow_sum(flow_merge(flow_table(tab, h, 4), flow_table(tab, h, 4)));
        CHECK(!memcmp(h, "head", 4) && drain(f, &rows2) == many[i] * 2 - rows2 && rows == rows2 && flow_ok(f));       /* each last moment is there twice */
        flow_free(f);
        CHECK(!flow_table(tab, h, 3));
    }
    /* given up in the middle; steps without the one before */
    gen_t g = { 40000, 100000, "" };
    flow_row_t r;
    flow_t *f = flow_sort(flow_calls(gen, &g), 9000, tmp);
    for (int i = 0; i < 100; i++) CHECK(flow_next(f, &r));
    flow_free(f);
    CHECK(files_in(dir) == 1);
    CHECK(!flow_sum(NULL) && !flow_merge(flow_calls(gen, &g), NULL) && !flow_ok(NULL));
    /* no room on the card: a folder that isn't there */
    g.left = 40000;
    f = flow_sort(flow_calls(gen, &g), 9000, "/nowhere/at/all-");
    CHECK(!flow_next(f, &r) && !flow_ok(f));
    flow_free(f);
    remove(tab);
}

/* Decks of a group, one of which plays while others hear it. Their files grow in any order, each a few lines at a time, and after every
 * few the table has to agree with the whole history; and both with who really listened to what. */
#define DECKS 4
static void group(const char *dir)
{
    static char text[DECKS][400000];
    static const char *const name[DECKS] = { "kitchen-3f2a", "iphone-1a2b", "mac-3c4d", "ws43c-0001" };
    char p[500];
    size_t len[DECKS] = { 0 }, sent[DECKS] = { 0 };
    uint32_t real = 0;
    uint32_t song = 0;
    for (int at = 0; at < 27 * 86400;) {
        song = (song + 1 + chance(59)) % 60;                              /* never one twice running: that is in again() */
        const uint32_t who = chance(DECKS), secs = 40 + chance(300);
        const bool elsewhere = chance(4) == 0;                           /* a radio in the room, no deck of the group */
        uint32_t heard = 0;
        for (uint32_t d = 0; d < DECKS; d++) {
            const bool plays = !elsewhere && d == who;
            if (!plays && chance(3)) continue;
            heard++;
            const int at0 = at + (plays ? 0 : (int)chance(20));
            const bool other_id = !plays && chance(5) == 0;               /* its file of the song has another ID, but the title */
            const uint32_t all = secs - (plays ? 0 : chance(15)), first = !plays && secs > 200 && chance(2) ? 40 + chance(60) : all;      /* lost, and found again */
            for (uint32_t from = 0, n = first; n; n = from ? 0 : all > first + 60 ? all - first - 60 : 0, from = first + 60) {
            const int t = at0 + (int)from;
            len[d] += (size_t)snprintf(text[d] + len[d], sizeof text[d] - len[d], "2030-05-%02d\t%02d:%02d:%02d\tplayed\t%u\tSong %u\tArtist\tAlbum\tLibrary/%u/%u.opus\t%s\t%08x-0000-5000-8000-%012x\t0123456789abcdef\t400000\n",
                t / 86400 + 1, t % 86400 / 3600, t % 3600 / 60, t % 60, n, song, d, song, plays ? "" : "nearby", song, other_id ? d + 1 : 0);
            }
        }
        real += heard > 0;
        at += (int)secs + 200 + (int)chance(6000);
    }
    for (int d = 0; d < DECKS; d++) { snprintf(p, sizeof p, "%s/Sync/%s", dir, name[d]); mkdir(p, 0775); }
    s_back_ok = true;
    int kept = 0, went_on = 0;
    for (;;) {
        bool more = false;
        for (uint32_t k = chance(4); k < DECKS; k++) {
            const uint32_t d = chance(DECKS);
            size_t n = len[d] - sent[d];
            if (n > 6000) n = 1 + chance(chance(4) ? 900 : 6000);          /* also in the middle of a line */
            snprintf(p, sizeof p, "%s/Sync/%s/2030-05.tsv", dir, name[d]);
            FILE *f = fopen(p, "ab"); CHECK(f && fwrite(text[d] + sent[d], 1, n, f) == n); fclose(f);
            sent[d] += n;
        }
        for (int d = 0; d < DECKS; d++) more |= sent[d] < len[d];
        const plays_info_t i = same();
        went_on += !i.anew; kept += i.written;
        if (!more) break;
    }
    CHECK(went_on > 20 && kept > 3);
    uint32_t n = 0;
    for (uint32_t i = 0; i < SLOTS; i++) n += s_b[i].n;
    hist_month_t m;
    CHECK(history_month(2030, 5, &m));
    printf("%u listenings by a group of %d, %zu lines' bytes: %u counted, %u shown; %d meetings, the table kept %d times\n", real, DECKS, len[0] + len[1] + len[2] + len[3], n, m.n, went_on, kept);
    CHECK(n == real && m.n == real);
    history_month_free(&m);
    s_back_ok = false;
    CHECK(history_clear());
    plays_forget();
}

/* One device hears a song of 4:31 in the room, loses it and finds it again, as a real one did: five lines, but it was on twice */
static void again(const char *dir)
{
    static const struct { const char *at; int secs; const char *how; } l[] = {
        { "12:32:09", 44, "nearby" }, { "12:33:07", 38, "nearby" }, { "12:35:12", 267, "nearby" }, { "12:43:05", 134, "nearby" }, { "12:45:51", 159, "nearby" },
        { "13:00:00", 100, "" }, { "13:02:00", 100, "" },               /* played, begun again and played: each time counts */
    };
    char p[500];
    snprintf(p, sizeof p, "%s/Sync/kitchen-3f2a/2031-01.tsv", dir);
    for (size_t k = 0; k < sizeof l / sizeof *l; k++) {                   /* each line by itself, so the table goes on from every one */
        FILE *f = fopen(p, "ab"); CHECK(f);
        fprintf(f, "2031-01-05\t%s\tplayed\t%d\tObsessed\tAcen\tTrip\tLibrary/o.mp3\t%s\t00000001-0000-5000-8000-000000000001\t0123456789abcdef\t271000\n", l[k].at, l[k].secs, l[k].how);
        fclose(f);
        same();
        uint32_t n = 0;
        for (uint32_t i = 0; i < SLOTS; i++) n += s_b[i].n;
        CHECK(n == (k < 3 ? 1 : k < 5 ? 2 : k - 2));
    }
    hist_month_t m;
    CHECK(history_month(2031, 1, &m) && m.n == 4 && m.e[0].secs == 44 + 38 + 267 && m.e[1].secs == 134 + 159 && m.heard[5] == 842);
    history_month_free(&m);
    CHECK(history_clear());
    plays_forget();
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    char dir[300], p[500], tab[400], tables[400];
    snprintf(dir, sizeof dir, "%s/plays", argv[1]);
    snprintf(tables, sizeof tables, "%s/Tables", dir);
    snprintf(tab, sizeof tab, "%s/plays.tbl", tables);
    mkdir(tables, 0775);
    steps(tables);

    CHECK(!plays_all(begin, times));                                     /* no card */
    history_init(dir);
    plays_init(dir);
    plays_info_t i = same();                                             /* nothing at all */
    CHECK(!i.rows);
    for (int m = 0; m < 14; m++) { sync_name(p, dir, "kitchen-3f2a", m); lines(p, m, 300, 400); }
    for (int m = 5; m < 9; m++) { snprintf(p, sizeof p, "%s/History/2027-%02d.tsv", dir, m); lines(p, m - 1, 200, 400); }
    i = same(); CHECK(i.anew && i.written && i.files == 18 && i.rows > 200);
    i = same(); CHECK(!i.anew && !i.written && !i.files && !i.lines);

    /* a few more: read, but the table stays as it is; many: it is written again */
    sync_name(p, dir, "kitchen-3f2a", 13);
    lines(p, 13, 5, 400);
    i = same(); CHECK(!i.anew && !i.written && i.files == 1 && i.lines);
    lines(p, 13, 300, 500);
    i = same(); CHECK(!i.anew && i.written && i.files == 1);
    i = same(); CHECK(!i.files);

    /* another device's file arrives */
    snprintf(p, sizeof p, "%s/Sync/iphone-1111", dir); mkdir(p, 0775);
    sync_name(p, dir, "iphone-1111", 3); lines(p, 3, 400, 400);
    i = same(); CHECK(!i.anew && i.written);

    /* a line torn off, then closed and gone on with; zeros */
    FILE *f = fopen(p, "ab"); fputs("2027-04-05\t10:00:00\tplayed\t180\tTitle 1\tArt", f); fclose(f);
    same();
    f = fopen(p, "ab"); fputc('\n', f); fclose(f); lines(p, 3, 200, 400);
    i = same(); CHECK(!i.anew && i.written);
    f = fopen(p, "ab"); for (int k = 0; k < 700; k++) fputc(0, f); fputc('\n', f); fclose(f); lines(p, 3, 200, 400);
    i = same(); CHECK(!i.anew);
    i = same();

    /* the history changed behind its back: shortened, one byte in the last line read, a file gone */
    struct stat st;
    CHECK(!stat(p, &st));
    CHECK(!truncate(p, st.st_size / 2)); i = same(); CHECK(i.anew);
    i = same(); CHECK(!i.anew);
    CHECK(!remove(p)); i = same(); CHECK(i.anew);
    sync_name(p, dir, "kitchen-3f2a", 2);
    CHECK(!stat(p, &st)); damage(p, st.st_size - 20, 0); i = same(); CHECK(i.anew);

    /* the table damaged anywhere, or cut short anywhere */
    CHECK(!stat(tab, &st));
    char keep[500]; snprintf(keep, sizeof keep, "%s/keep", dir);
    for (int k = 0; k < 120; k++) {
        const long at = k < 40 ? k : k < 60 ? (long)st.st_size - 1 - (k - 40) : (long)chance((uint32_t)st.st_size);
        damage(tab, at, k & 1);
        i = same();
        CHECK(i.anew && i.written);
    }
    /* a power cut between the old one and the new one; one while writing */
    snprintf(keep, sizeof keep, "%s.tmp", tab);
    CHECK(!rename(tab, keep)); i = same(); CHECK(i.anew);
    f = fopen(keep, "wb"); fputs("half", f); fclose(f);
    i = same(); CHECK(!i.anew);

    /* without a clock, then it is set: those lines move */
    hist_test_now = 0; hist_test_up = 100;
    for (int k = 0; k < 6; k++) { snprintf(p, sizeof p, "%s/Library/x%d.opus", dir, k % 4); history_play_start("X", "Y", "Z", p, 40000); for (int s = 1; s <= 40; s++) history_play_pos((uint32_t)s * 1000); history_play_end(); hist_test_up += 50; }
    i = same(); CHECK(!i.anew && i.lines >= 6);
    i = same(); CHECK(!i.anew && i.lines >= 6 && !i.written);
    hist_test_now = 1830000000;
    history_clock_was_set();
    i = same(); CHECK(!i.anew);

    /* a full card: what doesn't fit in the memory can't be sorted. It says so, and the deck reads the whole history */
    remove(tab);
    CHECK(!chmod(tables, 0555));
    s_to = s_b;
    CHECK(!plays_all(begin, times));
    CHECK(!chmod(tables, 0775));
    i = same(); CHECK(i.written);

    /* erased */
    CHECK(history_clear());
    plays_forget();
    CHECK(stat(tab, &st));
    i = same(); CHECK(!i.rows);

    group(dir);
    again(dir);

    /* ten years, 365,000 plays of up to 50,000 songs */
    for (int m = 0; m < 120; m++) { sync_name(p, dir, "kitchen-3f2a", m); lines(p, m, 3042, 50000); }
    double t0 = now();
    s_to = s_a; memset(s_a, 0, sizeof s_a); history_played_all(once, NULL);
    double t1 = now();
    s_to = s_b;
    CHECK(plays_all(begin, times)); double t2 = now();
    CHECK(plays_all(begin, times)); double t3 = now();
    plays_last(&i);
    CHECK(!i.lines && i.rows > 20000);
    CHECK(!stat(tab, &st));
    printf("%u songs: whole history %.0f ms, first table %.0f ms, from the table %.0f ms; it is %.1f MB\n", i.rows, t1 - t0, t2 - t1, t3 - t2, st.st_size / 1e6);
    same();
    CHECK(files_in(tables) == 1);
    puts("test_plays OK");
    return 0;
}
