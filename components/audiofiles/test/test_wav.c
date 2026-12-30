/* WAV files: every depth, many channels, power cuts, over 4 GB; and halving 88.2 to 192 kHz. */
#include "../src/wav_file.c"
#include "audiofiles/pcm_conv.h"
#include "audiofiles/media_read.h"
#include <math.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static void put(uint8_t *p, float f, const wav_fmt_t *m)
{
    if (m->is_float) { memcpy(p, &f, 4); return; }
    int32_t v = (int32_t)lrint((double)f * 2147483647.0);
    for (int b = 0; b < m->bits / 8; b++) p[b] = (uint8_t)((uint32_t)v >> (32 - m->bits + 8 * b));
}

/* level of frequency f in x, dB below full scale */
static double level(const int16_t *x, size_t n, size_t step, double f, double rate)
{
    double s = 0, c = 0, w = 0;
    for (size_t i = 0; i < n; i++) {
        double h = 0.5 - 0.5 * cos(2 * M_PI * (double)i / (double)n), a = 2 * M_PI * f * (double)i / rate;
        s += h * x[i * step] * sin(a); c += h * x[i * step] * cos(a); w += h;
    }
    return 20 * log10(2 * sqrt(s * s + c * c) / w / 32768 + 1e-9);
}

/* seconds of sines: channel c at (c + 1) kHz, half of full scale */
static uint8_t *tone(const wav_fmt_t *m, size_t frames)
{
    size_t fb = wav_frame_bytes(m);
    uint8_t *b = malloc(frames * fb);
    for (size_t i = 0; i < frames; i++) for (int c = 0; c < m->channels; c++)
        put(b + i * fb + (size_t)c * m->bits / 8, 0.5f * (float)sin(2 * M_PI * 1000 * (c + 1) * (double)i / m->rate), m);
    return b;
}

