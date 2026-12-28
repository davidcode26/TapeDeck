/* SongParts with made-up songs: chords whose changes and repeats are known. The "model" is a vector for each kind of sound, with noise. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clap_says.h"
#include "songparts/record.h"
#include "songparts/songparts.h"

static int s_bad;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); s_bad++; } } while (0)

enum { DIM = 48 };
typedef struct { char kind; float secs; } sect_t;            /* ' ': silence */

static uint32_t s_seed = 1;
static float chance(void) { s_seed = s_seed * 1664525u + 1013904223u; return (float)(s_seed >> 8) / (float)(1 << 24) * 2 - 1; }

/* each kind has eight chords of its own, half a second each */
static int16_t sound(char kind, double t)
{
    static const float step[8][3] = { { 0, 4, 7 }, { 5, 9, 12 }, { 7, 11, 14 }, { 2, 5, 9 }, { 0, 3, 7 }, { 9, 12, 16 }, { 4, 7, 11 }, { 5, 8, 12 } };
    if (kind == ' ') return 0;
    const int k = kind - 'A', at = (int)(t * 2) % 8;
    double x = 0;
    for (int i = 0; i < 3; i++) {
        const double f = 220 * pow(2, (step[(at * (k * 2 + 1) + k) % 8][i] + k * 3.4) / 12);
        for (int h = 1; h <= 3; h++) x += sin(2 * M_PI * f * h * t) / (h + k % 3);
    }
    return (int16_t)(x * 2600);
}

static songparts_t *song(const sect_t *s, int n, uint32_t rate, int ch, size_t chunk)
{
    songparts_t *p = songparts_create(rate, ch);
    int16_t *buf = malloc(chunk * (size_t)ch * 2);
    size_t fill = 0;
    double t = 0;
    CHECK(p && buf);
    for (int i = 0; i < n; i++) for (size_t k = 0, all = (size_t)(s[i].secs * (float)rate); k < all; k++, t += 1.0 / rate) {
        const int16_t x = sound(s[i].kind, t);
        for (int c = 0; c < ch; c++) buf[fill * (size_t)ch + (size_t)c] = x;
        if (++fill == chunk) { CHECK(songparts_feed(p, buf, fill)); fill = 0; }
    }
    if (fill) CHECK(songparts_feed(p, buf, fill));
    free(buf);
    return p;
}

static char kind_at(const sect_t *s, int n, float t) { float a = 0; for (int i = 0; i < n; i++) if (t < (a += s[i].secs)) return s[i].kind; return s[n - 1].kind; }

/* what a model would say: each kind has its own direction, all have one in common */
static float *model(songparts_t *p, const sect_t *s, int n, float noise, float mean[DIM])
{
    const songparts_listen_t *l;
    const int k = songparts_listens(p, &l);
    float *v = malloc((size_t)(k + 1) * DIM * sizeof *v);
    for (int i = 0; i < DIM; i++) mean[i] = i % 3 ? 0.4f : -0.2f;
    for (int j = 0; j < k; j++) {
        const char c = kind_at(s, n, l[j].from + l[j].secs / 2);
        for (int i = 0; i < DIM; i++) v[j * DIM + i] = mean[i] + (c != ' ' && i % 6 == c - 'A' ? 0.3f : 0) + noise * chance();
    }
    return v;
}

/* the letters, one after the other: "ABA|A" with | between two songs of one file */
static char *letters(songparts_t *p, const float *v, const float *mean, char *to)
{
    const songparts_part_t *q;
    const int n = songparts_letters(p, v, DIM, mean, &q);
    char name[SONGPARTS_NAME];
    *to = 0;
    for (int i = 0; i < n; i++) { if (i && q[i].song != q[i - 1].song) strcat(to, "|"); strcat(to, songparts_name(&q[i], name)); }
    return to;
}

