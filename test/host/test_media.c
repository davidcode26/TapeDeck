/*
 * Host test for audiofiles/media_read.c
 *   test_media OUT_DIR    (run after test_m4a/test_ogg have written their files)
 */
#include "audiofiles/media_read.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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

/* ---- Apple Lossless and Vorbis: files of our own, with what the reader looks at and noise for the sound ---- */
static uint8_t s_b[400000];
static size_t s_n, s_bit;
static void put(const void *p, size_t n) { memcpy(s_b + s_n, p, n); s_n += n; }
static void u32(uint32_t v) { put((const uint8_t[]){ (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v }, 4); }
static void zero(size_t n) { memset(s_b + s_n, 0, n); s_n += n; }
static size_t box(const char *type) { const size_t at = s_n; u32(0); put(type, 4); return at; }
static void end_box(size_t at) { const size_t n = s_n; s_n = at; u32((uint32_t)(n - at)); s_n = n; }
static void save(const char *path) { FILE *f = fopen(path, "wb"); CHECK(f && fwrite(s_b, 1, s_n, f) == s_n && !fclose(f)); }

enum { FRAMES = 40, LAST = 1000 };
static uint32_t size_of(int i) { return i == 3 ? 20000 : 500 + 37u * (uint32_t)i; }
static void make_alac(const char *path, uint32_t rate, uint8_t bits, bool quicktime)
{
    s_n = 0;
    const size_t moov = box("moov"), trak = box("trak"), mdia = box("mdia");
    size_t b = box("mdhd"); zero(12); u32(rate); u32((FRAMES - 1) * 4096 + LAST); zero(4); end_box(b);
    b = box("hdlr"); zero(8); put("soun", 4); zero(12); end_box(b);
    const size_t minf = box("minf"), stbl = box("stbl"), stsd = box("stsd");
    u32(0); u32(1);
    const size_t ent = box("alac");
    zero(8);
    put((const uint8_t[]){ 0, (uint8_t)quicktime, 0, 0, 0, 0, 0, 0, 0, 2, 0, bits, 0, 0, 0, 0 }, 16);
    u32(rate > 65535 ? 0 : rate << 16);
    if (quicktime) zero(16);
    const size_t wave = quicktime ? box("wave") : 0;
    b = box("alac"); u32(0); u32(4096); put((const uint8_t[]){ 0, bits, 40, 10, 14, 2, 0, 255 }, 8); u32(20000); u32(0); u32(rate); end_box(b);
    if (quicktime) end_box(wave);
    end_box(ent); end_box(stsd);
    b = box("stts"); u32(0); u32(2); u32(FRAMES - 1); u32(4096); u32(1); u32(LAST); end_box(b);
    b = box("stsc"); u32(0); u32(1); u32(1); u32(FRAMES); u32(1); end_box(b);
    b = box("stsz"); u32(0); u32(0); u32(FRAMES); for (int i = 0; i < FRAMES; i++) u32(size_of(i)); end_box(b);
    b = box("stco"); u32(0); u32(1); const size_t where = s_n; u32(0); end_box(b);
    end_box(stbl); end_box(minf); end_box(mdia); end_box(trak); end_box(moov);
    b = box("mdat");
    const size_t at = s_n;
    s_n = where; u32((uint32_t)at); s_n = at;
    for (int i = 0; i < FRAMES; i++) { memset(s_b + s_n, i + 1, size_of(i)); s_n += size_of(i); }
    end_box(b);
    save(path);
}

static void test_alac(const char *path)
{
    static uint8_t buf[MEDIA_FRAME_MAX];
    static const struct { uint32_t rate, out; uint8_t bits; bool qt; } k[] = { { 44100, 44100, 16, false }, { 48000, 48000, 24, true }, { 96000, 48000, 24, false }, { 176400, 44100, 24, false } };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) {
        make_alac(path, k[i].rate, k[i].bits, k[i].qt);
        const uint32_t div = k[i].rate / k[i].out, all = (FRAMES - 1) * 4096 + LAST;
        media_info_t mi;
        CHECK(media_probe(path, &mi) == 0 && mi.fmt == MF_ALAC && mi.sample_rate == k[i].out && mi.file_rate == k[i].rate && mi.bits == k[i].bits && mi.channels == 2);
        CHECK(mi.total_samples == all / div && mi.duration_ms == (uint32_t)((uint64_t)all * 1000 / k[i].rate) && mi.max_frame == 20000 && media_playable(&mi));
        media_reader_t *r = mr_open(path, &mi);
        CHECK(r && mi.alac[5] == k[i].bits);
        size_t len;
        uint32_t samples;
        for (int f = 0; f < FRAMES; f++) CHECK(mr_read(r, buf, sizeof buf, &len, &samples) == 1 && len == size_of(f) && buf[0] == f + 1 && buf[len - 1] == f + 1 && samples == 4096 / div);
        CHECK(mr_read(r, buf, sizeof buf, &len, &samples) == 0);
        const uint32_t ms = mi.duration_ms / 2;
        CHECK(mr_seek_ms(r, ms) == 0 && mr_read(r, buf, sizeof buf, &len, &samples) == 1);
        CHECK(buf[0] == 1 + (uint64_t)ms * k[i].rate / 1000 / 4096 && mr_raw_samples(r) == (uint64_t)buf[0] * 4096 / div);
        mr_close(r);
    }
    media_info_t mi;
    make_alac(path, 44100, 16, false);                       /* its last frames never arrived: it ends there, that is no fault of the card */
    CHECK(truncate(path, (off_t)(s_n - size_of(FRAMES - 1) - 10)) == 0);
    media_reader_t *r = mr_open(path, &mi);
    CHECK(r);
    size_t len;
    uint32_t samples;
    int n = 0, rc;
    while ((rc = mr_read(r, buf, sizeof buf, &len, &samples)) == 1) n++;
    CHECK(rc == 0 && n == FRAMES - 2 && mr_read(r, buf, sizeof buf, &len, &samples) == 0);
    mr_close(r);
    make_alac(path, 0, 16, false);
    CHECK(media_probe(path, &mi) != 0);
    make_alac(path, 44100, 16, false);
    puts("Apple Lossless: length, frames and seeks right, at 44.1 to 176.4 kHz");
}