/* the same samples as AIFF, and as AIFF-C with `kind`, behind a tag as iTunes writes it: what comes out is what the WAV gives */
static size_t be(uint8_t *p, uint32_t v, int n) { for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> 8 * (n - 1 - i)); return (size_t)n; }
static void aiff(const char *dir, const char *wav, const wav_fmt_t *m, const uint8_t *b, size_t n, const char *kind, bool before)
{
    char p[600]; snprintf(p, sizeof p, "%s/a.aif%s", dir, kind ? "c" : "f");
    const size_t fb = wav_frame_bytes(m), bytes = m->bits / 8, size = n * fb;
    uint8_t *d = malloc(size + 1), comm[64], tag[128];
    for (size_t i = 0; i < size; i += bytes) for (size_t j = 0; j < bytes; j++) d[i + j] = b[i + (kind && !strcmp(kind, "sowt") ? j : bytes - 1 - j)];
    d[size] = 0;
    size_t k = be(comm, m->channels, 2); k += be(comm + k, (uint32_t)n, 4); k += be(comm + k, m->bits, 2);
    int e = 31; uint32_t r = m->rate; while (!(r >> 31)) { r <<= 1; e--; }
    k += be(comm + k, (uint32_t)(16383 + e), 2); k += be(comm + k, r, 4); k += be(comm + k, 0, 4);
    if (kind) { memcpy(comm + k, kind, 4); k += 4; k += be(comm + k, 0, 2); }
    size_t t = 0; memcpy(tag, "ID3\3\0\0\0\0\0", 10); t = 10;
    static const char *const f[][2] = { { "TIT2", "Uit de tag" }, { "TPE1", "Someone" }, { "TALB", "A record" }, { "TRCK", "7/9" } };
    for (int i = 0; i < 4; i++) { const size_t l = strlen(f[i][1]) + 1; memcpy(tag + t, f[i][0], 4); be(tag + t + 4, (uint32_t)l, 4); tag[t + 8] = tag[t + 9] = tag[t + 10] = 0; memcpy(tag + t + 11, f[i][1], l - 1); t += 10 + l; }
    tag[9] = (uint8_t)(t - 10); if (t & 1) tag[t] = 0;
    FILE *o = fopen(p, "wb"); uint8_t h[16]; CHECK(o);
    memcpy(h, "FORM", 4); be(h + 4, (uint32_t)(4 + 8 + k + 16 + size + (size & 1) + 8 + t + (t & 1) + 14), 4); memcpy(h + 8, kind ? "AIFC" : "AIFF", 4); fwrite(h, 1, 12, o);
    fwrite("NAME\0\0\0\5Other\0", 1, 14, o);
    for (int i = 0; i < 2; i++) if (!i == before) { memcpy(h, "ID3 ", 4); be(h + 4, (uint32_t)t, 4); fwrite(h, 1, 8, o); fwrite(tag, 1, t + (t & 1), o); }
                                else { memcpy(h, "COMM", 4); be(h + 4, (uint32_t)k, 4); fwrite(h, 1, 8, o); fwrite(comm, 1, k, o); memcpy(h, "SSND", 4); be(h + 4, (uint32_t)size + 8, 4); memset(h + 8, 0, 8); fwrite(h, 1, 16, o); fwrite(d, 1, size + (size & 1), o); }
    CHECK(!fclose(o)); free(d);
    media_info_t mi, wi; media_reader_t *x = mr_open(p, &mi), *y = mr_open(wav, &wi); CHECK(x && y && mi.fmt == MF_AIFF && media_playable(&mi));
    CHECK(mi.total_samples == wi.total_samples && mi.sample_rate == wi.sample_rate && mi.channels == wi.channels && mi.duration_ms == wi.duration_ms && mi.file_rate == m->rate);
    CHECK(!strcmp(mi.title, "Uit de tag") && !strcmp(mi.artist, "Someone") && !strcmp(mi.album, "A record") && mi.track_no == 7 && !mi.ours);
    static uint8_t u[8192], v[8192]; size_t lu, lv; uint32_t su, sv; int a, c;
    for (int go = 0; go < 2; go++) {
        while (a = mr_read(x, u, sizeof u, &lu, &su), c = mr_read(y, v, sizeof v, &lv, &sv), a == 1 && c == 1) CHECK(lu == lv && su == sv && !memcmp(u, v, lu));
        CHECK(a == 0 && c == 0 && !mr_seek_ms(x, 400) && !mr_seek_ms(y, 400));
    }
    mr_close(x); mr_close(y);
    CHECK(!truncate(p, 300)); media_probe(p, &mi); CHECK(!truncate(p, 40)); CHECK(media_probe(p, &mi) != 0);        /* cut off */
    remove(p);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    char p[600];
    static const wav_fmt_t k[] = { { 48000, 2, 16, false }, { 16000, 1, 16, false }, { 44100, 1, 24, false }, { 96000, 8, 24, false },
                                   { 192000, 2, 32, false }, { 88200, 4, 24, false }, { 48000, 32, 16, false } };
    const rec_tags_t tags = { .title = "Dawn chorus", .artist = "Microphones", .album = "Tape 07", .genre = "Field Recording", .source = "Zoom H4n",
                              .recorded = "2026-12-22T06:10:00", .comment = "odd", .encoder = "Tape Deck", .track_no = 3 };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) {
        const wav_fmt_t *m = &k[i];
        size_t fb = wav_frame_bytes(m), n = m->rate + 7;               /* an odd length */
        uint8_t *b = tone(m, n);
        snprintf(p, sizeof p, "%s/w%zu.wav", argv[1], i);
        wav_writer_t *w = wav_open(p, m);
        CHECK(w);
        for (size_t at = 0; at < n;) { size_t t = n - at > 333 ? 333 : n - at; CHECK(wav_write(w, b + at * fb, t * fb) == 0); at += t; if (at % 9990 == 0) CHECK(wav_sync(w) == 0); }
        CHECK(wav_frames(w) == n && wav_close(w, &tags) == 0);

        bf_t *f = bf_open(p, BF_READ);
        wav_info_t wi;
        CHECK(wav_parse(f, &wi) == 0 && wi.frames == n && wi.fmt.channels == m->channels && wi.fmt.bits == m->bits && wi.fmt.rate == m->rate && wi.track_no == 3);
        CHECK(!strcmp(wi.title, tags.title) && !strcmp(wi.album, tags.album) && !strcmp(wi.recorded, tags.recorded));
        uint8_t *r = malloc(n * fb);
        CHECK(bf_seek(f, wi.data_off) == 0 && bf_read(f, r, n * fb) == n * fb && !memcmp(r, b, n * fb));    /* bit for bit */
        bf_close(f);

        aiff(argv[1], p, m, b, n, NULL, false);
        aiff(argv[1], p, m, b, n, m->bits == 16 ? "sowt" : m->bits == 24 ? "in24" : "in32", true);

        /* what the deck hears */
        media_info_t mi;
        CHECK(media_probe(p, &mi) == 0 && mi.fmt == MF_WAV && mi.channels == m->channels && mi.map.n == m->channels && mi.sample_rate <= 48000);
        CHECK(mi.duration_ms == (uint32_t)(n * 1000ull / m->rate) && !strcmp(mi.artist, "Microphones") && !strcmp(mi.source, "Zoom H4n"));
        media_reader_t *mr = mr_open(p, &mi);
        CHECK(mr);
        int16_t *pcm = malloc((n + 4096) * 2 * (m->channels > 2 ? m->channels : 2));
        size_t got = 0, len;
        uint32_t s;
        while (mr_read(mr, (uint8_t *)(pcm + got * mi.channels), 8192, &len, &s) == 1) got += s;
        CHECK(got >= mi.total_samples && got <= mi.total_samples + 1);
        for (int c = 0; c < mi.channels && c < 18; c++) {                /* channel c is a tone of c + 1 kHz */
            double l = level(pcm + 200 * mi.channels + c, got - 400, mi.channels, 1000 * (c + 1), mi.sample_rate);
            CHECK(fabs(l + 6.02) < 0.05);
        }
        CHECK(mr_seek_ms(mr, 500) == 0 && mr_pos_ms(mr) >= 499 && mr_pos_ms(mr) <= 500);
        CHECK(mr_raw_samples(mr) * 1000 / mi.sample_rate >= 499 && mr_read(mr, (uint8_t *)pcm, 8192, &len, &s) == 1);
        mr_close(mr);
        free(pcm);

        /* power cut 1/3 s after a sync: cut mid-frame, header behind the times, no tags */
        snprintf(p, sizeof p, "%s/cut%zu.wav", argv[1], i);
        w = wav_open(p, m);
        CHECK(wav_write(w, b, m->rate / 2 * fb) == 0 && wav_sync(w) == 0 && wav_write(w, b + m->rate / 2 * fb, m->rate / 3 * fb) == 0);
        uint64_t on_card = w->written;
        bf_flush(w->f); bf_close(w->f); writer_free(w);
        CHECK(truncate(p, (off_t)(DATA_AT + on_card - 1)) == 0);
        uint32_t ms;
        CHECK(wav_recover(p, &tags, &ms) == 0 && ms > 400 && media_probe(p, &mi) == 0 && mi.duration_ms == ms && !strcmp(mi.title, tags.title));
        uint32_t again;
        CHECK(wav_recover(p, &tags, &again) == 0 && again == ms);                  /* tags are not taken for sound */
        f = bf_open(p, BF_READ);
        size_t whole = (size_t)((on_card - 1) / fb * fb);
        CHECK(bf_seek(f, DATA_AT) == 0 && bf_read(f, r, whole) == whole && !memcmp(r, b, whole));
        bf_close(f);
        free(r);
        free(b);
    }

    /* over 4 GB (a file with a hole in it): RF64, both ways */
    const wav_fmt_t big = { 96000, 8, 24, false };
    snprintf(p, sizeof p, "%s/big.wav", argv[1]);
    bf_t *f = bf_open(p, BF_CREATE);
    uint64_t data = 5000000000ull / 24 * 24;
    CHECK(write_header(f, &big, 0, 0) == 0 && bf_close(f) == 0);
    CHECK(truncate(p, (off_t)(DATA_AT + data + 5)) == 0);
    uint32_t ms;
    CHECK(wav_recover(p, &tags, &ms) == 0 && ms == data / 24 * 1000 / 96000);
    media_info_t mi;
    CHECK(media_probe(p, &mi) == 0 && mi.duration_ms == ms && mi.channels == 8 && !mi.file_channels && !strcmp(mi.title, tags.title));
    f = bf_open(p, BF_READ);
    char id[5] = "";
    CHECK(bf_read(f, id, 4) == 4 && !strcmp(id, "RF64"));
    bf_close(f);

    /* a filter that keeps what can be heard and lets nothing fold back */
    static const uint32_t rates[] = { 96000, 192000, 88200 };
    for (int i = 0; i < 3; i++) {
        const wav_fmt_t m = { rates[i], 1, 32, true };
        const double out = rates[i] == 88200 ? 44100 : 48000;
        const double pass[] = { 100, 10000, 18000, 20000 }, stop[] = { out * 0.6, 35000, rates[i] * 0.47 };
        for (int k2 = 0; k2 < 7; k2++) {
            double hz = k2 < 4 ? pass[k2] * out / 48000 : stop[k2 - 4], seen = k2 < 4 ? hz : fabs(hz - out * round(hz / out));
            size_t n = rates[i] / 2;
            float *x = malloc(n * 4);
            for (size_t s = 0; s < n; s++) x[s] = 0.9f * (float)sin(2 * M_PI * hz * (double)s / rates[i]);
            pconv_t *pc = pconv_new(&m, 0, 1);
            int16_t *y = malloc(n * 2);
            size_t got = 0;
            for (size_t at = 0; at < n;) { size_t t = n - at > 777 ? 777 : n - at; got += pconv_run(pc, x + at, t, y + got); at += t; }
            CHECK(pconv_rate(pc) == out && llabs((long long)got - (long long)(n / pconv_div(&m))) <= 1);
            double l = level(y + 200, got - 400, 1, seen, out) - 20 * log10(0.9);
            if (k2 < 4) CHECK(fabs(l) < 0.05); else CHECK(l < -75);
            pconv_free(pc); free(x); free(y);
        }
    }

    /* rubbish */
    srand(1);
    snprintf(p, sizeof p, "%s/w3.wav", argv[1]);
    f = bf_open(p, BF_READ);
    uint8_t *b = malloc(6000), *c = malloc(6000);
    CHECK(bf_read(f, b, 6000) == 6000);
    bf_close(f);
    snprintf(p, sizeof p, "%s/bad.wav", argv[1]);
    for (int i = 0; i < 3000; i++) {
        memcpy(c, b, 6000);
        for (int j = 0; j < 1 + rand() % 6; j++) c[rand() % 100] = (uint8_t)rand();
        f = bf_open(p, BF_CREATE);
        bf_write(f, c, (size_t)(rand() % 6000));
        bf_close(f);
        media_reader_t *mr = mr_open(p, &mi);
        size_t len; uint32_t s; static uint8_t o[8192];
        for (int j = 0; mr && j < 9 && mr_read(mr, o, sizeof o, &len, &s) == 1; j++) {}
        mr_close(mr);
    }
    free(b);
    free(c);
    puts("test_wav OK");
    return 0;
}