/* what the model hears, against what CLAP's own code makes of the same sound. off: in dB, at most; what is 50 dB below the loudest doesn't matter at another rate */
static void spectrum(uint32_t rate, int ch, float off, float floor)
{
    songparts_t *p = songparts_create(rate, ch);
    CHECK(songparts_spectra(p));
    const size_t all = 14u * rate;
    for (size_t i = 0; i < all; i++) {
        const double t = (double)i / rate;
        const int16_t x = (int16_t)(6000 * sin(2 * M_PI * 440 * t) + 3000 * sin(2 * M_PI * (700 * t + 150 * t * t)) + 1500 * sin(2 * M_PI * 9000 * t) * ((int)t % 2)), two[2] = { x, x };
        CHECK(songparts_feed(p, two, 1));
    }
    static float s[SONGPARTS_FRAMES][SONGPARTS_BANDS];
    float worst = 0;
    for (int k = 0; k < 2; k++) {
        const songparts_listen_t l = { .from = k ? 3 : 2, .secs = k ? 3.5f : 10 };
        CHECK(songparts_spectrum(p, &l, s[0]));
        for (int m = 0; m < 6; m++) for (int b = 0; b < SONGPARTS_BANDS; b++) {
            const float want = k ? s_short[m][b] : s_long[m][b], is = s[s_moment[m]][b];
            if (rate < 30000 && b > 52) continue;            /* above 10 kHz there is nothing in such a file */
            if (want > floor || is > floor) worst = fmaxf(worst, fabsf(want - is));
        }
    }
    printf("  spectrum from %u Hz: at most %.2f dB off\n", rate, worst);
    CHECK(worst < off);
    songparts_destroy(p);
}

/* a "model" that hears which bands are loud, and counts */
static bool hear(void *arg, const float *s, float *v)
{
    if (++*(int *)arg > 1000) return false;
    float len = 0;
    for (int b = 0; b < SONGPARTS_BANDS; b++) {
        v[b] = 0;
        for (int k = 0; k < SONGPARTS_FRAMES; k++) v[b] += (s[k * SONGPARTS_BANDS + b] + 100) / 100 / SONGPARTS_FRAMES;
        len += v[b] * v[b];
    }
    for (int b = 0; b < SONGPARTS_BANDS; b++) v[b] /= sqrtf(len);
    return true;
}

static uint8_t *described(const sect_t *s, int n, uint32_t rate, int *asked, size_t *size)
{
    static float base[SONGPARTS_SOUND * SONGPARTS_BANDS], mean[SONGPARTS_BANDS];
    for (int i = 0; i < SONGPARTS_SOUND; i++) base[i * SONGPARTS_BANDS + i % SONGPARTS_BANDS] = i < SONGPARTS_BANDS ? 1 : 0;
    for (int i = 0; i < SONGPARTS_BANDS; i++) mean[i] = 0.125f;
    const songparts_model_t m = { .hear = hear, .arg = asked, .dim = SONGPARTS_BANDS, .mean = mean, .base = base, .version = 7 };
    songparts_t *p = songparts_create(rate, 1);
    CHECK(songparts_spectra(p));
    double t = 0;
    for (int i = 0; i < n; i++) for (size_t k = 0, all = (size_t)(s[i].secs * (float)rate); k < all; k++, t += 1.0 / rate) { const int16_t x = sound(s[i].kind, t); songparts_feed(p, &x, 1); }
    uint8_t *r = songparts_describe(p, &m, size);
    songparts_destroy(p);
    return r;
}

