/* Through the reader and mac/codecs.c: a Vorbis file, against what Xiph's own program makes of it (the Mac's decoder leaves out the first 128 samples); from the middle; and damaged, which may give anything but a crash. */
#include "audiofiles/media_read.h"
#include "chip.h"
#include "decoder/impl/esp_vorbis_dec.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
static bool s_hush;
void chip_log(char level, const char *tag, const char *fmt, ...) { if (s_hush) return; va_list a; va_start(a, fmt); fprintf(stderr, "%c %s: ", level, tag); vfprintf(stderr, fmt, a); fputc('\n', stderr); va_end(a); }

time_t chip_time(time_t *t) { if (t) *t = 0; return 0; }
static void put(FILE *f, uint32_t v, int n) { for (; n; n--, v >>= 8) fputc((int)(v & 255), f); }
static void make(const char *path, uint32_t rate, uint32_t ch)
{
    FILE *f = fopen(path, "wb");
    const uint32_t n = 12 * rate + 777;
    CHECK(f);
    fputs("RIFF", f); put(f, 36 + n * 2 * ch, 4); fputs("WAVEfmt ", f); put(f, 16, 4); put(f, 1, 2); put(f, ch, 2); put(f, rate, 4); put(f, rate * 2 * ch, 4); put(f, 2 * ch, 2); put(f, 16, 2); fputs("data", f); put(f, n * 2 * ch, 4);
    for (uint32_t i = 0; i < n; i++) for (uint32_t c = 0; c < ch; c++) {                 /* tones, and a click every half second for the short blocks */
        const double t = (double)i / rate, hit = 14000 * exp(-300 * fmod(t, .5)) * sin(2 * M_PI * 1500 * t);
        const double hiss = (double)(rand() % 6000 - 3000) * (fmod(t, 4) > 2);          /* large packets, that go on over the end of a page */
        put(f, (uint16_t)(int16_t)lrint(hiss + 6000 * sin(2 * M_PI * (220 + 110 * c) * t) + 2500 * sin(2 * M_PI * 40 * t) + hit), 2);
    }
    fclose(f);
}

typedef struct { int16_t *p; size_t n, cap; } pcm_t;            /* in single numbers */
static void add(pcm_t *o, const int16_t *p, size_t n)
{
    if (o->n + n > o->cap) CHECK(o->p = realloc(o->p, (o->cap = 2 * o->cap + n) * 2));
    if (n) memcpy(o->p + o->n, p, 2 * n);
    o->n += n;
}

/* from_ms on; damage: in how many of 100 packets something is changed */
static pcm_t decode(const char *path, uint32_t from_ms, int damage, media_info_t *mi)
{
    pcm_t o = { 0 };
    media_reader_t *r = mr_open(path, mi);
    CHECK(r && mi->fmt == MF_VORBIS);
    esp_vorbis_dec_cfg_t c = { .info_header = (uint8_t *)(uintptr_t)mi->vorbis[0], .info_size = mi->vorbis_len[0], .setup_header = (uint8_t *)(uintptr_t)mi->vorbis[1], .setup_size = mi->vorbis_len[1] };
    void *d;
    CHECK(!esp_vorbis_dec_open(&c, sizeof c, &d));
    static uint8_t pk[MEDIA_FRAME_MAX];
    static int16_t out[8192 * 2];
    for (int turn = 0; turn < (from_ms ? 2 : 1); turn++) {         /* a jump in the middle of playing */
        size_t len;
        uint32_t samples;
        if (turn) { CHECK(!mr_seek_ms(r, from_ms)); esp_vorbis_dec_reset(d); o.n = 0; }
        for (int k = 0; (from_ms && !turn ? k < 40 : true) && mr_read(r, pk, sizeof pk, &len, &samples) > 0; k++) {
            const bool hurt = rand() % 100 < damage;
            if (hurt) { len = 1 + (size_t)rand() % len; for (int i = rand() % 9; i >= 0; i--) pk[(size_t)rand() % len] ^= (uint8_t)rand(); }
            uint8_t *own = malloc(len);                            /* so that reading past its end is seen */
            memcpy(own, pk, len);
            esp_audio_dec_in_raw_t in = { .buffer = own, .len = (uint32_t)len };
            esp_audio_dec_out_frame_t to = { .buffer = (uint8_t *)out, .len = 64 };
            esp_audio_dec_info_t di = { 0 };
            CHECK(esp_vorbis_dec_decode(d, &in, &to, &di) == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH && to.needed_size <= sizeof out);
            to.len = to.needed_size;
            const esp_audio_err_t e = esp_vorbis_dec_decode(d, &in, &to, &di);
            free(own);
            if (!damage) CHECK(!e && di.channel == mi->channels && (uint32_t)di.sample_rate == mi->sample_rate && (to.decoded_size == samples * 2u * mi->channels || !to.decoded_size || turn));
            add(&o, out, to.decoded_size / 2);
        }
    }
    esp_vorbis_dec_close(d);
    mr_close(r);
    return o;
}

int main(int argc, char **argv)
{
    if (argc == 5 && !strcmp(argv[1], "make")) { make(argv[2], (uint32_t)atoi(argv[3]), (uint32_t)atoi(argv[4])); return 0; }
    CHECK(argc == 3);
    media_info_t mi, wi;
    pcm_t a = decode(argv[1], 0, 0, &mi), b = { 0 };
    media_reader_t *w = mr_open(argv[2], &wi);
    CHECK(w && wi.fmt == MF_WAV && wi.channels == mi.channels && wi.sample_rate == mi.sample_rate);
    static uint8_t buf[MEDIA_FRAME_MAX];
    size_t len;
    uint32_t samples;
    while (mr_read(w, buf, sizeof buf, &len, &samples) > 0) add(&b, (int16_t *)buf, len / 2);
    mr_close(w);
    const size_t ch = mi.channels, n = a.n < b.n ? a.n : b.n;
    int worst = 0;
    double en = 0, es = 1;
    for (size_t i = 0; i < n; i++) { const int d = abs(a.p[i] - b.p[i]); if (d > worst) worst = d; en += (double)d * d; es += (double)b.p[i] * b.p[i]; }
    printf("%5u Hz, %zu ch: %zu samples, oggdec's %zu; the furthest %d of 32768 apart, %.0f dB", mi.sample_rate, ch, a.n / ch, b.n / ch, worst, 10 * log10((en + 1e-9) / es));
    CHECK(b.n && a.n >= b.n && a.n - b.n < 8192 * ch && worst <= 1);

    /* from several places on: its end is the end of the whole, the same to the last sample */
    const int jumps = mi.duration_ms > 60000 ? 6 : 24;
    for (int j = 1; j < jumps; j++) {
        pcm_t c = decode(argv[1], mi.duration_ms / (uint32_t)jumps * (uint32_t)j, 0, &mi);
        CHECK(c.n > 1024 * ch && c.n <= a.n);
        for (size_t i = 0; i < c.n; i++) CHECK(abs(c.p[c.n - 1 - i] - a.p[a.n - 1 - i]) <= 1);
        free(c.p);
    }
    printf("; the same after %d jumps\n", jumps - 1);
    s_hush = true;
    for (int i = 0; i < 6; i++) free(decode(argv[1], 0, 5 + 15 * i, &mi).p);
    free(a.p); free(b.p);
    return 0;
}
