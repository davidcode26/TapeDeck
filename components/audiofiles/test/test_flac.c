/* FLAC: what we write comes back bit for bit, from any place, after power cuts and damage; and through the deck's reader.
 *   test_flac DIR            all that, leaving files for the real flac to check
 *   test_flac -d IN OUT      decodes a file to raw samples */
#include "audiofiles/flac_file.h"
#include "audiofiles/media_read.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static uint32_t s_seed = 1;
static uint32_t rnd(void) { s_seed ^= s_seed << 13; s_seed ^= s_seed >> 17; return s_seed ^= s_seed << 5; }

/* tones in noise, silence, full-scale noise, a square at the limits, 16 bits in 24, opposite channels: 4 kinds a second */
static uint8_t *sound(const wav_fmt_t *m, size_t n)
{
    uint8_t *b = malloc(n * wav_frame_bytes(m));
    const int32_t top = (1 << (m->bits - 1)) - 1;
    size_t o = 0;
    for (size_t i = 0; i < n; i++) for (int c = 0; c < m->channels; c++) {
        int32_t v;
        switch (i * 6 / n) {
        case 0: v = (int32_t)(top * (.4 * sin(2 * M_PI * 440 * (c / 2 + 1) * (double)i / m->rate) + .01 * (rnd() % 1000 / 500.0 - 1))); break;
        case 1: v = c == 1 ? 5 : 0; break;
        case 2: v = (int32_t)(rnd() >> 1) >> (31 - m->bits); if (rnd() & 1) v = -v - 1; break;
        case 3: v = (i / 50 + (size_t)c) & 1 ? top : -top - 1; break;
        case 4: v = (int32_t)((uint32_t)(int32_t)(.3 * (top >> 8) * sin(i * .01 * (c + 1))) << (m->bits - 16)); break;
        default: v = (int32_t)(top * .5 * sin(i * .02)); if (c & 1) v = -v; break;
        }
        for (int k = 0; k < m->bits / 8; k++) b[o++] = (uint8_t)((uint32_t)v >> (8 * k));
    }
    return b;
}

static uint8_t *load(const char *p, size_t *n) { FILE *f = fopen(p, "rb"); CHECK(f); fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); rewind(f); uint8_t *b = malloc(*n + 1); CHECK(fread(b, 1, *n, f) == *n); fclose(f); return b; }
static void save(const char *p, const uint8_t *b, size_t n) { FILE *f = fopen(p, "wb"); CHECK(f && fwrite(b, 1, n, f) == n); fclose(f); }

