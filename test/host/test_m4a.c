/*
 * Host test for audiofiles/m4a_writer.c
 *   test_m4a AUS_FILE COVER_JPEG OUT_DIR
 * AUS_FILE holds <u16 little-endian length><AAC AU> records (see mp4dump.py aus).
 * Writes OUT_DIR/full.m4a (tagged) and OUT_DIR/crash.m4a (recovered after a simulated power cut).
 */
#include "audiofiles/m4a_writer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *slurp(const char *p, size_t *len)
{
    FILE *f = fopen(p, "rb");
    if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END); *len = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(*len);
    if (fread(b, 1, *len, f) != *len) { perror("read"); exit(2); }
    fclose(f);
    return b;
}

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

int main(int argc, char **argv)
{
    if (argc != 4) { fprintf(stderr, "usage: %s AUS COVER OUTDIR\n", argv[0]); return 2; }
    size_t aus_len, cover_len;
    uint8_t *aus = slurp(argv[1], &aus_len);
    uint8_t *cover = slurp(argv[2], &cover_len);
    char path[512];

    uint8_t asc[2];
    CHECK(m4a_aac_lc_asc(44100, 2, asc) == 2);
    CHECK(asc[0] == 0x12 && asc[1] == 0x10);     /* well-known AAC-LC 44.1 kHz stereo ASC */
    { uint8_t p[7]; CHECK(m4a_aac_plus_asc(24000, 2, p) == 5 && !memcmp(p, "\x13\x10\x56\xE5\x98", 5) && m4a_aac_plus_asc(24000, 1, p) == 7 && !memcmp(p, "\x13\x08\x56\xE5\x9D\x48\x80", 7)); }
    CHECK(m4a_aac_lc_asc(48000, 2, asc) == 2 && asc[0] == 0x11 && asc[1] == 0x90);
    CHECK(m4a_aac_lc_asc(12345, 2, asc) == 0);

    /* ---- 1. full write with tags ---- */
    m4a_aac_lc_asc(44100, 2, asc);
    snprintf(path, sizeof path, "%s/full.m4a", argv[3]);
    m4a_writer_t *w = m4a_open(path, 44100, 2, asc, 2);
    CHECK(w);
    size_t pos = 0; uint32_t n = 0;
    while (pos + 2 <= aus_len) {
        uint16_t len = (uint16_t)(aus[pos] | (aus[pos + 1] << 8));
        CHECK(m4a_write_au(w, aus + pos + 2, len) == 0);
        pos += 2 + len; n++;
        if (n % 215 == 0) CHECK(m4a_sync(w) == 0);   /* ~5 s at 44.1 kHz */
    }
    CHECK(m4a_au_count(w) == n);
    printf("wrote %u AUs, %u ms, %llu bytes\n", n, m4a_duration_ms(w), (unsigned long long)m4a_bytes(w));
    m4a_tags_t tags = {
        .title = "Midnight Static", .artist = "The Dial Tones", .album = "FM Summer", .genre = "Synthpop",
        .comment = "Recorded by Tape Deck from Pixel 9 · AAC 256k", .source = "Pixel 9", .encoder = "Tape Deck 0.1",
        .track_id = "c0ffee1234", .recorded = "2026-12-20T21:00:00", .track_no = 3, .track_total = 11,
        .partial = false, .cover_jpeg = cover, .cover_len = cover_len,
    };
    CHECK(m4a_close(w, &tags) == 0);

    /* ---- 2. simulated power cut half-way, then recovery ---- */
    snprintf(path, sizeof path, "%s/crash.m4a", argv[3]);
    w = m4a_open(path, 44100, 2, asc, 2);
    CHECK(w);
    pos = 0; uint32_t half = n / 2, k = 0;
    while (k < half) {
        uint16_t len = (uint16_t)(aus[pos] | (aus[pos + 1] << 8));
        CHECK(m4a_write_au(w, aus + pos + 2, len) == 0);
        pos += 2 + len; k++;
    }
    CHECK(m4a_sync(w) == 0);
    /* "Power cut": write a few more AUs to the journal only, as if data were lost. */
    for (int i = 0; i < 5; i++) {
        uint16_t len = 400;
        FILE *ix = fopen((snprintf(path, sizeof path, "%s/crash.m4a.idx", argv[3]), path), "ab");
        fwrite(&len, 2, 1, ix); fclose(ix);
    }
    snprintf(path, sizeof path, "%s/crash.m4a", argv[3]);
    uint32_t dur = 0;
    m4a_tags_t rtags = { .title = "Recovered", .artist = "The Dial Tones", .partial = true };
    CHECK(m4a_recover(path, &rtags, &dur) == 0);
    printf("recovered %u ms (expected %u AUs)\n", dur, half);
    CHECK(dur == (uint32_t)((uint64_t)half * 1024 * 1000 / 44100));
    /* leaked writer from the "crash" is intentional: the device would have rebooted */
    (void)w;
    puts("OK");
    return 0;
}