static void records(void)
{
    static const sect_t A[] = { { 'A', 31 }, { 'C', 24 }, { 'A', 27 }, { ' ', 60 }, { 'C', 40 } };
    int asked = 0;
    size_t size, other;
    uint8_t *r = described(A, 5, 32000, &asked, &size), *q = described(A, 2, 44100, &(int){ 0 }, &other);
    CHECK(r && q && songparts_record_ok(r, size) && songparts_record_ok(q, other) && songparts_record_model(r) == 7);
    if (!r || !q) return;
    songparts_part_t p[5];
    int of[5];
    const int n = songparts_record_parts(r);
    CHECK(n == 4 && songparts_record_sounds(r) == 3 && asked >= 10 && asked < 20);
    for (int i = 0; i < n && i < 5; i++) of[i] = songparts_record_part(r, i, &p[i]);
    { float all = 0, by = 0; for (int k = 0; k < songparts_record_sounds(r); k++) all += songparts_record_secs(r, k); for (int i = 0; i < n; i++) by += p[i].to - p[i].from; CHECK(n <= 5 && fabsf(all - by) < 1e-3f && songparts_record_secs(r, of[0]) >= p[0].to - p[0].from - 1e-3f); }
    CHECK(n == 4 && p[0].letter == 0 && p[1].letter == 1 && p[2].letter == 0 && p[3].letter == 0 && p[3].song == 1 && p[0].from == 0 && fabsf(p[3].from - 142) < 1.5f);
    CHECK(n == 4 && of[0] == of[2] && of[0] != of[1] && of[3] == 2);
    /* the same sound in another file, and another one */
    const float same = songparts_alike(songparts_record_sound(r, 0), songparts_record_sound(q, 0)), not_ = songparts_alike(songparts_record_sound(r, 0), songparts_record_sound(q, 1));
    printf("  records: %zu bytes for %d parts; the same sound %.2f, another %.2f\n", size, n, same, not_);
    CHECK(same > 0.98f && not_ < 0.93f && fabsf(songparts_alike(songparts_record_sound(r, 1), songparts_record_sound(r, 1)) - 1) < 1e-5f);
    {   /* the fast way gives what plain C gives, wherever the sounds lie */
        int8_t v[2 * SONGPARTS_SOUND + 7];
        unsigned x = 5;
        for (size_t i = 0; i < sizeof v; i++) { x = x * 1103515245u + 12345u; v[i] = (int8_t)(x >> 16); }
        for (int o = 0; o < 7; o++) CHECK(songparts_alike(v + o, v + SONGPARTS_SOUND + 6 - o) == songparts_alike_plain(v + o, v + SONGPARTS_SOUND + 6 - o));
        CHECK(songparts_alike(v + 3, v + 3) == songparts_alike_plain(v + 3, v + 3));
        songparts_ask_t q;
        songparts_ask(&q, v + 1);
        for (int o = 0; o < 7; o++) CHECK(songparts_alike_ask(&q, v + SONGPARTS_SOUND + o, songparts_sum(v + SONGPARTS_SOUND + o)) == songparts_alike_plain(v + 1, v + SONGPARTS_SOUND + o));
    }
    /* broken ones */
    for (size_t k = 0; k < size; k++) CHECK(!songparts_record_ok(r, k));
    r[12 + 8] = 9;
    CHECK(!songparts_record_ok(r, size));
    free(r);
    free(q);
    /* silence has a record; a model that fails has none, nor has a song without spectra */
    static const sect_t hush[] = { { ' ', 20 } };
    asked = 0;
    CHECK((r = described(hush, 1, 16000, &asked, &size)) && songparts_record_ok(r, size) && !asked);
    free(r);
    asked = 1000;
    CHECK(!described(A, 5, 16000, &asked, &size));
    songparts_t *s = songparts_create(16000, 1);
    const songparts_model_t m = { .hear = hear, .arg = &asked, .dim = SONGPARTS_BANDS };
    CHECK(!songparts_describe(s, &m, &size));
    songparts_destroy(s);
    s = songparts_create(16000, 1);                          /* nothing at all */
    CHECK(songparts_spectra(s) && (r = songparts_describe(s, &m, &size)) && songparts_record_ok(r, size) && !songparts_record_parts(r));
    free(r);
    songparts_destroy(s);
}

