/* What the model hears: 64 bands of the sound, a hundred times a second, as CLAP was trained on it.
 *
 * The sound is brought to 48 kHz, in mono; a window of 1024 (Hann), one every 480; the bands lie from 50 Hz to 14 kHz as Slaney's
 * mel scale has them, in dB. Kept is this, not the sound: 12.8 KB a second. */
#include "inside.h"

#define N      1024
#define HOP    480
#define RATE   48000
#define BINS   (N / 2 + 1)
#define SIDE   24                                            /* samples on each side that a sample of the new rate is made of */
#define PHASES 640                                           /* places between two samples: at the usual rates there are no more. 160 from 44.1 kHz */
#define LIMIT  (16 * SIDE)                                   /* from 192 kHz it takes four times as many; and as much again as room */
#define FINE   256.0f                                        /* steps of a dB */

struct sp_spectrum {
    uint32_t rate;
    int      ch, side, phases;
    float   *sinc;                                           /* a row of 2 * side for each of them */
    float    in[LIMIT * 2];                                  /* the last samples, twice, so that they always lie in one row */
    int      at;
    uint64_t got, out;                                       /* samples that came, and that went on at 48 kHz */
    float    win[N], cosn[N / 2], sinn[N / 2];
    float    ring[N];
    float    re[N], im[N];
    bool     half;                                           /* a first frame waits in re for its second */
    uint16_t lo[SONGPARTS_BANDS], n[SONGPARTS_BANDS];
    float    weight[2 * BINS];
    int16_t *frame;                                          /* SONGPARTS_BANDS each */
    int      frames, room;
    bool     no;
};

static double mel(double hz) { return hz < 1000 ? hz * 3 / 200 : 15 + log(hz / 1000) * 27 / log(6.4); }
static double hertz(double m) { return m < 15 ? m * 200 / 3 : 1000 * exp((m - 15) * log(6.4) / 27); }

sp_spectrum_t *sp_spectrum_create(uint32_t rate, int channels)
{
    sp_spectrum_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    const double wide = rate > RATE ? (double)rate / RATE : 1, cut = 0.95 / wide;
    s->rate = rate;
    s->ch = channels;
    s->side = 2 * (int)ceil(SIDE / 2 * wide);
    const int taps = 2 * s->side;
    uint32_t common = rate, rest = RATE;
    while (rest) { const uint32_t c = common % rest; common = rest; rest = c; }
    s->phases = RATE / common < PHASES ? (int)(RATE / common) : PHASES;
    if (!(s->sinc = malloc((size_t)s->phases * (size_t)taps * sizeof *s->sinc))) { free(s); return NULL; }
    for (int p = 0; p < s->phases; p++) {
        double sum = 0;
        float *row = s->sinc + p * taps;
        for (int i = 0; i < taps; i++) {
            const double x = i - s->side + 1 - (double)p / s->phases, w = cos(M_PI * x / taps), y = fabs(x) >= s->side ? 0 : w * w * (fabs(x) < 1e-9 ? cut : sin(M_PI * cut * x) / (M_PI * x));
            row[i] = (float)y;
            sum += y;
        }
        for (int i = 0; i < taps; i++) row[i] = (float)(row[i] / sum);
    }
    for (int i = 0; i < N; i++) s->win[i] = (float)(0.5 - 0.5 * cos(2 * M_PI * i / N));
    for (int i = 0; i < N / 2; i++) { s->cosn[i] = (float)cos(2 * M_PI * i / N); s->sinn[i] = (float)sin(2 * M_PI * i / N); }
    const double a = mel(50), step = (mel(14000) - a) / (SONGPARTS_BANDS + 1);
    int all = 0;
    for (int b = 0; b < SONGPARTS_BANDS; b++) {
        const double l = hertz(a + b * step), c = hertz(a + (b + 1) * step), r = hertz(a + (b + 2) * step);
        for (int i = 0; i < BINS; i++) {
            const double f = (double)i * RATE / N, y = fmin((f - l) / (c - l), (r - f) / (r - c));
            if (y <= 0) continue;
            if (!s->n[b]++) s->lo[b] = (uint16_t)i;
            s->weight[all++] = (float)(y * 2 / (r - l));
        }
    }
    return s;
}

void sp_spectrum_destroy(sp_spectrum_t *s)
{
    if (!s) return;
    free(s->sinc);
    free(s->frame);
    free(s);
}

