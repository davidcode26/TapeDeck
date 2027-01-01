/* at_once.h: how many songs at once, on phones that are warm, small, slow or silent about it. android/test/run.sh */
#include "../at_once.h"
#include <stdio.h>

static int s_bad;
#define OK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); s_bad++; } } while (0)

static at_once_t a;
static int64_t now;
static double heard;
/* so many s, asked each second; gain: how much faster three are than two */
static int go(int s, int cores, float heat, bool light, double gain)
{
    int n = 0;
    while (s--) { now += 1000; n = at_once(&a, now, cores, heat, light, (uint32_t)heard); heard += n == 3 ? 9 * gain : n == 2 ? 9 : 5; }
    return n;
}
static void fresh(bool unit) { a = (at_once_t){ .unit = unit }; now = 1000000; heard = 0; }

int main(void)
{
    const int pixel[] = { 627, 627, 800, 800, 800, 800, 1024 }, old[] = { 250, 250, 250, 250, 250, 250, 1024, 1024 }, same[] = { 1024, 1024, 1024, 1024 }, none[] = { 0, 0, 0, 0 },
              three[] = { 160, 160, 160, 160, 500, 500, 1024, 1024 }, elite[] = { 800, 800, 800, 800, 800, 800, 1024, 1024 };
    OK(cores_to_use(pixel, 7, false) == 0x3f); OK(cores_to_use(old, 8, false) == 0xff); OK(cores_to_use(same, 4, false) == 0xf); OK(cores_to_use(none, 4, false) == 0xf);
    OK(cores_to_use(three, 8, false) == 0xff); OK(cores_to_use(elite, 8, false) == 0x3f);
    /* with the unit: the small ones, if they aren't too small */
    OK(cores_to_use(pixel, 7, true) == 0x03); OK(cores_to_use(old, 8, true) == 0xc0); OK(cores_to_use(same, 4, true) == 0xf); OK(cores_to_use(none, 4, true) == 0xf);
    OK(cores_to_use(three, 8, true) == 0xc0); OK(cores_to_use(elite, 8, true) == 0x3f);

    /* with the unit: two, never three; warm: one, until it has been cool for a while, and not to and fro */
    fresh(true); OK(go(3600, 6, .5f, false, 1.5) == 2); OK(go(1, 6, .85f, true, 1) == 1); OK(go(600, 6, .82f, true, 1) == 1);
    OK(go(290, 6, .7f, false, 1) == 1); OK(go(20, 6, .7f, false, 1) == 2);
    OK(go(5, 6, .9f, true, 1) == 1); OK(go(200, 6, .7f, false, 1) == 1); OK(go(2, 6, .83f, false, 1) == 1); OK(go(200, 6, .7f, false, 1) == 1);      /* the wait begins anew */
    /* a phone that doesn't tell: as it says that it slows down a little */
    fresh(true); OK(go(10, 6, NAN, false, 1) == 2); OK(go(1, 6, NAN, true, 1) == 1); OK(go(299, 6, NAN, false, 1) == 1); OK(go(5, 6, NAN, false, 1) == 2);
    /* a warning at a low heat doesn't count where the heat is known: a Pixel warns from .8 on */
    fresh(true); OK(go(100, 6, .8f, true, 1) == 2);
    /* in the background, on two small cores; and in front again */
    fresh(true); OK(go(10, 2, .5f, false, 1) == 2); OK(go(1, 1, .5f, false, 1) == 1);
    fresh(false); OK(go(10, 2, .5f, false, 1) == 1); OK(go(1, 6, .5f, false, 1) == 2);
    /* without the unit: a third is tried once, and stays if it is worth it */
    fresh(false); OK(go(200, 6, .5f, false, 1.5) == 2); OK(go(30, 6, .5f, false, 1.5) == 3); OK(go(3600, 6, .5f, false, 1.5) == 3);
    fresh(false); go(230, 6, .5f, false, 1.1); OK(go(1, 6, .5f, false, 1.1) == 3); OK(go(3600, 6, .5f, false, 1.1) == 2);
    /* too few cores for three; and a pause isn't taken for slowness */
    fresh(false); OK(go(3600, 3, .5f, false, 1.5) == 2);
    fresh(false); go(150, 6, .5f, false, 1.5); now += 3600000; OK(go(190, 6, .5f, false, 1.5) == 2); OK(go(60, 6, .5f, false, 1.5) == 3); OK(a.two > 8 && a.two < 10);
    /* it gets warm in the middle: the try is made again later */
    fresh(false); go(300, 6, .5f, false, 1.5); OK(go(5, 6, .9f, false, 1.5) == 1); OK(go(1000, 6, .5f, false, 1.5) == 3 && a.tried);
    printf("how many at once: %s\n", s_bad ? "FAILED" : "ok");
    return s_bad != 0;
}
