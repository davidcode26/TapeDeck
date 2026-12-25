/* Which channel ends up in which speaker, for every combination of file and output. */
#include "audiofiles/chan_mix.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define NEAR(a, b) (fabs((double)(a) - (b)) < .002)

static cm_t c;
static void set(const cm_map_t *in, const cm_map_t *out) { cm_setup(&c, in, out, 48000); }
static void std(int in, int out) { cm_map_t a, b; cm_default(&a, (uint8_t)in); cm_default(&b, (uint8_t)out); set(&a, &b); }
/* what a full second of one channel alone comes out as, and that nothing else sounds */
static bool only(int in, int out)
{
    for (int o = 0; o < c.out.n; o++) if ((c.g[o][in] != 0) != (o == out)) return false;
    return true;
}

int main(void)
{
    cm_map_t a, b;
    char s[16];

    /* the same shape goes through untouched, whatever it is */
    for (int n = 1; n <= CM_MAX; n++) { std(n, n); CHECK(c.copy && !c.limit); }
    cm_unplaced(&a, 8); set(&a, &a); CHECK(c.copy);

    /* mono and stereo stay in front, at full level */
    std(1, 2); CHECK(c.g[0][0] == 1 && c.g[1][0] == 1 && !c.limit);
    std(2, 1); CHECK(c.g[0][0] == .5f && c.g[0][1] == .5f && !c.limit);
    for (int n = 3; n <= 8; n++) {
        std(1, n); for (int o = 0; o < n; o++) CHECK(c.g[o][0] == (o < 2));
        std(2, n); CHECK(only(0, 0) && only(1, 1) && c.g[0][0] == 1 && !c.limit);
    }
    /* 5.1 to stereo: centre and back at -3 dB, no subwoofer, all of it turned down alike */
    std(6, 2);
    CHECK(NEAR(c.g[0][0], .7071) && NEAR(c.g[0][2], .5) && NEAR(c.g[1][2], .5) && NEAR(c.g[0][4], .5) && c.g[1][4] == 0 && c.g[0][3] == 0 && c.g[1][3] == 0 && c.limit);
    std(6, 1);
    CHECK(NEAR(c.g[0][0], .3536) && NEAR(c.g[0][2], .5) && NEAR(c.g[0][4], .25) && NEAR(c.g[0][5], .25) && c.g[0][3] == 0);
    std(6, 4); CHECK(only(4, 2) && only(5, 3) && NEAR(c.g[0][2] / c.g[0][0], .7071));
    std(6, 8); CHECK(only(0, 0) && only(2, 2) && only(3, 3) && only(4, 4) && only(5, 5) && !c.limit && c.g[4][4] == 1);
    std(4, 6); CHECK(only(2, 4) && only(3, 5) && c.g[4][2] == 1);
    std(8, 6); CHECK(only(4, 4) && only(6, 4) && only(7, 5) && c.g[0][0] == 1 && NEAR(c.g[4][6], .7071));
    std(7, 6); CHECK(c.g[4][4] > 0 && c.g[5][4] > 0 && c.g[0][4] == 0);           /* back centre to both backs */
    /* surrounds that call themselves side go to back speakers and the other way round */
    cm_from_mask(&a, 6, 0x60F); cm_default(&b, 6); CHECK(a.pos[4] == CP_SL);
    set(&a, &b); CHECK(only(4, 4) && c.g[4][4] == 1 && c.copy);
    set(&b, &a); CHECK(only(5, 5) && c.g[5][5] == 1);
    /* Ogg has an order of its own */
    cm_opus(&a, 6); set(&a, &b); CHECK(only(0, 0) && only(1, 2) && only(2, 1) && only(3, 4) && only(4, 5) && only(5, 3) && !c.limit);
    cm_opus(&a, 8); cm_default(&b, 8); set(&a, &b); CHECK(only(3, 6) && only(4, 7) && only(5, 4) && only(6, 5) && only(7, 3));

    /* eight microphones: odd left, even right; on a surround set pairs go round; to an interface one to one */
    cm_unplaced(&a, 8); cm_default(&b, 2); set(&a, &b);
    for (int i = 0; i < 8; i++) CHECK(only(i, i & 1) && NEAR(c.g[i & 1][i], .5));
    cm_default(&b, 6); set(&a, &b); CHECK(only(0, 0) && only(1, 1) && only(2, 4) && only(3, 5) && only(4, 0) && c.nt[3] == 0 && c.nt[2] == 0);
    cm_unplaced(&b, 10); set(&a, &b); for (int i = 0; i < 8; i++) CHECK(only(i, i) && c.g[i][i] == 1);
    cm_unplaced(&b, 4); set(&a, &b); CHECK(only(4, 0) && only(7, 3));
    cm_unplaced(&a, 3); cm_default(&b, 2); set(&a, &b); CHECK(only(0, 0) && only(1, 1) && c.g[0][2] == c.g[1][2] && c.g[0][2] > 0);
    /* music on an interface that doesn't say what its outputs are */
    cm_default(&a, 2); cm_unplaced(&b, 10); set(&a, &b); CHECK(only(0, 0) && only(1, 1) && c.g[0][0] == 1);
    cm_default(&a, 6); set(&a, &b); for (int i = 0; i < 6; i++) CHECK(only(i, i));
    /* a mask that makes no sense, and one that covers only some of the channels */
    cm_from_mask(&b, 4, 1 << CP_LFE); set(&a, &b); CHECK(c.g[0][0] > 0 && c.g[1][1] > 0);
    cm_from_mask(&a, 4, 3); CHECK(a.pos[1] == CP_FR && a.pos[2] == CP_NONE);
    cm_default(&b, 2); set(&a, &b); CHECK(only(2, 0) && only(3, 1) && only(0, 0));

    /* everything to everything: every channel but the subwoofer's is heard somewhere, never louder than it was */
    for (int kind = 0; kind < 4; kind++) for (int i = 1; i <= CM_MAX; i++) for (int o = 1; o <= CM_MAX; o++) for (int ko = 0; ko < 2; ko++) {
        if (kind == 0) cm_default(&a, (uint8_t)i); else if (kind == 1) cm_unplaced(&a, (uint8_t)i);
        else if (kind == 2) cm_opus(&a, (uint8_t)i); else cm_from_mask(&a, (uint8_t)i, 0x3FFFF);
        if (ko) cm_unplaced(&b, (uint8_t)o); else cm_default(&b, (uint8_t)o);
        set(&a, &b);
        CHECK(c.out.n == o && c.in.n == i);
        for (int x = 0; x < i; x++) {
            float t = 0; for (int y = 0; y < o; y++) { CHECK(c.g[y][x] >= 0 && c.g[y][x] <= 1.0001f); t += c.g[y][x]; }
            CHECK(t > .02f || a.pos[x] == CP_LFE);
        }
    }
    /* random nonsense from a device */
    srandom(3);
    for (int k = 0; k < 200000; k++) {
        cm_from_mask(&a, (uint8_t)(1 + random() % 32), (uint32_t)random()); cm_from_mask(&b, (uint8_t)(1 + random() % 32), (uint32_t)random() & (uint32_t)random() & (uint32_t)random());
        set(&a, &b); CHECK(c.out.n == b.n && !isnan(c.g[0][0]));
    }

    /* sound: loud everywhere at once never clips, comes back up, and quiet passages are exact */
    std(6, 2);
    enum { N = 48000 };
    int16_t *in = malloc(N * 6 * 2), *out = malloc(N * 2 * 2);
    for (int i = 0; i < N; i++) for (int k = 0; k < 6; k++) in[i * 6 + k] = (int16_t)((i < 12000 ? 32000 : 6000) * sin(2 * M_PI * 440 * i / 48000));
    cm_run(&c, in, N, out);
    int top = 0; double worst = 0;
    for (int i = 0; i < N; i++) {
        if (abs(out[2 * i]) > top) top = abs(out[2 * i]);
        double want = 6000 * 1.7071 * sin(2 * M_PI * 440 * i / 48000);
        if (i > 46000 && fabs(out[2 * i] - want) > worst) worst = fabs(out[2 * i] - want);
    }
    CHECK(top == 32767 && c.gain > .98f && worst < 300);
    /* after the first cycle the limiter leaves a clean tone, not a flattened one */
    double e = 0, re = 0, im = 0; int m = 0;
    for (int i = 4800; i < 9600; i++, m++) { double x = out[2 * i], w = 2 * M_PI * 440 * i / 48000; e += x * x; re += x * cos(w); im += x * sin(w); }
    double amp = 2 * hypot(re, im) / m; CHECK(10 * log10((amp * amp / 2) / (e / m - amp * amp / 2)) > 35);

    clock_t t = clock();
    cm_default(&a, 8); cm_default(&b, 2); set(&a, &b);
    int16_t *in8 = calloc(N * 8, 2); for (int i = 0; i < 100; i++) cm_run(&c, in8, N, out);
    double ns = (double)(clock() - t) / CLOCKS_PER_SEC / 100 / N * 1e9;

    static const struct { int n; const char *s; } nm[] = { { 1, "mono" }, { 2, "stereo" }, { 4, "4.0" }, { 6, "5.1" }, { 8, "7.1" }, { 12, "12 ch" } };
    for (int i = 0; i < 6; i++) { cm_default(&a, (uint8_t)nm[i].n); cm_name(&a, s, sizeof s); CHECK(!strcmp(s, nm[i].s)); }
    free(in); free(in8); free(out);
    fprintf(stderr, "test_chan_mix OK (7.1 to stereo: %.0f ns a frame here)\n", ns);
    return 0;
}
