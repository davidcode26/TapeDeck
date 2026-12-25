/* Songs of made-up tones: prints, and finding them again in noise, from the middle, at other sample rates and in small pieces */
#include "audioprints/print.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SONGS 40
#define SECS  60
#define STEPS (SECS * 1000 / 480 + 1)

static uint8_t s_print[SONGS][STEPS * PRINT_STEP];
static uint32_t s_n[SONGS];
static uint32_t s_seed;
static double chance(void) { s_seed = s_seed * 1664525u + 1013904223u; return s_seed / 4294967296.0; }

/* three voices, a new tone every 0.3 s or so, anywhere between two notes; noise: beside the music's loudness */
static int16_t *song(int which, uint32_t rate, int ch, double from, double secs, double noise, size_t *frames)
{
    *frames = (size_t)(secs * rate);
    int16_t *o = malloc(*frames * ch * 2);
    s_seed = (uint32_t)which * 7919 + 1;
    enum { NOTES = 400 };
    static double f[3][NOTES];
    for (int n = 0; n < NOTES; n++) for (int v = 0; v < 3; v++) f[v][n] = 220 * pow(2, v + chance());
    s_seed = 99;
    for (size_t i = 0; i < *frames; i++) {
        const double t = from + (double)i / rate, beat = 0.25 + which % 7 * 0.03;
        double x = 0;
        for (int v = 0; v < 3; v++) {
            const int n = (int)(t / beat / (v + 1)) % NOTES;
            for (int h = 1; h < 4; h++) x += sin(6.283185307 * fmod(f[v][n] * h * t, 1)) / h;
        }
        x = x * 2500 + noise * (chance() - 0.5) * 12000;
        for (int c = 0; c < ch; c++) o[i * ch + c] = (int16_t)x;
    }
    return o;
}

static void keep(void *arg, uint32_t n, const float v[TONES])
{
    const int s = *(int *)arg;
    float all = 0;
    for (int i = 0; i < TONES; i++) { assert(isfinite(v[i])); all += v[i] * v[i]; }
    assert(all <= 1.001f);
    if (n % TONES_STEP || s < 0) return;
    assert(n / TONES_STEP < STEPS);
    print_pack(v, s_print[s] + n / TONES_STEP * PRINT_STEP);
    s_n[s] = n / TONES_STEP + 1;
}

/* the clip's values, so that they can come in one by one */
static float s_v[PRINT_LONG * TONES_STEP + 40][TONES];
static int s_vs;
static void hear(void *arg, uint32_t n, const float v[TONES]) { (void)arg; (void)n; if (s_vs < (int)(sizeof s_v / sizeof *s_v)) memcpy(s_v[s_vs++], v, sizeof *s_v); }

static int s_reads, s_broken;
static int read_steps(void *arg, uint32_t song, int step, int n, uint8_t *out)
{
    (void)arg;
    const int s = (int)song - 100;
    assert(s >= 0 && s < SONGS && step >= 0 && n > 0 && n <= PRINT_LONG + 2);
    s_reads++;
    if (s_broken || step >= (int)s_n[s]) return 0;
    if (n > (int)s_n[s] - step) n = (int)s_n[s] - step;
    memcpy(out, s_print[s] + step * PRINT_STEP, (size_t)n * PRINT_STEP);
    return n;
}
static bool next_one(void *arg, uint32_t a, uint32_t b) { (void)arg; return a / 2 == b / 2; }

typedef struct { bool found; print_hit_t hit; float sure; int steps, n; print_hit_t best[PRINT_BEST]; } result_t;

/* the library in `parts`, a new one every `every` values; the prints in pieces */
static result_t listen(print_find_t *f, int parts, int every, size_t piece, int without)
{
    result_t r = { 0 };
    int part = 0;
    print_find_start(f);
    assert(!print_find_part(f, read_steps, NULL));
    /* a slow card: the rest of the library may be read after the listening has ended */
    for (int i = 0; i < s_vs + every * parts && !r.found; i++) {
        if (i < s_vs) print_find_heard(f, s_v[i]);
        if (i % every) continue;
        if (!print_find_part(f, read_steps, NULL)) { assert(print_find_steps(f) == 0); continue; }
        assert(print_find_steps(f) >= PRINT_FIRST && print_find_steps(f) <= PRINT_LONG);
        if (part < parts) {
            for (int s = part; s < SONGS; s += parts) {
                if (s == without) continue;
                print_find_song(f, (uint32_t)s + 100);
                for (size_t at = 0; at < s_n[s]; at += piece) print_find_look(f, s_print[s] + at * PRINT_STEP, s_n[s] - at < piece ? s_n[s] - at : piece);
            }
            if (++part == parts) print_find_all(f);
            else assert(!print_find_answer(f, &r.hit, NULL, NULL, NULL));   /* never before all were compared */
        }
        r.found = print_find_answer(f, &r.hit, NULL, NULL, NULL);
        r.steps = print_find_steps(f);
    }
    r.n = print_find_best(f, r.best, &r.sure, NULL, NULL);
    assert(isfinite(r.sure));
    for (int i = 1; i < r.n; i++) assert(r.best[i - 1].like >= r.best[i].like && r.best[i].song != r.best[0].song);
    return r;
}

