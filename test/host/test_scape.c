/* Soundscapes: the text, the reader the player uses, seeking, long runs, and damaged files. */
#include "soundscapes/scape.h"
#include "audiofiles/media_read.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_bad;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); s_bad++; } } while (0)
static bool parse(const char *t, scape_t *s) { return scape_parse(t, strlen(t), s); }
static void put(const char *p, const char *t) { FILE *f = fopen(p, "wb"); CHECK(f); if (!f) exit(1); fputs(t, f); fclose(f); }
static double loud(media_reader_t *r, int blocks, int *peak)
{
    static uint8_t b[8192]; double e = 0; size_t n = 0;
    for (int i = 0; i < blocks; i++) {
        size_t len; uint32_t s;
        if (mr_read(r, b, sizeof b, &len, &s) != 1) break;
        const int16_t *p = (const int16_t *)(const void *)b;
        for (size_t k = 0; k < len / 2; k++) { e += (double)p[k] * p[k]; if (abs(p[k]) > *peak) *peak = abs(p[k]); }
        n += len / 2;
    }
    return n ? 10 * log10(e / n / 32768 / 32768 + 1e-12) : -120;
}

int main(int argc, char **argv)
{
    char path[512];
    snprintf(path, sizeof path, "%s/a.scape", argc > 1 ? argv[1] : ".");
    scape_t s;

    CHECK(!parse("", &s) && !parse("title = x\n", &s) && !parse("scene = desert\n", &s));
    CHECK(parse("\xEF\xBB\xBFscene=surf\r\n", &s) && s.seconds == 1800 && !s.clock && !s.given);
    CHECK(parse("# mine\n  Scene = surf  # yes\nTitle = High tide \nlength = 1.5 h\nsize = 0.4 > 0.9\nfar=7\nstraight = x\nnonsense = 3\nseed=8841\n", &s));
    CHECK(!strcmp(s.title, "High tide") && s.seconds == 5400 && s.seed == 8841 && s.given == (1u << SURF_SIZE | 1u << SURF_FAR));
    CHECK(s.from[SURF_SIZE] == 0.4f && s.to[SURF_SIZE] == 0.9f && s.from[SURF_FAR] == 1.f);
    CHECK(parse("scene=surf\nlength=90 s", &s) && s.seconds == 90);
    CHECK(parse("scene=surf\nlength=2000 h", &s) && s.seconds == SCAPE_LONGEST && parse("scene=surf\nlength=7 days", &s) && s.seconds == 604800);
    CHECK(parse("scene=surf\nlength=nan\nsize=nan", &s) && s.seconds == 1800 && s.from[SURF_SIZE] == 0.05f);

    /* written and read back */
    char t[1024]; scape_t back;
    CHECK(parse("scene=rain\ntitle=Mine\nlength=8 h\nrain=0.2 > 0.8\nroof=1\nthunder=0\nlevel=-3\nseed=7\ntime=now\nfade=15", &s) && scape_write(&s, t, sizeof t) && parse(t, &back));
    CHECK(back.scene == s.scene && !strcmp(back.title, "Mine") && back.seconds == 28800 && back.given == s.given && back.seed == 7 && back.level == -3 && back.fade == 15 && back.now && !memcmp(back.from, s.from, sizeof s.from) && !memcmp(back.to, s.to, sizeof s.to));
    CHECK(!scape_write(&s, t, 60));

    /* the morning of the recording: NOAA has high water at 9:27, 0.514 m */
    CHECK(parse("scene=surf\ntime=2025-10-03 09:27", &s) && s.clock && s.zone == -7.f && fabs(surf_tide(s.hour) - 0.514) < 0.08);
    CHECK(parse("scene=surf\ntime=2026-12-24 08:58", &s) && s.zone == -8.f && fabs(surf_tide(s.hour) - 1.306) < 0.9);
    CHECK(parse("scene=surf\ntime=2026-03-08 03:00", &s) && s.zone == -7.f);
    CHECK(parse("scene=surf\ntime=2026-03-07 12:00", &s) && s.zone == -8.f);
    CHECK(parse("scene=surf\ntime=2026-11-01 12:00", &s) && s.zone == -8.f);
    CHECK(parse("scene=surf\ntime=2026-10-31 12:00", &s) && s.zone == -7.f);
    CHECK(parse("scene=surf\ntime=2026-13-45", &s) && !s.clock);

    /* rain has settings of its own, and the scene may come last */
    CHECK(parse("rain = 0.2 > 0.8\nroof=1\nsize=0.4\ndistance=99\nscene = rain", &s) && s.scene == SCENE_RAIN && s.given == (1u << RAIN_RAIN | 1u << RAIN_ROOF | 1u << RAIN_DISTANCE));
    CHECK(s.from[RAIN_RAIN] == 0.2f && s.to[RAIN_RAIN] == 0.8f && s.from[RAIN_DISTANCE] == 20.f);
    CHECK(parse("scene=surf\nrain=1", &s) && s.scene == SCENE_SURF && !s.given);

    /* as the library and the player see it */
    put(path, "scene=surf\ntitle=Test\nlength=20 s\nseed=5\nfade=2\n");
    media_info_t mi;
    CHECK(media_probe(path, &mi) == 0 && mi.fmt == MF_SCAPE && mi.channels == 2 && mi.sample_rate == 48000 && mi.duration_ms == 20000 && !strcmp(mi.title, "Test") && media_playable(&mi));
    uint8_t *j = NULL, *j2 = NULL; size_t jn = 0, jn2 = 0;
    CHECK(mi.has_cover && media_cover(path, &j, &jn) == 0 && jn > 8000 && jn < 230000 && j[0] == 0xFF && j[1] == 0xD8 && j[jn - 2] == 0xFF && j[jn - 1] == 0xD9);
    CHECK(media_cover(path, &j2, &jn2) == 0 && jn == jn2 && !memcmp(j, j2, jn)); free(j); free(j2);
    media_reader_t *r = mr_open(path, NULL), *q = mr_open(path, NULL);
    CHECK(r && q);
    static uint8_t a[8192], b[8192];
    uint64_t total = 0;
    int first = -1, last = 0, same = 1;
    for (;;) {
        size_t la, lb; uint32_t sa, sb;
        const int x = mr_read(r, a, sizeof a, &la, &sa), y = mr_read(q, b, sizeof b, &lb, &sb);
        CHECK(x == y);
        if (x != 1) { CHECK(x == 0); break; }
        if (la != lb || memcmp(a, b, la)) same = 0;
        if (first < 0) first = abs(((int16_t *)(void *)a)[0]);
        last = abs(((int16_t *)(void *)a)[la / 2 - 1]);
        total += sa;
    }
    CHECK(same && total == 960000 && first <= 2 && last <= 40);          /* a seed gives the same sea; it fades in and out */
    CHECK(mr_seek_ms(r, 10000) == 0 && mr_pos_ms(r) == 10000 && mr_pos_exact(r));
    int pk = 0; CHECK(loud(r, 60, &pk) > -45);
    CHECK(mr_seek_ms(r, 99999999) == 0); { size_t l; uint32_t n; CHECK(mr_read(r, a, sizeof a, &l, &n) == 0); }
    mr_close(r); mr_close(q);

    /* from small to large; a night of it */
    put(path, "scene=surf\nlength=8 h\nseed=9\nsize=0.2 > 1\nstraight=0 > 1\n");
    r = mr_open(path, NULL); CHECK(r);
    double was = -99; int peak = 0;
    for (uint32_t h = 0; h < 8; h++) { mr_seek_ms(r, h * 3600000u + 60000); const double l = loud(r, 6000, &peak); printf("hour %u: %.1f dB\n", (unsigned)h, l); if (!h) was = l; else if (h == 7) CHECK(l > was + 4 && l < 0); }
    CHECK(peak < 32700); printf("highest sample %d\n", peak);
    mr_close(r);

    /* rain: the same drops for a seed, harder is louder, and a night of it on a metal roof with thunder stays within bounds */
    put(path, "scene=rain\ntitle=Rain\nlength=8 h\nseed=9\nrain=0.1 > 0.9\nroof=0.5\nthunder=1\ndistance=1\nwind=0.5\npuddles=1\ndrops=2\n");
    CHECK(media_probe(path, &mi) == 0 && mi.duration_ms == 28800000 && media_cover(path, &j, &jn) == 0 && jn > 8000 && jn < 230000); free(j);
    r = mr_open(path, NULL); q = mr_open(path, NULL); CHECK(r && q);
    same = 1;
    for (int i = 0; i < 400; i++) { size_t la, lb; uint32_t sa, sb; if (mr_read(r, a, sizeof a, &la, &sa) != 1 || mr_read(q, b, sizeof b, &lb, &sb) != 1 || la != lb || memcmp(a, b, la)) same = 0; }
    CHECK(same); mr_close(q);
    double soft = 0, hard = 0; peak = 0;
    for (uint32_t h = 0; h < 8; h++) { CHECK(mr_seek_ms(r, h * 3600000u + 60000) == 0); const double l = loud(r, 6000, &peak); printf("rain, hour %u: %.1f dB\n", (unsigned)h, l); CHECK(l > -60 && l < -3); if (h < 2) soft += l / 2; if (h > 5) hard += l / 2; }
    CHECK(hard > soft + 6 && peak < 32700); mr_close(r);

    /* a brook: the same bubbles for a seed, more water is louder, and at its fullest it stays within bounds */
    CHECK(parse("flow=0.2 > 0.9\nroof=1\nbubbles=9\nscene=brook", &s) && s.scene == SCENE_BROOK && s.given == (1u << BROOK_FLOW | 1u << BROOK_BUBBLES) && s.from[BROOK_BUBBLES] == 2.f && scape_write(&s, t, sizeof t) && parse(t, &back) && back.scene == SCENE_BROOK && back.to[BROOK_FLOW] == 0.9f);
    put(path, "scene=brook\nlength=8 h\nseed=9\nflow=0.05 > 1\nbubbles=2\ndeep=0 > 1\ngurgle=1\nfall=0 > 1\nchanges=1\n");
    r = mr_open(path, NULL); q = mr_open(path, NULL); CHECK(r && q);
    same = 1; for (int i = 0; i < 400; i++) { size_t la, lb; uint32_t sa, sb; if (mr_read(r, a, sizeof a, &la, &sa) != 1 || mr_read(q, b, sizeof b, &lb, &sb) != 1 || la != lb || memcmp(a, b, la)) same = 0; }
    CHECK(same); mr_close(q);
    double l0 = 0, l7 = 0; peak = 0;
    for (uint32_t h = 0; h < 8; h++) { CHECK(mr_seek_ms(r, h * 3600000u + 60000) == 0); l7 = loud(r, 3000, &peak); if (!h) l0 = l7; printf("brook, hour %u: %.1f dB\n", (unsigned)h, l7); CHECK(l7 > -60 && l7 < -8); }
    CHECK(l7 > l0 + 6 && peak < 32700); mr_close(r);

    /* as long as it goes: the last seconds are like the first, and it ends where it should */
    for (int k = 0; k < 3; k++) {
        const uint32_t all = SCAPE_LONGEST * 1000u;
        put(path, k == 2 ? "scene=brook\nlength=49 days\nseed=9\nchanges=0\nfade=0\n" : k ? "scene=rain\nlength=49 days\nseed=9\nchanges=0\nfade=0\n" : "scene=surf\nlength=49 days\nseed=9\nfade=0\n");
        media_info_t mi; r = mr_open(path, &mi); CHECK(r && mi.duration_ms == all);
        peak = 0; const double l0 = loud(r, 1500, &peak);
        CHECK(mr_seek_ms(r, all - 60000) == 0 && mr_pos_ms(r) == all - 60000);
        const double l1 = loud(r, 1500, &peak); printf("49 days, %s: %.1f dB, then %.1f dB\n", k == 2 ? "brook" : k ? "rain" : "surf", l0, l1);
        CHECK(fabs(l0 - l1) < 5 && peak < 32700 && mr_pos_ms(r) > all - 60000);
        CHECK(mr_seek_ms(r, all - 100) == 0); { size_t l; uint32_t n; int more = 0; while (mr_read(r, a, sizeof a, &l, &n) == 1) more++; CHECK(more && more < 20 && mr_pos_ms(r) == all); }
        mr_close(r);
    }
    /* and dry without anything to fall on */
    put(path, "scene=rain\nleaves=0\nground=0\nwind=0\nseed=2\nlength=1 min\n");
    r = mr_open(path, NULL); peak = 0; CHECK(r && loud(r, 500, &peak) < -80); mr_close(r);

    /* damaged files: no crash, whatever is in them */
    srand(3);
    static const char *const w[] = { "scene", "=", "surf", "rain", "brook", "flow", "fall", "\n", "thunder", "roof", "size", ">", "-1e39", "time", "2026-02-30 25:61", "length", "0", "inf", "#", " ", "\r", "peel", "period", "nan", "\0", "level", "999", "seed", "title", "\xff\xfe" };
    for (int i = 0; i < 20000; i++) {
        char t[600]; size_t n = 0;
        while (n < 560) { const char *x = w[rand() % (sizeof w / sizeof *w)]; const size_t l = strlen(x) ? strlen(x) : 1; memcpy(t + n, x, l); n += l; if (rand() % 40 == 0) break; }
        if (scape_parse(t, n, &s)) { CHECK(s.seconds >= 1 && s.seconds <= SCAPE_LONGEST); for (int c = 0; c < SCAPE_CONTROLS; c++) CHECK(isfinite(s.from[c]) && isfinite(s.to[c])); }
    }
    puts(s_bad ? "FAILED" : "soundscapes OK");
    return s_bad != 0;
}
