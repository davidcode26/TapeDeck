/* Host test for audiofiles/mp3_file.c:  test_mp3 OUT_DIR   (files from make_mp3s.py and lame) */
#include "audiofiles/media_read.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static char P[600];
static const char *dir;
static const char *path(const char *n) { snprintf(P, sizeof P, "%s/%s", dir, n); return P; }

static media_info_t probe(const char *n)
{
    media_info_t m;
    if (media_probe(path(n), &m)) { fprintf(stderr, "can't probe %s\n", n); exit(1); }
    printf("%-10s %u Hz %u ch %6u ms skip %4u \"%s\" / \"%s\" / \"%s\" / \"%s\" #%u/%u%s\n", n, m.sample_rate, m.channels, m.duration_ms,
           m.pre_skip, m.title, m.artist, m.album, m.genre, m.track_no, m.track_total, m.has_cover ? " +cover" : "");
    return m;
}

/* reads every frame; writes them to a file so another decoder can judge them */
static uint32_t frames(const char *n, const char *to)
{
    media_reader_t *r = mr_open(path(n), NULL);
    CHECK(r);
    FILE *o = to ? fopen(path(to), "wb") : NULL;
    static uint8_t b[4096];
    size_t len;
    uint32_t s, c = 0;
    int rc;
    while ((rc = mr_read(r, b, sizeof b, &len, &s)) == 1) {
        CHECK(len <= sizeof b && b[0] == 0xFF);
        if (o) fwrite(b, 1, len, o);
        c++;
    }
    CHECK(rc == 0);
    if (o) fclose(o);
    mr_close(r);
    return c;
}

/* seeks everywhere and compares the frame found with the same frame read in order */
static void seeks(const char *n, uint32_t tol_frames)
{
    static uint8_t all[20000][16];
    media_info_t mi;
    media_reader_t *r = mr_open(path(n), &mi);
    static uint8_t b[4096];
    size_t len;
    uint32_t s, c = 0, spf = 0, worst = 0;
    while (mr_read(r, b, sizeof b, &len, &s) == 1) { memcpy(all[c++], b + 40, 16); spf = s; }
    for (uint32_t ms = 0; ms < mi.duration_ms; ms += 1703) {
        CHECK(mr_seek_ms(r, ms) == 0);
        uint64_t raw = mr_raw_samples(r), want = (uint64_t)ms * mi.sample_rate / 1000 + mi.pre_skip;
        CHECK(raw <= want && want - raw <= 12 * spf);
        CHECK(mr_read(r, b, sizeof b, &len, &s) == 1);
        uint32_t f = (uint32_t)(raw / spf), best = UINT32_MAX;
        for (uint32_t i = 0; i < c; i++) if (!memcmp(all[i], b + 40, 16)) { uint32_t d = i > f ? i - f : f - i; if (d < best) best = d; }
        CHECK(best != UINT32_MAX);
        if (best > worst) worst = best;
    }
    printf("%-10s %u frames, seeks at most %u frames off, %s\n", n, c, worst, mr_pos_exact(r) ? "exact" : "estimated");
    CHECK(worst <= tol_frames);
    mr_close(r);
}

static void cover_is(const char *n, const uint8_t *want, size_t wl)
{
    uint8_t *img;
    size_t l;
    CHECK(media_cover(path(n), &img, &l) == 0 && l == wl && !memcmp(img, want, l));
    free(img);
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    dir = argv[1];
    static uint8_t cover[1 << 20];
    FILE *f = fopen(path("../cover.jpg"), "rb");
    CHECK(f);
    size_t cl = fread(cover, 1, sizeof cover, f);
    fclose(f);

    media_info_t m = probe("v23.mp3");
    CHECK(m.fmt == MF_MP3 && m.sample_rate == 44100 && m.channels == 2 && m.total_samples == 441000 * 6 && m.duration_ms == 60000);
    CHECK(!strcmp(m.title, "Jóga – 音楽") && !strcmp(m.artist, "Björk") && !strcmp(m.genre, "Rock") && m.track_no == 2 && m.track_total == 10);
    CHECK(!strcmp(m.date, "1997") && m.kbps >= 32 && !m.vbr);
    const uint16_t kbps = m.kbps;
    cover_is("v23.mp3", cover, cl);
    m = probe("v24.mp3");
    CHECK(!strcmp(m.title, "Été") && !strcmp(m.artist, "First") && !strcmp(m.genre, "Synthpop") && m.track_no == 7 && m.duration_ms == 60000);
    CHECK(!strcmp(m.date, "2003-05-06") && m.vbr && m.kbps >= 32);
    cover_is("v24.mp3", cover, cl);
    m = probe("itunes.mp3");
    CHECK(strlen(m.title) == 127 && !strcmp(m.artist, "Plain"));
    m = probe("v22.mp3");
    CHECK(!strcmp(m.title, "Old") && !strcmp(m.artist, "Timer"));
    cover_is("v22.mp3", cover, cl);
    m = probe("v1.mp3");
    CHECK(!strcmp(m.title, "Señor") && !strcmp(m.artist, "Los Uno") && !strcmp(m.album, "LP") && !strcmp(m.genre, "Jazz") && m.track_no == 5 && !strcmp(m.date, "1999") && m.kbps == kbps);
    char wm[37];
    CHECK(media_wm_album(path("wm.mp3"), wm) && !strcmp(wm, "04030201-0605-0807-090A-0B0C0D0E0F10") && !media_wm_album(path("wm0.mp3"), wm) && !media_wm_album(path("v23.mp3"), wm) && !media_wm_album(path("v1.mp3"), wm) && !media_wm_album(path("none.mp3"), wm));
    m = probe("junk.mp3");
    CHECK(!m.title[0]);
    m = probe("low.mp3");
    CHECK(m.sample_rate == 22050 && m.channels == 1 && m.duration_ms >= 10000 && m.duration_ms < 10100);
    m = probe("abr.mp3");                       /* no Xing header: length from the bitrate */
    CHECK(m.duration_ms > 59500 && m.duration_ms < 60500 && m.total_samples == 0);
    CHECK(media_probe(path("not.mp3"), &m) != 0 && media_probe(path("short.mp3"), &m) != 0);

    CHECK(frames("v23.mp3", "cbr_frames.mp3") == 2298 || !"frame count");
    CHECK(frames("junk.mp3", NULL) >= 2290);
    frames("v24.mp3", "vbr_frames.mp3");
    frames("low.mp3", NULL);
    seeks("v23.mp3", 1);
    seeks("abr.mp3", 1);
    seeks("v24.mp3", 40);                       /* VBR: by its 100-step table, within a second */
    puts("test_mp3 OK");
    return 0;
}
