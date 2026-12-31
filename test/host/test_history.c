/* The listening history:  test_history DIR  (TZ must be UTC) */
#include "shape.h"
#include "lib/history.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

extern time_t hist_test_now;
extern uint32_t hist_test_up;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static time_t at(int y, int mo, int d, int h, int mi) { struct tm t = { .tm_year = y - 1900, .tm_mon = mo - 1, .tm_mday = d, .tm_hour = h, .tm_min = mi }; return mktime(&t); }
static void pass(uint32_t s) { hist_test_up += s; if (hist_test_now) hist_test_now += s; }

static uint32_t s_n, s_last, s_back;
static char s_path[400];
static void told(const char *p, const char *track, const char *artist, const char *title, uint32_t order) { (void)track; (void)artist; (void)title; if (order && order < s_last) s_back++; s_last = order; s_n++; snprintf(s_path, sizeof s_path, "%s", p); }
static char root[300], path[400];
static void play(const char *title, uint32_t dur_s, uint32_t heard_s)
{
    snprintf(path, sizeof path, "%s/Library/%s.mp3", root, title);
    history_play_start(title, "Björk", "Post\tcard", path, dur_s * 1000);
    for (uint32_t i = 1; i <= heard_s; i++) { pass(1); history_play_pos(i * 1000); }
}

/* the radio: no file. A tape of it is saved a little after the song */
static void air(const char *title, const char *artist, uint32_t s)
{
    history_play_start(title, artist, "KEXP 90.3", "", 0);
    for (uint32_t i = 1; i <= s; i++) { pass(1); history_play_pos(i * 1000); }
}
static void tape(const char *title, const char *artist, uint32_t s) { snprintf(path, sizeof path, "%s/Library/%s.mp3", root, title); history_recorded(title, artist, "KEXP 90.3", path, s * 1000, s * 1000); }
static hist_month_t s_m;
static bool is(uint32_t i, const char *title, int kind, uint32_t secs, bool file)
{
    const hist_entry_t *e = &s_m.e[i];
    if (i < s_m.n && !strcmp(history_text(&s_m, i, HIST_TITLE), title) && e->kind == kind && e->secs == secs && !!*history_text(&s_m, i, HIST_PATH) == file) return true;
    for (i = 0; i < s_m.n; i++) fprintf(stderr, "%u: %u at %u, %d, %u s, \"%s\" \"%s\"\n", i, s_m.e[i].day, s_m.e[i].at, s_m.e[i].kind, s_m.e[i].secs, history_text(&s_m, i, HIST_TITLE), history_text(&s_m, i, HIST_PATH));
    return false;
}
static uint32_t look(int y, int mo) { history_month_free(&s_m); CHECK(history_month(y, mo, &s_m)); return s_m.n; }
enum { H = HIST_HEARD, R = HIST_RECORDED };