static bool s_split;                                     /* the last packet of each page ends on the next one */
static void page(uint8_t flags, uint64_t granule, const uint8_t *d, const size_t *len, int n)
{
    put("OggS\0", 5); put(&flags, 1);
    for (int i = 0; i < 8; i++) s_b[s_n++] = (uint8_t)(granule >> (8 * i));
    put("TAPE", 4); zero(8);
    const size_t count = s_n++;
    s_b[count] = 0;
    size_t all = 0;
    for (int i = 0; i < n; i++) {
        size_t l = len[i];
        for (; l >= 255; l -= 255) { s_b[s_n++] = 255; s_b[count]++; }
        if (l || !s_split) { s_b[s_n++] = (uint8_t)l; s_b[count]++; }          /* 255 and no more: it goes on on the next page */
        all += len[i];
    }
    put(d, all);
}
static void bits(uint8_t *b, uint32_t v, int n) { for (int i = 0; i < n; i++, s_bit++) if (v >> i & 1) b[s_bit / 8] |= (uint8_t)(1 << (s_bit % 8)); }

/* packets go long, long, short, short …; what the third header holds before its modes is of no interest */
enum { PAGES = 60, PER = 10 };
static bool is_long(int i) { return i % 5 < 2; }
static size_t bytes_of(int i) { return is_long(i) ? 300 : s_split && i % PER == PER - 1 && i < PAGES * PER - 1 ? 295 : 40; }
static uint32_t half(int i) { return is_long(i) ? 1024 : 128; }
static uint64_t make_vorbis(const char *path, uint32_t rate, int modes, int junk)
{
    static uint8_t h[4096];
    memset(h, 0, sizeof h);
    s_n = 0;
    memcpy(h, "\1vorbis", 7);
    h[11] = 2;
    for (int i = 0; i < 4; i++) h[12 + i] = (uint8_t)(rate >> (8 * i));
    h[28] = 0xB8;                                        /* 256 and 2048 */
    h[29] = 1;
    page(2, 0, h, (const size_t[]){ 30 }, 1);
    static const char say[] = "\3vorbis\4\0\0\0Test\2\0\0\0\x0b\0\0\0TITLE=Wind!\x0c\0\0\0LYRICS=la la";
    uint8_t *setup = h + sizeof say - 1 + 1;
    memset(h, 0, sizeof h);
    memcpy(h, say, sizeof say - 1);
    h[sizeof say - 1] = 1;
    memcpy(setup, "\5vorbis", 7);
    s_bit = 7 * 8;
    for (int i = 0; i < junk; i++) bits(setup, (uint32_t)(i * 2654435761u >> 31), 1);
    bits(setup, (uint32_t)modes - 1, 6);
    for (int i = 0; i < modes; i++) { bits(setup, i == modes - 1, 1); bits(setup, 0, 32); bits(setup, (uint32_t)i, 8); }      /* only the last is long */
    bits(setup, 1, 1);
    page(0, 0, h, (const size_t[]){ sizeof say, (s_bit + 7) / 8 }, 2);
    uint64_t made = 0;
    for (int p = 0, i = 0; p < PAGES; p++) {
        static uint8_t d[PER * 400];
        size_t len[PER + 1], n = 0;
        const bool rest = s_split && p, on = s_split && p < PAGES - 1;
        uint64_t whole = 0;
        if (rest) { memset(d, (i - 1) & 255, n = len[0] = 40); }
        for (int q = rest; q < PER + rest; q++, i++) {
            whole = made;
            len[q] = bytes_of(i);
            memset(d + n, i & 255, len[q]);
            d[n] = (uint8_t)((is_long(i) ? modes - 1 : 0) << 1);
            n += len[q];
            if (i) made += (half(i - 1) + half(i)) / 2;
        }
        if (on) len[PER - 1 + rest] = 255;
        page((p == PAGES - 1 ? 4 : 0) | rest, p == PAGES - 1 ? made - 50 : on ? whole : made, d, len, PER + rest);                                        /* the last one ends early */
    }
    save(path);
    return made - 50;
}