static void clip(int which, uint32_t rate, int ch, double from, double secs, double noise)
{
    size_t n;
    int16_t *p = song(which, rate, ch, from, secs, noise, &n);
    tones_t *t = tones_create(rate, ch, hear, NULL);
    assert(t);
    s_vs = 0;
    tones_feed(t, p, n);
    tones_destroy(t);
    free(p);
}

int main(void)
{
    size_t n;
    for (int s = 0; s < SONGS; s++) {
        int16_t *p = song(s, 48000, 2, 0, SECS, 0, &n);
        tones_t *t = tones_create(48000, 2, keep, &s);
        assert(t);
        for (size_t at = 0, k; at < n; at += k) { k = 1 + at % 1000; if (k > n - at) k = n - at; tones_feed(t, p + at * 2, k); }
        tones_destroy(t);
        assert(s_n[s] >= 123 && s_n[s] <= STEPS);
        free(p);
    }
    print_find_t *f = print_find_create();
    assert(f);
    static const struct { uint32_t rate; int ch; double from, noise; } k[] = {
        { 48000, 1, 20.00, 0 }, { 48000, 1, 13.37, 1 }, { 16000, 1, 25.13, 1 }, { 44100, 2, 7.77, 2 },
        { 8000, 1, 24.01, 1 }, { 96000, 2, 0, 1 }, { 48000, 1, 25.5, 0 }, { 48000, 1, 44.0, 0.5 },     /* the last runs over the song's end */
    };
    int early = 0, tries = 0, went = 0, seemed = 0;
    for (size_t c = 0; c < sizeof k / sizeof *k; c++)
        for (int s = c % 3; s < SONGS; s += 7) {
            clip(s, k[c].rate, k[c].ch, k[c].from, 30, k[c].noise);
            const result_t a = listen(f, 1, 20, 1000, -1), b = listen(f, 1, 20, 7, -1);
            const int at = (int)lround(k[c].from / 0.48);
            if (!a.found || a.hit.song != (uint32_t)s + 100 || abs(a.hit.at - at) > 1) {
                printf("clip %zu of song %d: found %d, %u at %d, sure %.2f\n", c, s, a.found, a.best[0].song, a.best[0].at, a.sure);
                return 1;
            }
            early += a.steps < 25;
            tries++;
            /* found, it goes on to be like the song's next steps, and like no other song's */
            print_go_t g, w;
            print_find_start(f);
            for (int i = 0; i < 80; i++) print_find_heard(f, s_v[i]);
            print_go_start(&g, f); w = g;
            const int o = (s + 1) % SONGS;
            for (int i = 80; i < s_vs; i++) {
                const int at_ = i + 4 * a.hit.at;
                if (at_ < 0 || at_ / 4 >= (int)s_n[s] || at_ / 4 >= (int)s_n[o]) continue;
                const float yes = print_go(&g, s_v[i], s_print[s] + at_ / 4 * PRINT_STEP, (uint32_t)at_), no = print_go(&w, s_v[i], s_print[o] + at_ / 4 * PRINT_STEP, (uint32_t)at_);
                if (i < 104) continue;
                went++; seemed += no >= PRINT_GOES_ON;
                if (yes < PRINT_GOES_ON || no > yes) { printf("clip %zu of song %d goes on at %d: %.2f, another one: %.2f\n", c, s, i, yes, no); return 1; }
            }
            /* read in other pieces the same comes out; in parts, and at odd times, the same song */
            assert(b.found && b.steps == a.steps && b.sure == a.sure && b.n == a.n && !memcmp(a.best, b.best, sizeof *a.best * (size_t)a.n));
            for (int parts = 2; parts < 9; parts += 3) {
                const result_t d = listen(f, parts, 7 + parts * 3, 100, -1);
                assert(d.found && d.hit.song == a.hit.song && abs(d.hit.at - at) <= 1);
            }
            /* the song isn't there: nothing is found, however long it listens */
            const result_t e = listen(f, 1 + s % 4, 20, 100, s);
            if (e.found) { printf("clip %zu, song %d is missing: %u found, sure %.2f\n", c, s, e.hit.song, e.sure); return 1; }
            assert(e.steps >= 60 && e.best[0].song != (uint32_t)s + 100);
        }
    printf("%d of %d found within 12 s\n", early, tries);
    if (went < 1000 || seemed * 50 > went) { printf("another song seemed to go on for %d of %d\n", seemed, went); return 1; }
    assert(early > tries * 3 / 4);

    /* nothing is compared until all was heard */
    clip(4, 48000, 1, 7.1, 52, 1);
    const result_t late = listen(f, 1, PRINT_LONG * TONES_STEP + 1, 100, -1);
    assert(late.found && late.hit.song == 104 && late.steps == PRINT_LONG);

    /* what came first and was compared with all of it, and what was compared later: the score is the same sum */
    print_hit_t one[PRINT_BEST], two[PRINT_BEST];
    float sure;
    for (int way = 0; way < 2; way++) {
        print_find_start(f);
        for (int i = 0; i < 240; i++) {
            print_find_heard(f, s_v[i]);
            if (i != (way ? 239 : 43)) continue;
            assert(print_find_part(f, read_steps, NULL));
            print_find_song(f, 104);
            print_find_look(f, s_print[4], s_n[4]);
        }
        s_reads = 0;
        assert(print_find_part(f, read_steps, NULL) && (s_reads > 0) == !way);
        assert(print_find_best(f, way ? two : one, &sure, NULL, NULL) == 1 && sure > PRINT_SURE);
        assert(!print_find_answer(f, one + 1, NULL, NULL, NULL));      /* nobody said that this was the whole library */
        print_find_all(f);
        assert(print_find_answer(f, one + 1, NULL, NULL, NULL) && one[1].song == 104);
    }
    assert(one[0].at == two[0].at && one[0].like == two[0].like);

    /* a copy in the library: undecided, until it is known to be one */
    print_find_start(f);
    for (int i = 0; i < 160; i++) print_find_heard(f, s_v[i]);
    assert(print_find_part(f, read_steps, NULL));
    for (int s = 0; s < SONGS; s++) { print_find_song(f, (uint32_t)s + 100); print_find_look(f, s_print[s == 5 ? 4 : s], s_n[s == 5 ? 4 : s]); }
    print_find_all(f);
    assert(!print_find_answer(f, one, NULL, NULL, NULL) && print_find_answer(f, one, NULL, next_one, NULL) && one[0].song / 2 == 52);

    /* another transfer of the same tape, nobody has said they are one: the one that is on. A remix, half as much alike: undecided */
    for (int remix = 0; remix < 2; remix++) {
        static uint8_t like4[STEPS * PRINT_STEP];
        static uint8_t was[STEPS * PRINT_STEP];
        memcpy(was, s_print[5], sizeof was);
        const uint32_t n5 = s_n[5];
        uint32_t r = 7;
        memcpy(like4, s_print[4], (size_t)s_n[4] * PRINT_STEP);
        for (uint32_t i = 0; i < s_n[4] * PRINT_STEP; i++) { r = r * 1664525u + 1013904223u; if ((r >> 24) < (remix ? 100u : 26u)) like4[i] = (uint8_t)(r >> 8); }
        memcpy(s_print[5], like4, sizeof like4);
        s_n[5] = s_n[4];
        print_find_start(f);
        for (int i = 0; i < 240; i++) { print_find_heard(f, s_v[i]); if (i != 43) continue;
            assert(print_find_part(f, read_steps, NULL));
            for (int s = 0; s < SONGS; s++) { print_find_song(f, (uint32_t)s + 100); print_find_look(f, s_print[s], s_n[s]); }
            print_find_all(f); }
        assert(print_find_part(f, read_steps, NULL));
        const int k = print_find_best(f, one, &sure, NULL, NULL);
        assert(k > 1 && one[0].song == 104);
        printf("%s: lead %.2f, sure %.2f\n", remix ? "a remix" : "another transfer", one[0].like - one[1].like, sure);
        if (!remix) assert(sure <= PRINT_SURE && !print_find_answer(f, one, NULL, NULL, NULL) && print_find_answer(f, one, read_steps, NULL, NULL) && one[0].song == 104);
        memcpy(s_print[5], was, sizeof was);
        s_n[5] = n5;
    }

    /* whole songs: a copy with a second of silence before it and at another loudness; an excerpt of the same length; others; rain */
    {
        static uint8_t copy[STEPS * PRINT_STEP], w[2][PRINT_STEP];
        static int16_t b[48000 * SECS];
        size_t m;
        int16_t *p = song(4, 48000, 1, 0, SECS - 1.1, 0.03, &m);
        memset(b, 0, sizeof b);
        for (size_t i = 0; i < m; i++) b[i + (size_t)(48000 * 1.1)] = (int16_t)(p[i] / 3);
        free(p);
        s_vs = 0;
        int steps = 0;
        tones_t *t = tones_create(48000, 1, hear, NULL);
        for (int i = 0; i < SECS; i++) { s_vs = 0; tones_feed(t, b + i * 48000, 48000); for (int v = 0; v < s_vs; v++) { static int all; if (all++ % TONES_STEP == 0 && steps < STEPS) print_pack(s_v[v], copy + steps++ * PRINT_STEP); } }
        tones_destroy(t);
        assert(steps > 115);
        print_whole(copy, steps, w[0]); print_whole(s_print[4], (int)s_n[4], w[1]);
        const float same = print_same(copy, steps, s_print[4], (int)s_n[4]);
        printf("a copy: alike %.3f, same %.2f\n", print_alike(w[0], w[1]), same);
        assert(print_alike(w[0], w[1]) >= PRINT_ALIKE && same >= PRINT_SAME && print_same(s_print[4], (int)s_n[4], copy, steps) >= PRINT_SAME);
        assert(print_same(s_print[4], (int)s_n[4], s_print[4], (int)s_n[4]) == 1 && print_same(copy, 10, copy, 10) == 0);
        for (int o = 0; o < SONGS; o++) if (o != 4) assert(print_same(copy, steps, s_print[o], (int)s_n[o]) < 0.5f);
        assert(print_same(s_print[4], 80, s_print[4] + 40 * PRINT_STEP, 80) < PRINT_SAME);
        for (int i = 0; i < (int)sizeof copy; i++) copy[i] = (uint8_t)(0x88 - (i % 7 == 0));                /* the same all the time */
        assert(print_same(copy, STEPS, copy, STEPS) == 0);
    }
    clip(4, 48000, 1, 7.1, 52, 1);

    /* the card is pulled out while it listens */
    s_broken = 1;
    listen(f, 4, 20, 100, -1);
    s_broken = 0;

    /* silence, no songs, empty and tiny prints */
    static int16_t none[48000 * 11];
    s_vs = 0;
    tones_t *t = tones_create(48000, 1, hear, NULL);
    tones_feed(t, none, 48000 * 11);
    tones_destroy(t);
    assert(!listen(f, 1, 20, 50, -1).found);
    clip(4, 48000, 1, 7.1, 52, 1);
    print_find_start(f);
    print_find_look(f, s_print[0], 5);                           /* no song, no part: nothing happens */
    print_find_song(f, 1);
    print_find_all(f);
    assert(print_find_best(f, one, &sure, NULL, NULL) == 0 && sure == 0 && !print_find_answer(f, one, NULL, NULL, NULL));
    for (int i = 0; i < s_vs; i++) print_find_heard(f, s_v[i]);
    assert(print_find_steps(f) == PRINT_LONG && print_find_part(f, read_steps, NULL));
    print_find_song(f, 1);
    print_find_song(f, 2);
    print_find_look(f, s_print[0], 1);
    print_find_all(f);
    assert(print_find_best(f, one, &sure, NULL, NULL) <= 2 && isfinite(sure) && !print_find_answer(f, one, NULL, NULL, NULL));
    print_find_destroy(f);
    int d = -1;
    assert(!tones_create(4000, 1, keep, &d) && !tones_create(48000, 3, keep, &d) && !tones_create(48000, 1, NULL, NULL));

    /* full loudness at its edge must not do harm */
    t = tones_create(48000, 1, keep, &d);
    for (int i = 0; i < 48000 * 11; i++) none[i] = i / 50 & 1 ? 32767 : -32768;
    tones_feed(t, none, 48000 * 11);
    tones_destroy(t);
    puts("test_print OK");
    return 0;
}