/* one thing that happens is one entry, whichever of the two is written first; y 0: without a clock */
static void taped(int y, int mo)
{
    const uint32_t d = y ? 5 : 1;
    #define FRESH() do { CHECK(history_clear()); hist_test_now = y ? at(y, mo, 5, 9, 0) : 0; } while (0)
    /* the recorder ahead of the loudspeaker, then behind it; the third song isn't taped, the fourth only at its end */
    FRESH();
    air("One", "A", 180); tape("One", "A", 178); CHECK(look(y, mo) == 1 && is(0, "One", H | R, 178, true));       /* there at once */
    air("Two", "", 200); air("Three", "C", 100); tape("Two", "KEXP 90.3", 199);
    air("Four", "D", 240); history_play_end(); tape("Four", "D", 20);
    CHECK(look(y, mo) == 4 && is(0, "One", H | R, 180, true) && is(1, "Two", H | R, 200, true) && is(2, "Three", H, 100, false) && is(3, "Four", H | R, 240, true));
    CHECK(s_m.heard[d] == 720 && s_m.recorded[d] == 3);
    /* a station without titles: three hours, taped twice: the hours count once */
    FRESH();
    air("KEXP 90.3", "", 3600); tape("2026-12-22 19.30.05", "KEXP 90.3", 1200);
    for (int i = 0; i < 7200; i++) { pass(1); history_play_pos((uint32_t)(3601 + i) * 1000); if (i == 3000) tape("2026-12-22 20.30.05", "KEXP 90.3", 1500); }
    history_play_end();
    CHECK(look(y, mo) == 2 && s_m.heard[d] == 10800 && s_m.recorded[d] == 2);
    CHECK(s_m.e[0].kind + s_m.e[1].kind == (H | R) + R);
    /* one tape of many songs: they were heard, it was recorded */
    FRESH();
    air("One", "A", 180); air("Two", "B", 180); air("Three", "C", 180); history_play_end(); tape("2026-12-22 19.30.05", "KEXP 90.3", 500);
    CHECK(look(y, mo) == 4 && s_m.heard[d] == 540 && s_m.recorded[d] == 1);
    /* the same song again an hour later is another one; a song from the card in between is nobody's */
    FRESH();
    air("One", "A", 180); history_play_end(); tape("One", "A", 180); pass(3600);
    play("One", 180, 180); history_play_end(); pass(3600); air("One", "A", 180); history_play_end();
    CHECK(look(y, mo) == 3 && is(0, "One", H | R, 180, true) && is(1, "One", H, 180, true) && is(2, "One", H, 180, false));
    /* a phone: with the monitor on, for a moment, off; and one that wasn't kept but was heard */
    FRESH();
    history_recorded("Loud", "P", "", "a.m4a", 200000, 190000); pass(300);
    history_recorded("Peek", "P", "", "b.m4a", 200000, 4000); pass(300);
    history_recorded("Mute", "P", "", "c.m4a", 200000, 0); pass(300);
    history_recorded("Half", "P", "", "", 200000, 90000); history_recorded("Slip", "P", "", "", 3000, 0);
    CHECK(look(y, mo) == 4 && is(0, "Loud", H | R, 190, true) && is(1, "Peek", R, 200, true) && is(2, "Mute", R, 200, true) && is(3, "Half", H, 90, false));
    CHECK(s_m.heard[d] == 280 && s_m.recorded[d] == 3);
    /* new on the card: a playlist is one entry though songs were heard meanwhile, single songs are their own, and none of it was heard */
    FRESH();
    air("KEXP 90.3", "", 60);
    for (int i = 0; i < 200; i++) {
        char t[40], f[400]; snprintf(t, sizeof t, "S%d", i); snprintf(f, sizeof f, "%s/Library/%s.mp3", root, t);
        history_added(t, i < 150 ? "A" : "B", "Album", f, 200000, "Road\tTrip");
        for (int k = 0; k < 10; k++) { pass(1); history_play_pos((uint32_t)(61 + i * 10 + k) * 1000); }
    }
    tape("2026-12-22 19.30.05", "KEXP 90.3", 1000);
    history_play_end();
    history_added("Lone", "C", "Album", "l.mp3", 100000, ""); history_added("Other", "C", "Album", "o.mp3", 100000, "");
    history_added("X", "D", "Disc", "x.mp3", 100000, "Disc"); history_added("Y", "D", "Disc", "y.mp3", 100000, "Disc");
    CHECK(look(y, mo) == 5 && s_m.heard[d] == 2060 && s_m.recorded[d] == 1 && s_m.added[d] == 204);
    uint32_t big = 0, disc = 0, lone = 0;
    for (uint32_t i = 0; i < s_m.n; i++) {
        const hist_entry_t *e = &s_m.e[i];
        if (e->songs == 200) { big++; CHECK(e->kind == HIST_ADDED && e->secs == 40000 && !strcmp(history_added_of(&s_m, i), "Road Trip") && !history_same_artist(&s_m, i));
            char f[400], w[400]; for (uint32_t k = 0; k < 200; k++) { history_song_path(&s_m, i, k, f, sizeof f); snprintf(w, sizeof w, "%s/Library/S%u.mp3", root, k); CHECK(!strcmp(f, w) && !strcmp(history_song_text(&s_m, i, k, HIST_PATH), w + strlen(root) + 1)); } }
        else if (e->songs == 2) { disc++; CHECK(!strcmp(history_added_of(&s_m, i), "Disc") && history_same_artist(&s_m, i)); }
        else if (e->kind == HIST_ADDED) lone++;
        else CHECK(e->kind == (H | R) && e->secs == 2060 && !*history_added_of(&s_m, i));
    }
    CHECK(big == 1 && disc == 1 && lone == 2);
    history_month_free(&s_m);
    /* played on the day it came: that line says so too; another song's, and another day's, don't */
    char came[400], old[400]; snprintf(came, sizeof came, "%s/Library/S7.mp3", root); snprintf(old, sizeof old, "%s/Library/Old.mp3", root);
    for (int i = 0; i < 3; i++) {
        if (i == 2 && y) hist_test_now += 86400;
        history_play_start(i == 1 ? "Old" : "S7", "A", "Album", i == 1 ? old : came, 40000);
        for (uint32_t t = 1000; t < 40000; t += 1000) { pass(1); history_play_pos(t); }
        history_play_end();
    }
    look(y, mo);
    uint32_t fresh = 0, plays = 0;
    for (uint32_t i = 0; i < s_m.n; i++) if (s_m.e[i].kind == H) { plays++; fresh += s_m.e[i].fresh; if (s_m.e[i].fresh) CHECK(!strcmp(history_text(&s_m, i, HIST_TITLE), "S7") && s_m.e[i].day == d); } else CHECK(!s_m.e[i].fresh);
    CHECK(plays == 3 && fresh == (y ? 1u : 2u) &&          /* without a date they are all on one page */
          s_m.added[d] == 204);
    history_month_free(&s_m);
    CHECK(history_clear());
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    snprintf(root, sizeof root, "%s/hist", argv[1]);
    mkdir(root, 0755);
    history_init(root);
    hist_month_t m;
    int y0, m0, y1, m1;

    /* no clock yet: kept in order, without a date */
    hist_test_up = 100;
    play("First", 200, 200);
    play("Skipped", 200, 12);                       /* too short to count */
    play("Second", 200, 90);
    history_play_end();
    CHECK(history_has_undated() && !history_range(&y0, &m0, &y1, &m1));
    CHECK(history_month(0, 0, &m) && m.n == 2 && !strcmp(history_text(&m, 1, HIST_TITLE), "Second") && m.e[1].secs == 90);
    history_month_free(&m);

    /* the clock is set: this session gets its real dates, across midnight and New Year */
    hist_test_now = at(2027, 1, 1, 0, 1);
    history_clock_was_set();
    CHECK(!history_has_undated() && history_range(&y0, &m0, &y1, &m1) && y0 == 2026 && m0 == 12 && y1 == 2026);
    CHECK(history_month(2026, 12, &m) && m.n == 2 && m.e[0].day == 31 && m.e[0].at == 23 * 3600 + 55 * 60 + 58);
    CHECK(!strcmp(history_text(&m, 0, HIST_ARTIST), "Björk") && !strcmp(history_text(&m, 0, HIST_ALBUM), "Post card"));
    char p[600];
    history_full_path(&m, 0, p, sizeof p);
    snprintf(path, sizeof path, "%s/Library/First.mp3", root);
    CHECK(!strcmp(p, path) && m.heard[31] == 290 && m.first[31] == 0 && m.first[32] == 2);
    history_month_free(&m);

    /* earlier sessions without a clock stay undated */
    hist_test_now = 0; hist_test_up = 5;
    play("Old", 100, 100); history_play_end();
    history_init(root);
    hist_test_up = 5;
    play("New", 100, 100); history_play_end();
    hist_test_now = at(2027, 1, 1, 9, 0);
    history_clock_was_set();
    CHECK(history_month(0, 0, &m) && m.n == 1 && !strcmp(history_text(&m, 0, HIST_TITLE), "Old"));
    history_month_free(&m);

    /* reopened in the middle = one listen; repeat = two; seeking isn't listening; short songs count at half */
    hist_test_now = at(2027, 2, 14, 12, 0);
    play("A", 200, 60);
    snprintf(path, sizeof path, "%s/Library/A.mp3", root);
    history_play_start("A", "", "", path, 200000);
    for (int i = 61; i <= 200; i++) { pass(1); history_play_pos((uint32_t)i * 1000); }
    play("A", 200, 40);
    history_play_pos(190000);
    play("Jingle", 20, 11);
    history_play_end();
    history_recorded("Taped", "Radio", "", "/elsewhere/x.m4a", 180000, 0);
    CHECK(history_month(2027, 2, &m) && m.n == 4 && m.e[0].secs == 200 && m.e[1].kind == HIST_RECORDED && m.e[2].secs == 40 && m.e[3].secs == 11);
    CHECK(m.recorded[14] == 1 && m.heard[14] == 251);
    history_month_free(&m);

    /* off = nothing written */
    history_enable(false);
    play("Secret", 100, 100); history_play_end();
    history_recorded("Secret", "", "", "x", 60000, 60000);
    history_enable(true);
    CHECK(history_month(2027, 2, &m) && m.n == 4);
    history_month_free(&m);

    /* a line cut off by a power failure costs only itself; a clock put back still sorts */
    snprintf(p, sizeof p, "%s/Sync/kitchen-3f2a/2027-02.tsv", root);
    CHECK(SHAPE(p, "(" SHAPE_DAY "|@\t[0-9]+)\t(played|recorded|added|played\\+recorded)\t[0-9]+(\t" SHAPE_TEXT "){7}\t[0-9]+"));
    CHECK(SHAPE(p, ".*\tplayed\t200\tA\tBjörk\tPost card\tLibrary/A\\.mp3\t.*\t200", ".*\tplayed\t.*", ".*\trecorded\t.*\tTaped\tRadio\t.*/elsewhere/x\\.m4a\t.*"));
    FILE *f = fopen(p, "ab");
    fputs("2027-02-14\t13:0", f);
    fclose(f);
    hist_test_now = at(2027, 2, 3, 8, 0);
    play("Earlier", 100, 100); history_play_end();
    CHECK(history_month(2027, 2, &m) && m.n == 5 && !strcmp(history_text(&m, 0, HIST_TITLE), "Earlier"));
    CHECK(m.first[3] == 0 && m.first[4] == 1 && m.first[14] == 1 && m.first[15] == 5);
    history_month_free(&m);

    CHECK(history_clear() && !history_has_undated() && !history_range(&y0, &m0, &y1, &m1));

    taped(2027, 3);
    taped(0, 0);
    /* across midnight: under the day it began */
    hist_test_now = at(2027, 3, 5, 23, 58);
    air("Late", "A", 240); history_play_end(); tape("Late", "A", 60);
    CHECK(look(2027, 3) == 1 && is(0, "Late", H | R, 240, true) && s_m.e[0].day == 5 && s_m.heard[5] == 240 && !s_m.recorded[6]);
    /* what was recorded aloud has been heard, for the shuffle too, now and after a restart */
    CHECK(history_clear()); s_n = 0; s_last = s_back = 0;
    history_on_played(told); tape("Aloud", "A", 60); CHECK(s_n == 1 && !strcmp(s_path, path));
    history_recorded("Silent", "A", "", "s.mp3", 60000, 0); CHECK(s_n == 1);
    history_on_played(NULL); s_path[0] = 0; history_played_all(told, NULL); CHECK(s_n == 2 && !strcmp(s_path, path));
    history_month_free(&s_m); CHECK(history_clear()); s_n = 0; s_last = 0;
    /* nothing but clips, thousands of them, reads in no time */
    hist_test_now = at(2027, 3, 1, 0, 5);
    snprintf(p, sizeof p, "%s/History/2027-03.tsv", root); f = fopen(p, "wb"); CHECK(f);
    for (int i = 0; i < 20000; i++) fprintf(f, "2027-03-%02d\t%02d:%02d:%02d\trecorded\t60\tClip\tMicrophones\tTape\tx.opus\n", 1 + i / 800, i % 800 / 60, i % 60, i % 60);
    fclose(f);
    double tj = ms(); CHECK(look(2027, 3) == 20000); printf("a month of 20000 clips in %.1f ms\n", ms() - tj);
    history_month_free(&s_m); CHECK(history_clear());

    /* 80 years at 7 hours a day: 120 songs a day */
    double t0 = ms();
    uint64_t total = 0, bytes = 0;
    for (int y = 2027; y < 2107; y++) for (int mo = 1; mo <= 12; mo++) {
        snprintf(p, sizeof p, "%s/History/%04d-%02d.tsv", root, y, mo);
        f = fopen(p, "wb");
        CHECK(f);
        for (int d = 1; d <= hist_days_in(y, mo); d++) for (int k = 0; k < 120; k++, total++)
            fprintf(f, "%04d-%02d-%02d\t%02d:%02d:00\tplayed\t210\tMidnight Harbour %d\tThe Dial Tones\tFM Summer\tLibrary/The Dial Tones/FM Summer/%02d Midnight Harbour.mp3\n",
                    y, mo, d, 12 + k * 210 / 3600, k * 210 / 60 % 60, k, k % 12);
        bytes += (uint64_t)ftell(f);
        fclose(f);
    }
    printf("%.1f million entries, %.0f MB, written in %.0f ms\n", total / 1e6, bytes / 1e6, ms() - t0);
    t0 = ms();
    CHECK(history_range(&y0, &m0, &y1, &m1) && y0 == 2027 && m0 == 1 && y1 == 2106 && m1 == 12);
    printf("first and last month found in %.1f ms\n", ms() - t0);
    t0 = ms();
    CHECK(history_month(2066, 7, &m) && m.n == 31 * 120 && m.heard[31] == 7 * 3600 && m.first[31] == 30 * 120);
    printf("a month 40 years back: %u entries in %.1f ms, %.0f KB of memory\n", m.n, ms() - t0, ((void)strlen(p), m.n * sizeof *m.e + bytes / 960) / 1e3);
    history_month_free(&m);
    hist_test_now = at(2106, 12, 31, 23, 0);
    t0 = ms();
    play("Encore", 200, 200); history_play_end();
    printf("one more entry in %.1f ms\n", ms() - t0);
    CHECK(history_month(2106, 12, &m) && m.n == 31 * 120 + 1);
    history_month_free(&m);
    /* all of it for the shuffle, in order; then one more as it is logged, the latest of all */
    t0 = ms();
    history_played_all(told, NULL);
    printf("all %u plays read back in %.0f ms\n", s_n, ms() - t0);
    CHECK(s_n >= total && !s_back && !strcmp(s_path, path));
    history_on_played(told);
    pass(60);
    uint32_t before = s_last, n0 = s_n;
    play("Skip", 200, 10); play("Bonus", 200, 200); history_play_end();
    CHECK(s_n == n0 + 1 && s_last > before && !strcmp(s_path, path) && strstr(path, "Bonus"));
    /* from something else in the room: a play like any other, at the time it began, and the line says so */
    pass(60); n0 = s_n; before = s_last;
    history_nearby("Bonus", "Björk", "Post", path, 200000, 3000, 20); CHECK(s_n == n0);          /* only for a moment */
    history_nearby("Bonus", "Björk", "Post", path, 200000, 150000, 170); CHECK(s_n == n0 + 1 && s_last && !strcmp(s_path, path));
    history_nearby("Bonus", "Björk", "Post", path, 200000, 40000, 45); CHECK(s_n == n0 + 1);        /* lost and found again: still that one */
    CHECK(history_month(2106, 12, &m));
    { int k = 0; for (uint32_t i = 0; i < m.n; i++) if (m.e[i].kind & HIST_NEARBY) { CHECK(m.e[i].kind == (HIST_HEARD | HIST_NEARBY) && !strcmp(history_text(&m, i, HIST_TITLE), "Bonus")); k++; } CHECK(k == 1); }
    history_month_free(&m);
    history_on_played(NULL);
    CHECK(history_clear() && !history_range(&y0, &m0, &y1, &m1));

    /* lines of every length, those too that just fill a buffer */
    hist_test_now = at(2026, 12, 5, 9, 0);
    for (int k = 1; k <= 300; k++) {
        char t[301];
        memset(t, 'a' + k % 26, (size_t)k); t[k] = 0;
        pass(400);
        history_recorded(t, "A", "B", "/x.m4a", 200000, 0);
    }
    CHECK(history_month(2026, 12, &m) && m.n == 300);
    for (uint32_t i = 0; i < m.n; i++) CHECK(strlen(history_text(&m, i, HIST_TITLE)) == i + 1 && !strcmp(history_text(&m, i, HIST_PATH), "/x.m4a") && !strcmp(history_text(&m, i, HIST_MS), "200000"));
    history_month_free(&m);
    CHECK(history_clear());

    CHECK(hist_weekday(2026, 12, 22) == 2 && hist_weekday(2024, 2, 29) == 4 && hist_days_in(2100, 2) == 28);
    puts("test_history OK");
    return 0;
}