static void test_vorbis(const char *path)
{
    static uint8_t buf[MEDIA_FRAME_MAX];
    static const struct { uint32_t rate; int modes, junk; bool split; } k[] = { { 44100, 2, 999, false }, { 48000, 1, 1004, false }, { 32000, 5, 1003, false }, { 44100, 2, 1001, false }, { 44100, 64, 1, false }, { 44100, 2, 999, true } };
    for (size_t t = 0; t < sizeof k / sizeof *k; t++) {
        const bool one = k[t].modes == 1;                /* every block is long */
        s_split = k[t].split;
        const uint64_t all = make_vorbis(path, k[t].rate, k[t].modes, k[t].junk);
        media_info_t mi;
        CHECK(media_probe(path, &mi) == 0 && mi.fmt == MF_VORBIS && mi.channels == 2 && mi.sample_rate == k[t].rate && !mi.vorbis[0]);
        CHECK(mi.total_samples == all && mi.duration_ms == all * 1000 / k[t].rate && !strcmp(mi.title, "Wind!") && media_playable(&mi));
        char *words = media_lyrics(path);
        CHECK(words && !strcmp(words, "la la"));
        free(words);
        media_reader_t *r = mr_open(path, &mi);
        CHECK(r && mi.vorbis_len[0] == 23 && mi.vorbis[0][4] == 2 && mi.vorbis_len[1] > 5);
        if (one) { mr_close(r); continue; }
        size_t len;
        uint32_t samples;
        uint64_t at = 0, begins[PAGES * PER];
        for (int i = 0; i < PAGES * PER; i++) {
            CHECK(mr_read(r, buf, sizeof buf, &len, &samples) == 1 && len == bytes_of(i) && samples == (i ? (half(i - 1) + half(i)) / 2 : 0));
            begins[i] = at;
            at += samples;
            if (i < PAGES * PER - 1 && !s_split) CHECK(mr_raw_samples(r) == at);
        }
        CHECK(mr_read(r, buf, sizeof buf, &len, &samples) == 0);
        for (uint32_t ms = 0; ms < mi.duration_ms; ms += 131) {
            CHECK(mr_seek_ms(r, ms) == 0);
            const uint64_t where = mr_raw_samples(r), want = (uint64_t)ms * k[t].rate / 1000;
            CHECK(where <= want && want - where < 20000);
            CHECK(mr_read(r, buf, sizeof buf, &len, &samples) == 1 && samples == 0);          /* the first only starts the decoder */
            int i = 0;                                   /* which one was that */
            while (i < PAGES * PER && (i % PER || (i ? begins[i] + (half(i - 1) + half(i)) / 2 : 0) != where)) i++;
            CHECK(i < PAGES * PER && len == bytes_of(i));
        }
        mr_close(r);
    }
    puts("Vorbis: length, tags, lyrics, packets and seeks right, with 1 to 64 modes");
}

