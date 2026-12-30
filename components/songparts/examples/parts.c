/*
 * The parts of a song, with their letters:    parts song.wav
 *
 * A WAV file with 16 bits. In place of a model it uses which tones are in each stretch and how loud they are at three heights: enough
 * to see how it works, but such a "model" can't tell a guitar from a piano. With CLAP or the like in its place the letters are far better.
 *
 *     cc -std=c11 -O2 -Iinclude -I../audioprints/include src/songparts.c src/cuts.c src/letters.c src/spectrum.c src/record.c ../audioprints/src/tones.c ../audioprints/src/print.c examples/parts.c -lm -o parts
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AUDIOPRINTS_OLD_PRINTS                /* still in use here, knowingly: audioprints/old.h */
#include "audioprints/tones.h"
#include "songparts/songparts.h"

static uint32_t le(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }

static int16_t *wav(const char *path, uint32_t *rate, int *channels, size_t *frames)
{
    FILE *f = fopen(path, "rb");
    uint8_t h[12], c[8], fmt[16];
    int16_t *pcm = NULL;
    *rate = 0;
    if (!f || fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) goto out;
    while (fread(c, 1, 8, f) == 8) {
        const uint32_t size = le(c + 4, 4);
        if (!memcmp(c, "fmt ", 4) && size >= 16) {
            if (fread(fmt, 1, 16, f) != 16 || le(fmt + 14, 2) != 16) goto out;
            *channels = (int)le(fmt + 2, 2);
            *rate = le(fmt + 4, 4);
            fseek(f, (long)(size - 16 + (size & 1)), SEEK_CUR);
        } else if (!memcmp(c, "data", 4) && *rate && *channels > 0) {
            *frames = size / 2 / (size_t)*channels;
            if ((pcm = malloc(*frames * (size_t)*channels * 2 + 2))) *frames = fread(pcm, (size_t)*channels * 2, *frames, f);
            break;
        } else fseek(f, (long)(size + (size & 1)), SEEK_CUR);
    }
out:
    if (f) fclose(f);
    if (!pcm) fprintf(stderr, "%s: not a WAV file with 16 bits\n", path);
    return pcm;
}

enum { DIM = TONES + 3 };
static void tone(void *arg, uint32_t n, const float v[TONES]) { (void)n; for (int i = 0; i < TONES; i++) ((float *)arg)[i] += v[i]; }

/* the place of a model: a vector for a stretch of sound */
static void model(const int16_t *pcm, size_t frames, int ch, uint32_t rate, float out[DIM])
{
    memset(out, 0, DIM * sizeof *out);
    tones_t *t = tones_create(rate, ch, tone, out);
    if (t) { tones_feed(t, pcm, frames); tones_destroy(t); }
    double e[3] = { 0 }, low = 0, mid = 0, len = 1e-9;
    for (size_t i = 0; i < frames; i++) {                    /* below 200 Hz, up to 2 kHz, above */
        const double x = pcm[i * (size_t)ch];
        low += (x - low) * (1 - exp(-6.283 * 200 / rate));
        mid += (x - mid) * (1 - exp(-6.283 * 2000 / rate));
        e[0] += low * low; e[1] += (mid - low) * (mid - low); e[2] += (x - mid) * (x - mid);
    }
    for (int i = 0; i < TONES; i++) len += (double)out[i] * out[i];
    for (int i = 0; i < TONES; i++) out[i] /= (float)sqrt(len);
    for (int i = 0; i < 3; i++) out[TONES + i] = (float)(0.1 * (log10(e[i] / (double)(frames + 1) + 1) - 5));
}

int main(int argc, char **argv)
{
    uint32_t rate;
    int ch = 0;
    size_t frames = 0;
    if (argc != 2) { fprintf(stderr, "parts song.wav\n"); return 2; }
    int16_t *pcm = wav(argv[1], &rate, &ch, &frames);
    songparts_t *s = pcm ? songparts_create(rate, ch) : NULL;
    if (!s) return 2;
    for (size_t at = 0; at < frames; at += 4096) songparts_feed(s, pcm + at * (size_t)ch, frames - at < 4096 ? frames - at : 4096);

    const songparts_listen_t *l;
    const int n = songparts_listens(s, &l);
    if (n < 1) { fprintf(stderr, "nothing to hear\n"); return 1; }
    float *v = malloc((size_t)n * DIM * sizeof *v), mean[DIM] = { 0 };
    if (!v) return 1;
    for (int i = 0; i < n; i++) {
        const size_t from = (size_t)(l[i].from * (float)rate), all = (size_t)(l[i].secs * (float)rate);
        model(pcm + from * (size_t)ch, from + all > frames ? frames - from : all, ch, rate, v + i * DIM);
        for (int k = 0; k < DIM; k++) mean[k] += v[i * DIM + k] / (float)n;      /* of this one song, since there are no others */
    }
    const songparts_part_t *p;
    const int parts = songparts_letters(s, v, DIM, mean, &p);
    char name[SONGPARTS_NAME];
    for (int i = 0; i < parts; i++)
        printf("%2d:%04.1f to %2d:%04.1f  %s\n", (int)p[i].from / 60, fmod(p[i].from, 60), (int)p[i].to / 60, fmod(p[i].to, 60), songparts_name(&p[i], name));
    songparts_destroy(s);
    free(v);
    free(pcm);
    return parts < 1;
}