static void fft(sp_spectrum_t *s)
{
    float *re = s->re, *im = s->im;
    for (int i = 1, j = 0; i < N; i++) {
        int bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { float x = re[i]; re[i] = re[j]; re[j] = x; x = im[i]; im[i] = im[j]; im[j] = x; }
    }
    for (int len = 2; len <= N; len <<= 1) {
        const int half = len / 2, step = N / len;
        for (int i = 0; i < N; i += len) for (int k = 0; k < half; k++) {
            const float c = s->cosn[k * step], d = s->sinn[k * step];
            float *a = re + i + k, *b = im + i + k;
            const float x = a[half] * c + b[half] * d, y = b[half] * c - a[half] * d;
            a[half] = *a - x; b[half] = *b - y;
            *a += x; *b += y;
        }
    }
}

/* two frames at once: both are real, so one goes in as the imaginary part of the other */
static void bands(sp_spectrum_t *s, int frames)
{
    if (s->no) return;
    if (s->frames + 2 > s->room) {
        const int room = s->room + s->room / 2 + 3000;
        int16_t *p = realloc(s->frame, (size_t)room * SONGPARTS_BANDS * sizeof *p);
        if (!p) { s->no = true; return; }
        s->frame = p;
        s->room = room;
    }
    fft(s);
    for (int two = 0; two < frames; two++, s->frames++) {
        const float *w = s->weight, sign = two ? -1 : 1;
        int16_t *out = s->frame + (size_t)s->frames * SONGPARTS_BANDS;
        for (int b = 0; b < SONGPARTS_BANDS; b++) {
            float sum = 0;
            for (int i = s->lo[b], z = i + s->n[b]; i < z; i++) {
                const int j = (N - i) % N;
                const float x = s->re[i] + sign * s->re[j], y = s->im[i] - sign * s->im[j];
                sum += 0.25f * (x * x + y * y) * *w++;
            }
            out[b] = (int16_t)lrintf(FINE * fminf(10 * log10f(fmaxf(sum, 1e-10f)), 127));
        }
    }
}

/* a sample at 48 kHz. The middle of frame k lies at sample 480 k */
static void put(sp_spectrum_t *s, float x)
{
    s->ring[s->out++ % N] = x;
    if (s->out < N / 2 || (s->out - N / 2) % HOP) return;
    float *to = s->half ? s->im : s->re;
    for (int i = 0; i < N; i++) to[i] = s->win[i] * s->ring[(s->out + (uint64_t)i) % N];
    if (s->half) bands(s, 2);
    s->half = !s->half;
}

static void push(sp_spectrum_t *s, float x)
{
    const int taps = 2 * s->side;
    s->in[s->at] = s->in[s->at + taps] = x;
    s->at = (s->at + 1) % taps;
    s->got++;
    if (s->rate == RATE) { put(s, x); return; }
    /* the sample at 48 kHz that lies between the two in the middle */
    for (;;) {
        const uint64_t t = s->out * s->rate, whole = t / RATE;
        if (whole + (uint64_t)s->side >= s->got) return;
        const float *a = s->sinc + (size_t)(t % RATE * (uint64_t)s->phases / RATE) * (size_t)taps, *in = s->in + s->at;
        float y[4] = { 0 };                                  /* four sums side by side: taps is a multiple of 4 */
        for (int i = 0; i < taps; i += 4) for (int k = 0; k < 4; k++) y[k] += in[i + k] * a[i + k];
        put(s, y[0] + y[1] + y[2] + y[3]);
    }
}

bool sp_spectrum_feed(sp_spectrum_t *s, const int16_t *pcm, size_t frames)
{
    for (; frames; frames--, pcm += s->ch) push(s, (s->ch == 2 ? 0.5f * ((float)pcm[0] + (float)pcm[1]) : (float)pcm[0]) / 32768);
    return !s->no;
}

/* silence, until all that came has gone through */
bool sp_spectrum_end(sp_spectrum_t *s)
{
    const uint64_t all = s->got * RATE / s->rate;
    while (s->out < all + N / 2 + HOP) push(s, 0);
    if (s->half) { memset(s->im, 0, sizeof s->im); bands(s, 1); s->half = false; }
    return !s->no;
}

/* A stretch of less than 10 s is heard as often as it goes into them, with silence behind */
void sp_spectrum_get(const sp_spectrum_t *s, float from, float secs, float *out)
{
    const double hop = (double)HOP / RATE;
    const int times = secs > 0 ? (int)(SONGPARTS_LONGEST / secs + 1e-4f) : 0;
    for (int k = 0; k < SONGPARTS_FRAMES; k++, out += SONGPARTS_BANDS) {
        const double t = k * hop, in = times > 1 ? fmod(t, secs) : t;
        const long f = lrint((from + in) / hop);
        const bool any = f >= 0 && f < s->frames && t <= (double)secs * times + hop / 2;
        for (int b = 0; b < SONGPARTS_BANDS; b++) out[b] = any ? (float)s->frame[(size_t)f * SONGPARTS_BANDS + (size_t)b] / FINE : -100;
    }
}
