/* qr.c against the codes that LVGL makes, which are those on a Tape Deck's screen, photographed badly: turned, tilted, out of focus, in uneven
 * light, with noise. android/test/run.sh */
#include "../qr.h"
#include "qrcodegen.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { W = 1280, H = 720 };
static uint8_t g[W * H], work[W * H];
static uint32_t sums[(W + 1) * (H + 1)];
static float fl[W * H], tmp[W * H];
static double rnd(void) { return rand() / (RAND_MAX + 1.0); }

static void shoot(const uint8_t *q, double size, double turn, double tilt, double slant, double blur, double noise, bool light_on_dark_around)
{
    const int n = qrcodegen_getSize(q);
    const double c = cos(turn), s = sin(turn);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        double v = 0;
        for (int k = 0; k < 4; k++) {                       /* back from the picture onto the code's plane */
            const double px = x + (k & 1) * .5 - W / 2., py = y + (k >> 1) * .5 - H / 2.;
            const double d = 1 - (px * slant + py * tilt) / 1000;
            const double u = px / d, w = py / d, a = (u * c + w * s) / size * n + n / 2., b = (-u * s + w * c) / size * n + n / 2.;
            const int i = (int)floor(a), j = (int)floor(b);
            v += i < -3 || j < -3 || i >= n + 3 || j >= n + 3 ? (light_on_dark_around ? 30 : 120 + 40 * sin(x / 37.) * sin(y / 23.)) : qrcodegen_getModule(q, i, j) ? 40 : 215;
        }
        fl[y * W + x] = (float)(v / 4 * (0.55 + 0.45 * x / W));
    }
    const int r = (int)ceil(blur);
    for (int pass = 0; r && pass < 2; pass++) {
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { float t = 0; for (int k = -r; k <= r; k++) { const int i = pass ? y + k : x + k, m = pass ? H : W; const int z = i < 0 ? 0 : i >= m ? m - 1 : i; t += pass ? fl[z * W + x] : fl[y * W + z]; } tmp[y * W + x] = t / (float)(2 * r + 1); }
        memcpy(fl, tmp, sizeof fl);
    }
    for (int i = 0; i < W * H; i++) { const double v = fl[i] + (rnd() + rnd() + rnd() - 1.5) * noise; g[i] = v < 0 ? 0 : v > 255 ? 255 : (uint8_t)v; }
}
static bool make(uint8_t *q, const char *t, int ecc) { static uint8_t b[qrcodegen_BUFFER_LEN_MAX]; return qrcodegen_encodeText(t, b, q, (enum qrcodegen_Ecc)ecc, 1, 10, qrcodegen_Mask_AUTO, true); }

int main(void)
{
    static uint8_t q[qrcodegen_BUFFER_LEN_MAX];
    int bad = 0, all = 0, wrong = 0;
    char o[400], t[300];
    srand(7);
    /* every version, each way to secure it, each kind of text */
    for (int e = 0; e < 4; e++) for (int l = 1; l < 120; l += 3) for (int kind = 0; kind < 3; kind++) {
        for (int i = 0; i < l; i++) t[i] = kind == 0 ? (char)('0' + rand() % 10) : kind == 1 ? "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:"[rand() % 45] : (char)(33 + rand() % 90);
        t[l] = 0;
        if (!make(q, t, e)) continue;
        shoot(q, 500, 0, 0, 0, 0, 0, false);
        all++;
        if (!qr_read(g, W, H, W, work, sums, o, sizeof o) || strcmp(o, t)) { bad++; printf("FAILED plain: version %d, secured %d, kind %d, length %d\n", (qrcodegen_getSize(q) - 17) / 4, e, kind, l); }
    }
    printf("plain: %d of %d\n", all - bad, all);
    if (bad) return 1;
    static const struct { const char *name; double size, tilt, slant, blur, noise; int least; } k[] = {
        { "held straight", 400, 0, 0, 1, 20, 98 }, { "small", 170, .2, .2, 1, 20, 90 }, { "tilted", 380, .7, .5, 1, 20, 90 }, { "out of focus", 420, .3, .3, 4, 20, 90 }, { "dark, much noise", 420, .3, .3, 1, 90, 90 } };
    for (int i = 0; i < 5; i++) {
        int got = 0, n = 40;
        double ms = 0;
        for (int j = 0; j < n; j++) {
            snprintf(t, sizeof t, "tapedeck:join/%04X-%04X-%04X-%04X-%04X-%04X-%04X-%04X", rand() & 65535, rand() & 65535, rand() & 65535, rand() & 65535, rand() & 65535, rand() & 65535, rand() & 65535, rand() & 65535);
            if (!make(q, t, qrcodegen_Ecc_MEDIUM)) return 1;
            shoot(q, k[i].size * (0.9 + 0.2 * rnd()), rnd() * 2 * M_PI, k[i].tilt * (2 * rnd() - 1), k[i].slant * (2 * rnd() - 1), k[i].blur, k[i].noise, j % 2);
            const clock_t c = clock();
            const bool yes = qr_read(g, W, H, W, work, sums, o, sizeof o);
            ms += (double)(clock() - c) * 1000 / CLOCKS_PER_SEC;
            if (yes && !strcmp(o, t)) got++; else if (yes) wrong++;
        }
        printf("%-18s %d of %d at the first picture, %.0f ms each\n", k[i].name, got, n, ms / n);
        if (got * 100 < k[i].least * n) bad++;
    }
    for (int i = 0; i < 60; i++) {                          /* no code at all */
        for (int j = 0; j < W * H; j++) g[j] = i % 2 ? (uint8_t)rand() : (uint8_t)(128 + 100 * sin(j % W / (3. + i)) * sin(j / W / (2. + i)));
        if (qr_read(g, W, H, W, work, sums, o, sizeof o)) wrong++;
    }
    printf("%d wrong texts\n", wrong);
    return bad || wrong;
}