static int decode(const char *in, const char *out)
{
    bf_t *f = bf_open(in, BF_READ);
    flac_info_t fi;
    CHECK(f && flac_parse(f, &fi) == 0);
    flac_reader_t *r = flac_reader(f, &fi);
    CHECK(r);
    FILE *o = fopen(out, "wb");
    uint8_t b[1000 * 24];
    uint64_t n = 0;
    for (size_t got; (got = flac_read(r, b, 1000)); n += got) CHECK(fwrite(b, wav_frame_bytes(&fi.fmt), got, o) == got);
    CHECK(!fi.frames || n == fi.frames);
    flac_reader_free(r); fclose(o); bf_close(f);
    printf("%llu frames\n", (unsigned long long)n);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "-d")) return decode(argv[2], argv[3]);
    CHECK(argc == 2);
    char p[600], q[600];
    static uint8_t art[70000];
    memcpy(art, "\xFF\xD8\xFF\xE0", 4);
    for (size_t i = 4; i < sizeof art; i++) art[i] = (uint8_t)rnd();
    static const wav_fmt_t k[] = { { 48000, 2, 16, false }, { 44100, 2, 24, false }, { 16000, 1, 16, false }, { 96000, 8, 24, false }, { 192000, 4, 24, false },
                                   { 88200, 3, 16, false }, { 37800, 2, 16, false }, { 11111, 1, 24, false }, { 8000, 2, 24, false } };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) {
        const wav_fmt_t *m = &k[i];
        const size_t fb = wav_frame_bytes(m), n = m->rate * (m->rate < 20000 ? 40 : 3) / 2 * 2 + (i ? 7 : 4096 - m->rate * 3 % 4096);     /* the first: whole blocks */
        uint8_t *b = sound(m, n), *r = malloc(n * fb);
        rec_tags_t tags = { .title = "Dawn chörus", .artist = "Microphones", .album = "Tape 07", .genre = "Field Recording", .source = "Zoom H4n", .recorded = "2026-12-22T06:10:00",
                            .comment = "odd", .encoder = "Tape Deck", .track_no = 3, .track_total = 9, .cover_jpeg = i & 1 ? art : NULL, .cover_len = i & 1 ? sizeof art : 0 };
        snprintf(p, sizeof p, "%s/f%zu.flac", argv[1], i);
        flac_writer_t *w = flac_open(p, m, &tags);
        CHECK(w);
        for (size_t at = 0; at < n;) { size_t t = 1 + rnd() % 3000; if (t > n - at) t = n - at; CHECK(flac_write(w, b + at * fb, t * fb) == 0); at += t; if (rnd() % 20 == 0) CHECK(flac_sync(w) == 0); }
        CHECK(flac_frames(w) == n && flac_close(w, &tags) == 0);
        snprintf(q, sizeof q, "%s/f%zu.raw", argv[1], i);
        save(q, b, n * fb);

        bf_t *f = bf_open(p, BF_READ);
        flac_info_t fi;
        CHECK(flac_parse(f, &fi) == 0 && fi.frames == n && fi.fmt.channels == m->channels && fi.fmt.bits == m->bits && fi.fmt.rate == m->rate && fi.start >= 4096);
        CHECK(flac_count(f, &fi) == n);
        flac_reader_t *fr = flac_reader(f, &fi);
        for (size_t at = 0, got; at < n; at += got) { got = flac_read(fr, r + at * fb, 1 + rnd() % 9000); CHECK(got); }
        CHECK(!memcmp(r, b, n * fb) && flac_read(fr, r, 10) == 0);
        for (int s = 0; s < 60; s++) {
            const size_t at = rnd() % n, want = 5000 < n - at ? 5000 : n - at;
            CHECK(flac_seek(fr, at) == 0 && flac_read(fr, r, want) == want && !memcmp(r, b + at * fb, want * fb));
        }
        flac_reader_free(fr);
        const size_t size = (size_t)bf_size(f);
        bf_close(f);
        printf("%u Hz, %u ch, %u bit: %.0f%% of a WAV file\n", m->rate, m->channels, m->bits, 100.0 * (double)size / (double)(n * fb));

        /* the deck's reader: tags, cover, places, positions */
        media_info_t mi;
        CHECK(media_probe(p, &mi) == 0 && mi.fmt == MF_FLAC && mi.channels == m->channels && mi.sample_rate <= 48000 && media_playable(&mi));
        CHECK(!strcmp(mi.title, tags.title) && !strcmp(mi.source, tags.source) && !strcmp(mi.album, tags.album) && mi.track_no == 3 && mi.track_total == 9 && mi.has_cover == (i & 1));
        CHECK(mi.map.n == m->channels && (m->channels < 3 || mi.map.pos[0] == CP_NONE) && mi.duration_ms == (uint32_t)(n * 1000ull / m->rate));
        uint8_t *img = NULL; size_t il = 0;
        CHECK((media_cover(p, &img, &il) == 0) == (i & 1));
        if (i & 1) CHECK(il == sizeof art && !memcmp(img, art, il));
        free(img);
        media_reader_t *mr = mr_open(p, &mi);
        CHECK(mr);
        uint8_t buf[8192]; size_t len; uint32_t s; uint64_t all = 0;
        while (mr_read(mr, buf, sizeof buf, &len, &s) == 1) { if (m->bits == 16 && m->rate <= 48000) CHECK(!memcmp(buf, b + all * fb, len)); all += s; }
        CHECK(all >= mi.total_samples && all <= mi.total_samples + 1);
        CHECK(mr_seek_ms(mr, 700) == 0 && mr_pos_ms(mr) >= 699 && mr_pos_ms(mr) <= 700 && mr_read(mr, buf, sizeof buf, &len, &s) == 1);
        mr_close(mr);

        /* a power cut anywhere; then what is there is all right, and everything up to the last whole block */
        size_t fl; uint8_t *file = load(p, &fl);
        snprintf(q, sizeof q, "%s/cut%zu.flac", argv[1], i);
        for (int c = 0; c < 6; c++) {
            const size_t keep = c == 5 ? fl : fi.start + 200000 % (fl - fi.start) + rnd() % (fl - fi.start - 200000 % (fl - fi.start));
            memset(file + 8 + 10 + 4, 0, 4); file[8 + 13] &= 0xF0;                   /* no length yet */
            save(q, file, keep);
            CHECK(media_probe(q, &mi) == 0 && mi.total_samples && (c < 5 || mi.duration_ms == (uint32_t)(n * 1000ull / m->rate)));
            uint32_t ms = 0;
            rec_tags_t t2 = tags; t2.title = "Recovered"; t2.partial = true;
            CHECK(flac_recover(q, &t2, &ms) == 0 && media_probe(q, &mi) == 0 && !strcmp(mi.title, "Recovered") && mi.partial && ms == mi.duration_ms);
            f = bf_open(q, BF_READ); CHECK(flac_parse(f, &fi) == 0 && fi.frames && (c == 5 ? fi.frames == n : fi.frames % 4096 == 0));
            fr = flac_reader(f, &fi); CHECK(flac_read(fr, r, n) == fi.frames && !memcmp(r, b, fi.frames * fb));
            flac_reader_free(fr); bf_close(f);
        }
        free(file);

        /* a scratch: the block it is in goes silent, the rest stays in its place */
        file = load(p, &fl);
        for (size_t j = 0; j < 20; j++) file[fi.start + (fl - fi.start) / 2 + j] ^= 0x55;
        save(q, file, fl);
        f = bf_open(q, BF_READ); CHECK(flac_parse(f, &fi) == 0); fr = flac_reader(f, &fi);
        CHECK(flac_read(fr, r, n) == n);
        size_t bad = 0;
        for (size_t j = 0; j < n; j++) if (memcmp(r + j * fb, b + j * fb, fb)) bad++;
        CHECK(bad <= 8192 && !memcmp(r, b, 4096 * fb) && !memcmp(r + (n - 5) * fb, b + (n - 5) * fb, 5 * fb));
        flac_reader_free(fr); bf_close(f); free(file); free(b); free(r);
    }

    /* files damaged all over: no crash, no hang */
    snprintf(p, sizeof p, "%s/f2.flac", argv[1]);
    size_t fl; uint8_t *file = load(p, &fl), *x = malloc(fl);
    if (fl > 60000) fl = 60000;
    int readable = 0;
    snprintf(q, sizeof q, "%s/bad.flac", argv[1]);
    for (int i = 0; i < 1500; i++) {
        memcpy(x, file, fl);
        const int hits = 1 + (int)(rnd() % 30);
        for (int j = 0; j < hits; j++) x[i % 3 ? rnd() % fl : rnd() % 4200] = (uint8_t)rnd();
        save(q, x, i % 5 ? fl : rnd() % fl);
        media_info_t mi;
        media_reader_t *mr = mr_open(q, &mi);
        uint8_t *img = NULL; size_t il; media_cover(q, &img, &il); free(img); free(media_lyrics(q));
        if (!mr) continue;
        readable++;
        static uint8_t buf[65536]; size_t len; uint32_t s;
        mr_seek_ms(mr, rnd() % 5000);
        for (int j = 0; j < 40 && mr_read(mr, buf, sizeof buf, &len, &s) == 1; j++) CHECK(len <= sizeof buf);
        mr_close(mr);
    }
    printf("1500 damaged files, %d still playable\n", readable);
    remove(q); free(file); free(x);
    puts("test_flac OK");
}
