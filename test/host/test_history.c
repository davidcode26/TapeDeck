/* The listening history:  test_history DIR  (TZ must be UTC) */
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
static void told(const char *p, uint32_t order) { if (order && order < s_last) s_back++; s_last = order; s_n++; snprintf(s_path, sizeof s_path, "%s", p); }
static char root[300], path[400];
static void play(const char *title, uint32_t dur_s, uint32_t heard_s)
{
    snprintf(path, sizeof path, "%s/Library/%s.mp3", root, title);
    history_play_start(title, "Björk", "Post\tcard", path, dur_s * 1000);
    for (uint32_t i = 1; i <= heard_s; i++) { pass(1); history_play_pos(i * 1000); }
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
    CHECK(!strcmp(p, path) && m.played[31] == 290 && m.first[31] == 0 && m.first[32] == 2);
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
    history_recorded("Taped", "Radio", "", "/elsewhere/x.m4a", 180000);
    CHECK(history_month(2027, 2, &m) && m.n == 4 && m.e[0].secs == 200 && m.e[1].kind == HIST_RECORDED && m.e[2].secs == 40 && m.e[3].secs == 11);
    CHECK(m.recorded[14] == 180 && m.played[14] == 251);
    history_month_free(&m);

    /* off = nothing written */
    history_enable(false);
    play("Secret", 100, 100); history_play_end();
    history_recorded("Secret", "", "", "x", 60000);
    history_enable(true);
    CHECK(history_month(2027, 2, &m) && m.n == 4);
    history_month_free(&m);

    /* a line cut off by a power failure costs only itself; a clock put back still sorts */
    snprintf(p, sizeof p, "%s/History/2027-02.tsv", root);
    FILE *f = fopen(p, "ab");
    fputs("2027-02-14\t13:0", f);
    fclose(f);
    hist_test_now = at(2027, 2, 3, 8, 0);
    play("Earlier", 100, 100); history_play_end();
    CHECK(history_month(2027, 2, &m) && m.n == 5 && !strcmp(history_text(&m, 0, HIST_TITLE), "Earlier"));
    CHECK(m.first[3] == 0 && m.first[4] == 1 && m.first[14] == 1 && m.first[15] == 5);
    history_month_free(&m);

    CHECK(history_clear() && !history_has_undated() && !history_range(&y0, &m0, &y1, &m1));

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
    CHECK(history_month(2066, 7, &m) && m.n == 31 * 120 && m.played[31] == 7 * 3600 && m.first[31] == 30 * 120);
    printf("a month 40 years back: %u entries in %.1f ms, %.0f KB of memory\n", m.n, ms() - t0, (strlen(p), m.n * sizeof *m.e + bytes / 960) / 1e3);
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
    history_on_played(NULL);
    CHECK(history_clear() && !history_range(&y0, &m0, &y1, &m1));

    CHECK(hist_weekday(2026, 12, 22) == 2 && hist_weekday(2024, 2, 29) == 4 && hist_days_in(2100, 2) == 28);
    puts("test_history OK");
    return 0;
}
