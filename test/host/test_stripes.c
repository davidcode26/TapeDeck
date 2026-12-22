/* The colours of a label's stripes, from made-up covers. */
#include "lib/stripes.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N (80 * 80)
static uint16_t px[N];
static int bad;
#define OK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); bad++; } } while (0)

static uint16_t rgb(int r, int g, int b) { return (uint16_t)(r >> 3 << 11 | g >> 2 << 5 | b >> 3); }
static void fill(int from, int to, uint16_t c) { for (int i = N * from / 100; i < N * to / 100; i++) px[i] = c; }
static stripes_t get(void) { stripes_t s; stripes_from(px, N, &s); return s; }
static int light(const uint8_t *c) { return (c[0] * 3 + c[1] * 6 + c[2]) / 10; }
static bool grey(const uint8_t *c) { return abs(c[0] - c[1]) < 6 && abs(c[1] - c[2]) < 6; }

int main(void)
{
    stripes_t s;
    fill(0, 100, 0);                             s = get(); OK(grey(s.rgb[0]) && grey(s.rgb[1]));        /* black */
    fill(0, 100, 0xFFFF);                        s = get(); OK(grey(s.rgb[0]) && light(s.rgb[1]) < 180); /* white: must still show on the paper */
    fill(0, 100, rgb(196, 22, 28));              s = get(); OK(s.rgb[0][0] > 2 * s.rgb[0][1] && s.rgb[1][0] > 2 * s.rgb[1][1]);
    fill(0, 100, rgb(255, 230, 0));              s = get(); OK(s.rgb[0][0] > s.rgb[0][1] + 40);          /* yellow's shade is orange, not olive */
    fill(0, 60, rgb(12, 110, 122)); fill(60, 100, rgb(240, 127, 46)); s = get();                         /* teal and orange: one each */
    OK(s.rgb[0][2] > s.rgb[0][0] && s.rgb[1][0] > s.rgb[1][2]);
    fill(0, 95, rgb(217, 217, 217)); fill(95, 100, rgb(216, 30, 44)); s = get();                         /* a red dot on grey: black and red */
    OK(grey(s.rgb[0]) && s.rgb[1][0] > 2 * s.rgb[1][1]);
    fill(0, 99, rgb(128, 128, 128)); fill(99, 100, rgb(0, 0, 255)); s = get(); OK(grey(s.rgb[0]) && grey(s.rgb[1]));    /* a speck is nothing */
    stripes_from(px, 0, &s); OK(!memcmp(&s, &STRIPES_PLAIN, sizeof s));

    /* whatever the cover: the darker one on top, told apart, and neither lost on the cream paper */
    srand(1);
    for (int k = 0; k < 3000; k++) {
        const int parts = 1 + rand() % 5;
        for (int i = 0; i < parts; i++) fill(100 * i / parts, 100 * (i + 1) / parts, (uint16_t)rand());
        s = get();
        if (light(s.rgb[1]) > 205 || light(s.rgb[0]) >= light(s.rgb[1]) + 25) { OK(!"on the paper"); break; }
        int d = 0;
        for (int i = 0; i < 3; i++) d += abs(s.rgb[0][i] - s.rgb[1][i]);
        if (d < 40) { printf("%d: %d,%d,%d %d,%d,%d\n", k, s.rgb[0][0], s.rgb[0][1], s.rgb[0][2], s.rgb[1][0], s.rgb[1][1], s.rgb[1][2]); OK(!"apart"); break; }
    }
    puts(bad ? "stripes: FAILED" : "stripes: ok");
    return bad != 0;
}
