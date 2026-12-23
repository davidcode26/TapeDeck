/*
 * Host test for src/play/media_read.c
 *   test_media OUT_DIR    (run after test_m4a/test_ogg have written their files)
 */
#include "play/media_read.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static uint8_t *slurp(const char *p, size_t *len)
{
    FILE *f = fopen(p, "rb");
    if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END);
    *len = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(*len ? *len : 1);
    if (fread(b, 1, *len, f) != *len) exit(2);
    fclose(f);
    return b;
}

/* reads every frame and compares with a <u16 len><bytes> record file */
static void compare_frames(const char *path, const char *records)
{
    size_t rl;
    uint8_t *rec = slurp(records, &rl);
    media_info_t mi;
    media_reader_t *r = mr_open(path, &mi);
    CHECK(r);
    uint8_t buf[8192];
    size_t len, o = 0, n = 0;
    uint32_t samples;
    int rc;
    while ((rc = mr_read(r, buf, sizeof buf, &len, &samples)) == 1) {
        CHECK(o + 2 <= rl);
        size_t want = rec[o] | rec[o + 1] << 8;
        CHECK(len == want && memcmp(buf, rec + o + 2, len) == 0);
        CHECK(samples > 0);
        o += 2 + want;
        n++;
    }
    CHECK(rc == 0 && o == rl);
    printf("%s: %zu frames identical to the writer's input\n", strrchr(path, '/') + 1, n);

    /* seek to 5 s and check position lands just before */
    CHECK(mr_seek_ms(r, 5000) == 0);
    uint32_t pos = mr_pos_ms(r);
    printf("  seek 5000 ms -> %u ms\n", pos);
    CHECK(pos <= 5000 && pos + 300 > 5000);
    CHECK(mr_read(r, buf, sizeof buf, &len, &samples) == 1);
    mr_close(r);
    free(rec);
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    const char *out = argv[1];
    char p[512], q[512];
    media_info_t mi;
    size_t cl, il;
    snprintf(p, sizeof p, "%s/cover.jpg", out);
    uint8_t *cover = slurp(p, &cl), *img;

    /* .m4a written by Tape Deck */
    snprintf(p, sizeof p, "%s/full.m4a", out);
    CHECK(media_probe(p, &mi) == 0);
    printf("full.m4a: %u Hz %u ch obj %u, %u ms, %u AUs (max %u B), \"%s\" / \"%s\" / \"%s\" #%u/%u%s\n",
           mi.sample_rate, mi.channels, mi.aac_object, mi.duration_ms, mi.frame_count, mi.max_frame,
           mi.title, mi.artist, mi.album, mi.track_no, mi.track_total, mi.has_cover ? " +cover" : "");
    CHECK(mi.fmt == MF_M4A && mi.sample_rate == 44100 && mi.channels == 2 && mi.aac_object == 2);
    CHECK(mi.frame_count == 433 && !strcmp(mi.title, "Midnight Static") && mi.track_no == 3 && mi.track_total == 11);
    CHECK(mi.has_cover && !mi.partial && !strcmp(mi.source, "Pixel 9"));
    printf("full.m4a: %u kbps, \"%s\"\n", mi.kbps, mi.date);
    CHECK(mi.kbps > 60 && mi.kbps < 400);
    CHECK(media_cover(p, &img, &il) == 0 && il == cl && !memcmp(img, cover, cl));
    free(img);
    snprintf(q, sizeof q, "%s/in.aus", out);
    compare_frames(p, q);

    snprintf(p, sizeof p, "%s/crash.m4a", out);
    CHECK(media_probe(p, &mi) == 0 && mi.partial);

    /* .m4a written by Apple (afconvert): no tags, Apple's box layout */
    snprintf(p, sizeof p, "%s/ref.m4a", out);
    CHECK(media_probe(p, &mi) == 0);
    printf("ref.m4a (Apple): %u Hz %u ch, %u ms, %u AUs, title \"%s\"\n", mi.sample_rate, mi.channels,
           mi.duration_ms, mi.frame_count, mi.title);
    CHECK(mi.sample_rate == 44100 && mi.channels == 2 && mi.frame_count >= 430 && !mi.has_cover);
    compare_frames(p, q);                       /* in.aus came from ref.m4a */

    /* .opus written by Tape Deck */
    snprintf(p, sizeof p, "%s/full.opus", out);
    CHECK(media_probe(p, &mi) == 0);
    printf("full.opus: %u ch, pre-skip %u, %u ms, \"%s\" / \"%s\" / \"%s\" #%u/%u%s\n", mi.channels, mi.pre_skip,
           mi.duration_ms, mi.title, mi.artist, mi.album, mi.track_no, mi.track_total, mi.has_cover ? " +cover" : "");
    CHECK(mi.fmt == MF_OPUS && mi.channels == 2 && mi.pre_skip == 312 && mi.duration_ms == 10000);
    CHECK(!strcmp(mi.album, "Late Night FM") && mi.track_no == 3 && mi.track_total == 11 && mi.has_cover && !strcmp(mi.source, "Pixel 9"));
    CHECK(media_cover(p, &img, &il) == 0 && il == cl && !memcmp(img, cover, cl));
    free(img);
    snprintf(q, sizeof q, "%s/in.pkts", out);
    compare_frames(p, q);

    snprintf(p, sizeof p, "%s/crash.opus", out);
    CHECK(media_probe(p, &mi) == 0 && mi.partial && mi.duration_ms == 5000);

    /* TOC parsing */
    uint8_t celt20 = (31 << 3) | 0, two = (31 << 3) | 1, silk60[2] = { (3 << 3) | 3, 3 };
    CHECK(opus_packet_samples(&celt20, 1) == 960 && opus_packet_samples(&two, 1) == 1920);
    CHECK(opus_packet_samples(silk60, 2) == 3 * 2880);

    CHECK(media_probe("/nonexistent.m4a", &mi) != 0);
    puts("test_media OK");
    free(cover);
    return 0;
}
