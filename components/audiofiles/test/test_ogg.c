/*
 * Host test for audiofiles/ogg_opus_writer.c
 *   test_ogg PKTS_FILE COVER_JPEG PRE_SKIP VALID_SAMPLES OUT_DIR
 * PKTS_FILE holds <u16 little-endian length><Opus packet> records (oggdump.py caf2pkts).
 */
#include "audiofiles/ogg_opus_writer.h"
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
    uint8_t *b = malloc(*len);
    if (fread(b, 1, *len, f) != *len) { perror("read"); exit(2); }
    fclose(f);
    return b;
}

static size_t count_pkts(const uint8_t *p, size_t n)
{
    size_t c = 0;
    for (size_t o = 0; o + 2 <= n; o += 2 + (p[o] | p[o + 1] << 8)) c++;
    return c;
}

/* writes the first `limit` packets; sync_every > 0 calls oo_sync periodically */
static void feed(oo_writer_t *w, const uint8_t *p, size_t n, size_t limit, int sync_every)
{
    size_t i = 0;
    for (size_t o = 0; o + 2 <= n && i < limit; i++) {
        uint16_t len = (uint16_t)(p[o] | p[o + 1] << 8);
        CHECK(oo_write_packet(w, p + o + 2, len, 960) == 0);
        if (sync_every && (i + 1) % sync_every == 0) CHECK(oo_sync(w) == 0);
        o += 2u + len;
    }
}

int main(int argc, char **argv)
{
    if (argc != 6) { fprintf(stderr, "usage: test_ogg PKTS COVER PRE_SKIP VALID_SAMPLES OUT\n"); return 2; }
    size_t pk_len, cover_len;
    uint8_t *pk = slurp(argv[1], &pk_len);
    uint8_t *cover = slurp(argv[2], &cover_len);
    uint16_t pre = (uint16_t)atoi(argv[3]);
    uint64_t valid = strtoull(argv[4], NULL, 10);
    const char *out = argv[5];
    size_t npk = count_pkts(pk, pk_len);
    char path[512];

    uint32_t jw, jh;
    CHECK(oo_jpeg_size(cover, cover_len, &jw, &jh) && jw > 0 && jh > 0);

    rec_tags_t early = { .title = "Radio Song", .artist = "The Dial Tones" };
    rec_tags_t full = {
        .title = "Radio Song", .artist = "The Dial Tones", .album = "Late Night FM", .genre = "Synthpop",
        .comment = "Recorded by Tape Deck from Pixel 9 · AAC 256k → Opus 160k", .source = "Pixel 9", .encoder = "Tape Deck 0.2",
        .track_id = "c0ffee1234", .recorded = "2026-12-20T21:00:00", .track_no = 3, .track_total = 11,
        .cover_jpeg = cover, .cover_len = cover_len,
    };

    /* 1. Full file: early tags at open, complete tags + cover rewritten in place on close. */
    snprintf(path, sizeof path, "%s/full.opus", out);
    size_t reserve = oo_tags_size(&full) + 1024;
    oo_writer_t *w = oo_open(path, 2, 44100, pre, &early, reserve);
    CHECK(w);
    feed(w, pk, pk_len, npk, 50);
    CHECK(oo_samples(w) == (uint64_t)npk * 960);
    bool fit = false;
    CHECK(oo_close(w, &full, valid, &fit) == 0);
    CHECK(fit);
    printf("full.opus: %zu packets, trimmed to %llu samples\n", npk, (unsigned long long)valid);

    /* 2. Tags that outgrow the reserve keep the early tags, file stays valid. */
    snprintf(path, sizeof path, "%s/nofit.opus", out);
    w = oo_open(path, 2, 44100, pre, &early, 0);
    CHECK(w);
    feed(w, pk, pk_len, 100, 0);
    CHECK(oo_close(w, &full, 0, &fit) == 0);
    CHECK(!fit);

    /* 3. Close straight after a sync: last page gets patched with EOS + end granule. */
    snprintf(path, sizeof path, "%s/synced.opus", out);
    w = oo_open(path, 2, 48000, pre, &full, 0);
    CHECK(w);
    feed(w, pk, pk_len, 100, 0);
    CHECK(oo_sync(w) == 0);
    CHECK(oo_close(w, NULL, 100 * 960 - 500, NULL) == 0);

    /* 4. Power cut: half the packets synced, then a torn page. */
    snprintf(path, sizeof path, "%s/crash.opus", out);
    w = oo_open(path, 2, 44100, pre, &early, oo_tags_size(&full) + 1024);
    CHECK(w);
    feed(w, pk, pk_len, npk / 2, 25);
    CHECK(oo_sync(w) == 0);
    {
        size_t n;
        uint8_t *snap = slurp(path, &n);            /* what's on the card at the moment of the cut */
        char cpath[512];
        snprintf(cpath, sizeof cpath, "%s/crash.snapshot", out);
        FILE *f = fopen(cpath, "wb");
        fwrite(snap, 1, n, f);
        static const uint8_t torn[40] = "OggS\0\0half-written page goes here....";
        fwrite(torn, 1, sizeof torn, f);
        fclose(f);
        free(snap);
        oo_abort(w);
        CHECK(rename(cpath, path) == 0);
    }
    rec_tags_t rec = full;
    rec.partial = true;
    uint32_t dur = 0;
    CHECK(oo_recover(path, &rec, &dur) == 0);
    printf("crash.opus: recovered %u ms\n", dur);
    CHECK(dur > 4000 && dur < 6000);

    /* 5. Garbage is refused. */
    snprintf(path, sizeof path, "%s/junk.opus", out);
    FILE *f = fopen(path, "wb");
    fputs("not an ogg file", f);
    fclose(f);
    CHECK(oo_recover(path, NULL, &dur) != 0);

    puts("test_ogg OK");
    free(pk);
    free(cover);
    return 0;
}
