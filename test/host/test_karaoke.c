/* Timed lyrics, and the voice mixer with a USB microphone whose clock is off. */
#include "audio/voice_mix.h"
#include "lib/lyrics.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static void lyrics(const char *dir)
{
    lyrics_t l;
    CHECK(lyrics_parse(strdup("\xEF\xBB\xBF[ti:Song]\r\n[ar:Someone]\r\n[00:12.50]First line\r\n[01:02.003] <01:02.00> Second <01:02.50>line \r\n[00:30.00][02:00.0]Chorus\r\n[00:45]\r\n\r\nnot timed\r\n[2:61.00]bad"), &l));
    CHECK(l.timed && l.n == 5);
    const uint32_t ms[] = { 12500, 30000, 45000, 62003, 120000 };
    const char *t[] = { "First line", "Chorus", "", "Second line", "Chorus" };
    for (int i = 0; i < 5; i++) CHECK(l.line[i].ms == ms[i] && !strcmp(l.line[i].text, t[i]));
    CHECK(lyrics_at(&l, 0) == -1 && lyrics_at(&l, 12499) == -1 && lyrics_at(&l, 12500) == 0 && lyrics_at(&l, 50000) == 2 && lyrics_at(&l, 999999) == 4);
    lyrics_free(&l);
    CHECK(lyrics_parse(strdup("[offset:+500]\n[00:01.00]a\n[00:00.20]b"), &l) && l.n == 2 && l.line[0].ms == 0 && !strcmp(l.line[0].text, "b") && l.line[1].ms == 500);
    lyrics_free(&l);
    CHECK(lyrics_parse(strdup("[ti:x]\nplain words\n\nmore words"), &l) && !l.timed && l.n >= 2 && !strcmp(l.line[0].text, "plain words") && !strcmp(l.line[l.n - 1].text, "more words") && lyrics_at(&l, 5) == -1);
    lyrics_free(&l);
    CHECK(!lyrics_parse(strdup(""), &l) && !lyrics_parse(strdup("[ti:x]\n"), &l));
    char p[600];
    snprintf(p, sizeof p, "%s/07 My.Song.lrc", dir);
    FILE *f = fopen(p, "w"); fputs("[00:01.00]here", f); fclose(f);
    snprintf(p, sizeof p, "%s/07 My.Song.opus", dir);
    CHECK(lyrics_load(p, &l) && l.n == 1); lyrics_free(&l);
    snprintf(p, sizeof p, "%s/other.opus", dir);
    CHECK(!lyrics_load(p, &l));
    srand(2);
    static const char set[] = "[]<>:.0123456789\n\r ab";
    for (int i = 0; i < 20000; i++) {
        size_t n = (size_t)(rand() % 80); char *s = malloc(n + 1);
        for (size_t k = 0; k < n; k++) s[k] = set[rand() % (int)(sizeof set - 1)];
        s[n] = 0;
        if (lyrics_parse(s, &l)) { for (uint32_t k = 0; k < l.n; k++) CHECK(strlen(l.line[k].text) < 80); lyrics_free(&l); }
    }
}

static double tone(const int16_t *x, size_t n, double hz, double *rest)
{
    double s = 0, c = 0, e = 0;
    for (size_t i = 0; i < n; i++) { double a = 2 * M_PI * hz * (double)i / 48000; s += x[2 * i] * sin(a); c += x[2 * i] * cos(a); e += (double)x[2 * i] * x[2 * i]; }
    double a = 2 * hypot(s, c) / (double)n;
    if (rest) *rest = sqrt(fmax(0, e / (double)n - a * a / 2));
    return a;
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    lyrics(argv[1]);

    /* music alone: down to mono, otherwise as it is; the board's microphones on top at the level asked for */
    vm_t *v = vm_create();
    int16_t m[VM_STEP * 2], b[VM_STEP * 2];
    for (int i = 0; i < VM_STEP; i++) { m[2 * i] = 1000; m[2 * i + 1] = 3000; b[2 * i] = b[2 * i + 1] = 500; }
    vm_mix(v, m, NULL, 50, false);
    for (int i = 0; i < VM_STEP; i++) CHECK(m[2 * i] == 1000 && m[2 * i + 1] == 3000);        /* the two sides stay apart */
    memset(m, 0, sizeof m); vm_mix(v, m, b, 50, false);
    memset(m, 0, sizeof m); vm_mix(v, m, b, 50, false);
    CHECK(abs(m[100] - 500) <= 1);
    memset(m, 0, sizeof m); vm_mix(v, m, b, 100, false); memset(m, 0, sizeof m); vm_mix(v, m, b, 100, false);
    CHECK(abs(m[100] - 2000) <= 2);
    /* loud music and a loud voice: held back, not clipped */
    for (int k = 0; k < 50; k++) { for (int i = 0; i < VM_STEP * 2; i++) { m[i] = 30000; b[i] = 30000; } vm_mix(v, m, b, 100, k & 1); for (int i = 0; i < VM_STEP * 2; i++) CHECK(m[i] <= 32001 && m[i] > 10000); }
    vm_destroy(v);

    /* a USB microphone 0.03 % fast or slow, delivering unevenly: two minutes without a gap, and a short wait */
    static const struct { uint32_t rate; double off; } t[] = { { 48000, 1.0003 }, { 48000, 0.9997 }, { 44100, 1.0003 }, { 96000, 0.9997 } };
    for (int k = 0; k < 4; k++) {
        const wav_fmt_t f = { t[k].rate, 4, 24, false };
        v = vm_create();
        CHECK(vm_usb_open(v, &f) && vm_usb_wanted(v));
        size_t steps = 12000, n = f.rate / 100;
        uint8_t *raw = calloc(n, 12);
        int16_t *out = calloc(steps * VM_STEP, 4);
        double ph = 0, due = 0;
        long sent = 0, seen = 0;
        for (size_t i = 0; i < steps; i++) {
            due += t[k].off;                             /* blocks the microphone has ready by now */
            double late = (double)(rand() % 100) / 200;  /* up to 5 ms */
            while ((double)sent < due - late) {
                for (size_t j = 0; j < n; j++, ph += 2 * M_PI * 440 / f.rate) { int32_t x = (int32_t)(4000000 * sin(ph)); raw[12 * j] = (uint8_t)x; raw[12 * j + 1] = (uint8_t)(x >> 8); raw[12 * j + 2] = (uint8_t)(x >> 16); }
                vm_usb_push(v, raw); sent++;
            }
            vm_mix(v, out + i * VM_STEP * 2, NULL, 50, false);
            if (i > 1000) for (int j = 0; j < VM_STEP; j += 40) { long e = 0; for (int q = 0; q < 40; q++) e += abs(out[(i * VM_STEP + (size_t)(j + q)) * 2]); seen += e < 2000; }
        }
        CHECK(seen == 0);                                /* never silent once it runs */
        int jump = 0;
        for (size_t i = 1000 * VM_STEP + 1; i < steps * VM_STEP; i++) { int d = abs(out[2 * i] - out[2 * i - 2]); if (d > jump) jump = d; }
        CHECK(jump < 1100);                              /* 440 Hz at this level moves 900 a sample at most */
        double a = tone(out + 6000 * VM_STEP * 2, 4800, 440 , NULL);
        CHECK(a > 14500 && a < 16500);
        vm_usb_gone(v);
        CHECK(!vm_usb_wanted(v));
        vm_destroy(v); free(raw); free(out);
    }
    puts("test_karaoke OK");
    return 0;
}