int main(void)
{
    spectrum(48000, 1, 0.05f, -100);
    spectrum(48000, 2, 0.05f, -100);
    spectrum(44100, 1, 0.5f, -35);
    spectrum(96000, 2, 0.5f, -35);
    spectrum(22050, 1, 0.5f, -35);
    spectrum(37800, 1, 0.5f, -35);
    records();
    char text[400];
    float mean[DIM];
    const songparts_piece_t *pc;
    const songparts_listen_t *l;
    const songparts_part_t *q;

    /* a song in five parts, three kinds; at several rates, in stereo and in odd pieces */
    static const sect_t A[] = { { 'A', 31 }, { 'B', 24 }, { 'A', 27 }, { 'C', 22 }, { 'B', 25 } };
    static const struct { uint32_t rate; int ch; size_t chunk; } how[] = { { 48000, 2, 4096 }, { 44100, 1, 1 }, { 22050, 2, 777 }, { 11025, 1, 100000 }, { 8000, 1, 13 } };
    for (size_t h = 0; h < sizeof how / sizeof *how; h++) {
        songparts_t *p = song(A, 5, how[h].rate, how[h].ch, how[h].chunk);
        const int n = songparts_pieces(p, &pc);
        float edge = 0;
        for (int i = 0; i < 4; i++) {
            edge += A[i].secs;
            float off = 99;
            for (int j = 1; j < n; j++) { off = fminf(off, fabsf(pc[j].from - edge)); off = fminf(off, fabsf(pc[j - 1].to - edge)); }
            CHECK(off < 0.4f);
        }
        CHECK(n >= 5 && pc[0].from == 0 && fabsf(pc[n - 1].to - 129) < 0.01f);
        const int k = songparts_listens(p, &l);
        for (int j = 0; j < k; j++) {
            CHECK(l[j].secs > 0 && l[j].secs <= SONGPARTS_LONGEST && l[j].loud > 0.03f && l[j].loud < 0.5f);
            CHECK(l[j].from >= pc[l[j].piece].from - 0.001f && l[j].from + l[j].secs <= pc[l[j].piece].to + 0.001f);
            CHECK(!j || l[j].piece >= l[j - 1].piece);
        }
        float *v = model(p, A, 5, 0.04f, mean);
        CHECK(!strcmp(letters(p, v, mean, text), "ABACB"));
        if (strcmp(text, "ABACB")) printf("  %u Hz: %s\n", how[h].rate, text);
        const int parts = songparts_letters(p, v, DIM, mean, &q);
        CHECK(parts == 5 && q[0].from == 0 && fabsf(q[4].to - 129) < 0.01f);
        for (int i = 1; i < parts; i++) CHECK(q[i].from >= q[i - 1].to - 0.001f && q[i].from - q[i - 1].to < 7);
        /* a letter has one sound; two letters have two */
        float a[DIM], b[DIM], c[DIM];
        CHECK(songparts_sound(p, 0, a) && songparts_sound(p, 2, b) && songparts_sound(p, 1, c) && !songparts_sound(p, 5, c) && !songparts_sound(p, -1, c));
        float ab = 0, ac = 0, aa = 0;
        for (int i = 0; i < DIM; i++) { ab += a[i] * b[i]; ac += a[i] * c[i]; aa += a[i] * a[i]; }
        CHECK(fabsf(aa - 1) < 1e-3f && fabsf(ab - 1) < 1e-3f && ac < 0.5f);
        free(v);
        songparts_destroy(p);
    }

    /* a silence in the middle of a song is none of its parts; after a long one another song begins, at A again */
    static const sect_t B[] = { { 'A', 40 }, { ' ', 15 }, { 'B', 35 } }, H[] = { { 'A', 40 }, { 'B', 30 }, { ' ', 90 }, { 'C', 45 } };
    songparts_t *p = song(B, 3, 16000, 1, 999);
    float *v = model(p, B, 3, 0.04f, mean);
    CHECK(!strcmp(letters(p, v, mean, text), "AB"));
    CHECK(songparts_letters(p, v, DIM, mean, &q) == 2 && fabsf(q[0].to - 40) < 1.5f && fabsf(q[1].from - 55) < 1.5f);
    free(v);
    songparts_destroy(p);
    p = song(H, 4, 16000, 1, 999);
    v = model(p, H, 4, 0.04f, mean);
    CHECK(!strcmp(letters(p, v, mean, text), "AB|A"));
    CHECK(songparts_letters(p, v, DIM, mean, &q) == 3 && q[2].song == 1 && fabsf(q[1].to - 70) < 1.5f && fabsf(q[2].from - 160) < 1.5f);
    float a[DIM], c[DIM], ac = 0;                            /* the A of one song is not the A of the other */
    CHECK(songparts_sound(p, 0, a) && songparts_sound(p, 2, c));
    for (int i = 0; i < DIM; i++) ac += a[i] * c[i];
    CHECK(ac < 0.5f);
    free(v);
    songparts_destroy(p);

    /* fades: in, out, and a dip between two songs. They are between the parts; a part that is only quieter is still one */
    static const struct { float at[6], db[6]; const char *want; float from, to; } fade[] = {
        { { 0, 15, 113, 125, 129, 130 }, { -60, 0, 0, -50, -80, -80 }, "ABACB", 13, 114 },
        { { 0, 31, 31.1f, 55, 55.1f, 130 }, { 0, 0, -12, -12, 0, 0 }, "ABACB", 0, 129 },
    };
    for (size_t f = 0; f < sizeof fade / sizeof *fade; f++) {
        enum { RATE = 16000 };
        p = songparts_create(RATE, 1);
        double at = 0;
        int k = 0;
        for (int i = 0; i < 5; i++) for (int j = 0; j < (int)(A[i].secs * RATE); j++, at += 1.0 / RATE) {
            while (k < 4 && at >= fade[f].at[k + 1]) k++;
            const double db = fade[f].db[k] + (fade[f].db[k + 1] - fade[f].db[k]) * (at - fade[f].at[k]) / (fade[f].at[k + 1] - fade[f].at[k]);
            const int16_t x = (int16_t)(sound(A[i].kind, at) * pow(10, db / 20));
            CHECK(songparts_feed(p, &x, 1));
        }
        const int n = songparts_pieces(p, &pc);
        CHECK(n && fabsf(pc[0].from - fade[f].from) < 2.5f && fabsf(pc[n - 1].to - fade[f].to) < 2.5f);
        if (n) printf("  fades: from %.1f to %.1f s\n", pc[0].from, pc[n - 1].to);
        v = model(p, A, 5, 0.04f, mean);
        letters(p, v, mean, text);
        CHECK(!strcmp(text, fade[f].want));
        free(v);
        songparts_destroy(p);
    }

    /* nothing, hardly anything, only silence, no mean */
    p = songparts_create(48000, 2);
    CHECK(songparts_pieces(p, &pc) == 0 && songparts_listens(p, &l) == 0 && songparts_letters(p, NULL, DIM, NULL, &q) == 0);
    int16_t none[8] = { 0 };
    CHECK(!songparts_feed(p, none, 2));                      /* nothing can be added once it was asked */
    songparts_destroy(p);
    CHECK(!songparts_create(4000, 1) && !songparts_create(48000, 6));
    songparts_destroy(NULL);
    static const float few[] = { 0.01f, 0.2f, 3, 18, 19.5f };
    for (size_t i = 0; i < sizeof few / sizeof *few; i++) for (int hush = 0; hush < 2; hush++) {
        const sect_t s = { hush ? ' ' : 'A', few[i] };
        p = song(&s, 1, 44100, 2, 512);
        CHECK(songparts_pieces(p, &pc) == 1 && songparts_listens(p, &l) >= 1);
        v = model(p, &s, 1, 0.04f, mean);
        CHECK(!strcmp(letters(p, v, NULL, text), "A"));
        free(v);
        songparts_destroy(p);
    }

    /* two hours of a mix */
    static sect_t mix[90];
    for (int i = 0; i < 90; i++) mix[i] = (sect_t){ (char)('A' + (i * 7 + i / 6) % 6), 80 };
    p = song(mix, 90, 8000, 1, 8000);
    v = model(p, mix, 90, 0.04f, mean);
    const int n = songparts_letters(p, v, DIM, mean, &q);
    int most = 0;
    for (int i = 0; i < n; i++) if (q[i].letter > most) most = q[i].letter;
    printf("  two hours: %d parts of 90, %d letters of 6\n", n, most + 1);
    CHECK(n >= 80 && n <= 100 && most == 5);
    free(v);
    songparts_destroy(p);

    songparts_part_t x = { .letter = 25, .form = 2 };
    CHECK(!strcmp(songparts_name(&x, text), "Z''"));
    x.letter = 26; x.form = 0;
    CHECK(!strcmp(songparts_name(&x, text), "27"));
    x.letter = 1; x.form = 12;
    CHECK(!strcmp(songparts_name(&x, text), "B'12"));
    if (s_bad) { printf("%d checks failed\n", s_bad); return 1; }
    puts("songparts ok");
    return 0;
}