/* whatever is in the file: no crash, and it comes to an end */
static void test_damaged(const char *path, const char *bad)
{
    static uint8_t buf[MEDIA_FRAME_MAX];
    size_t n;
    uint8_t *b = slurp(path, &n);
    srand(7);
    int opened = 0;
    for (int t = 0; t < 600; t++) {
        uint8_t was[4];
        size_t at[4];
        for (int i = 0; i < 4; i++) { at[i] = (size_t)rand() % (t & 1 ? 700 : n); was[i] = b[at[i]]; b[at[i]] = (uint8_t)rand(); }
        FILE *f = fopen(bad, "wb");
        CHECK(f && fwrite(b, 1, t % 3 ? n : (size_t)rand() % n, f) && !fclose(f));
        for (int i = 3; i >= 0; i--) b[at[i]] = was[i];
        media_info_t mi;
        media_reader_t *r = mr_open(bad, &mi);
        if (!r) continue;
        opened++;
        size_t len;
        uint32_t samples;
        int k = 0;
        while (mr_read(r, buf, sizeof buf, &len, &samples) == 1) CHECK(++k < 100000);
        mr_seek_ms(r, mi.duration_ms / 3);
        mr_read(r, buf, sizeof buf, &len, &samples);
        mr_close(r);
    }
    printf("  damaged in 600 ways: %d still open, none does harm\n", opened);
    remove(bad);
    free(b);
}

#include "make_wma.h"

static void test_wma(const char *path, const uint8_t *cover, size_t cover_len)
{
    static uint8_t buf[MEDIA_FRAME_MAX];
    media_info_t mi;
    uint8_t *img;
    size_t il, len;
    uint32_t samples;
    for (int way = 0; way < 5; way++) {
        asf_make(path, way, false, cover, cover_len);
        CHECK(media_probe(path, &mi) == 0 && mi.fmt == MF_WMA && mi.channels == 2 && mi.sample_rate == 44100 && mi.kbps == 128 && media_playable(&mi) && mi.duration_ms == asf_time(way, ASF_N));
        CHECK(!strcmp(mi.title, "Wind\xE2\x99\xBA!") && !strcmp(mi.artist, "Queen") && !strcmp(mi.album, "One") && !strcmp(mi.genre, "Rock") && !strncmp(mi.date, "1999", 4) && mi.track_no == 7 && mi.has_cover);
        CHECK(media_cover(path, &img, &il) == 0 && il == cover_len && !memcmp(img, cover, il)); free(img);
        char *words = media_lyrics(path); CHECK(words && !strcmp(words, "la\xC3\xA9")); free(words);
        media_reader_t *r = mr_open(path, &mi);
        CHECK(r);
        uint64_t at = 0;
        for (int i = 0; i < ASF_N; i++) {
            CHECK(mr_raw_samples(r) == at && mr_read(r, buf, sizeof buf, &len, &samples) == 1 && len == ASF_ALIGN && buf[1] == (uint8_t)i && buf[2] == i >> 8 && samples == (way == 4 ? 3 : 1) * 2048u);
            for (int k = 3; k < ASF_ALIGN; k++) CHECK(buf[k] == (uint8_t)(i * 31 + k * 7));
            at += samples;
        }
        CHECK(mr_read(r, buf, sizeof buf, &len, &samples) == 0);
        for (int j = 0; j < 200; j++) {                      /* the block that is said to be there is, and it is early enough for its first frame to be left out */
            const uint32_t ms = (uint32_t)(rand() % (int)mi.duration_ms);
            CHECK(mr_seek_ms(r, ms) == 0);
            const uint64_t is = mr_raw_samples(r);
            CHECK(mr_read(r, buf, sizeof buf, &len, &samples) == 1);
            const int i = buf[1] | buf[2] << 8;
            const uint64_t so = (uint64_t)i * (way == 4 ? 3 : 1) * 2048 + (way == 4 && i ? 2048 : 0);
            CHECK((way == 4 ? is == so : is + 50 > so && is < so + 50) && samples == (way == 4 ? (i ? 2 : 3) : 1) * 2048u);
            CHECK(is <= (uint64_t)ms * 44100 / 1000 && (uint64_t)ms * 44100 / 1000 - is < 2048u * 30);
        }
        mr_close(r);
    }
    asf_make(path, 0, true, cover, cover_len);
    CHECK(media_probe(path, &mi) == 0 && mi.locked && !media_playable(&mi) && !strcmp(mi.artist, "Queen"));       /* its name is there all the same */
    CHECK(mr_open(path, &mi) == NULL || !media_playable(&mi));
    asf_make(path, 1, false, cover, 3000);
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

    snprintf(p, sizeof p, "%s/lossless.m4a", out);
    snprintf(q, sizeof q, "%s/bad.m4a", out);
    test_alac(p);
    test_damaged(p, q);
    snprintf(p, sizeof p, "%s/vorbis.ogg", out);
    snprintf(q, sizeof q, "%s/bad.ogg", out);
    test_vorbis(p);
    test_damaged(p, q);
    snprintf(p, sizeof p, "%s/song.wma", out);
    snprintf(q, sizeof q, "%s/bad.wma", out);
    test_wma(p, cover, cl);
    test_damaged(p, q);
    puts("test_media OK");
    free(cover);
    return 0;
}
