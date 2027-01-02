/* A voice over music, taken apart by work/render.h and put together again by play/decoder.h: full, it is the song; down, the music. */
#include "audiofiles/media_read.h"
#include "audiofiles/wav_file.h"
#include "audioprints/slices.h"
#include "lib/slicebook.h"
#include "play/decoder.h"
#include "play/vocals.h"
#include "work/render.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define RATE 48000

static bool tick(void *ctx, uint32_t permille) { (void)ctx; (void)permille; return true; }

typedef struct { int16_t *pcm; size_t n, cap; } sound_t;
static void take(void *ctx, int16_t *pcm, size_t n, uint8_t ch)
{
    sound_t *s = ctx;
    CHECK(ch == 2);
    if (s->n + n > s->cap) { s->cap = (s->n + n) * 2; CHECK((s->pcm = realloc(s->pcm, s->cap * 4))); }
    memcpy(s->pcm + 2 * s->n, pcm, n * 4);
    s->n += n;
}
static sound_t play(const char *path, int voice)
{
    static uint8_t b[MEDIA_FRAME_MAX];
    media_info_t mi;
    decoder_t d = { 0 };
    sound_t s = { 0 };
    media_reader_t *r = mr_open(path, &mi);
    CHECK(r && media_playable(&mi));
    decoder_voice(&d, voice);
    CHECK(decoder_open(&d, &mi) && mi.sample_rate == RATE);
    size_t len; uint32_t smp;
    d.hushed = d.hush;
    while (mr_read(r, b, sizeof b, &len, &smp) == 1) CHECK(decoder_run(&d, b, len, take, &s) == 0);
    mr_close(r);
    decoder_free(&d);
    memmove(s.pcm, s.pcm + 2 * mi.pre_skip, (s.n - mi.pre_skip) * 4);
    s.n -= mi.pre_skip;
    if (s.n > mi.total_samples) s.n = (size_t)mi.total_samples;
    return s;
}
static double db(double x) { return 10 * log10(x + 1e-9); }
/* b against a: how much of a is missing or wrong, in dB of it */
static double off_by(const int16_t *a, const int16_t *b, size_t n)
{
    double e = 0, p = 0;
    for (size_t i = 0; i < 2 * n; i++) { const double d = (double)a[i] - b[i]; e += d * d; p += (double)a[i] * a[i]; }
    return db(e / p);
}

int main(int argc, char **argv)
{
    char v[300], song[300], out[300];
    CHECK(argc == 2 && vocals_here());
    snprintf(v, sizeof v, "%s/voice.wav", argv[1]); snprintf(song, sizeof song, "%s/song.wav", argv[1]); snprintf(out, sizeof out, "%s/song.karaoke.opus", argv[1]);
    bf_t *f = bf_open(v, BF_READ); wav_info_t wi;
    CHECK(f && wav_parse(f, &wi) == 0 && wi.fmt.channels == 1 && wi.fmt.bits == 16);
    const size_t once = (size_t)wi.frames, n = 3 * once;      /* three times, over other chords: in 30 s there is too little to tell two recordings by */
    int16_t *sung = malloc(n * 2), *all = malloc(n * 4);
    CHECK(bf_seek(f, wi.data_off) == 0 && bf_read(f, sung, once * 2) == once * 2); bf_close(f);
    for (size_t i = once; i < n; i++) sung[i] = sung[i - once];
    /* chords, plucked twice a second */
    static const double hz[4][4] = { { 110, 220, 277.2, 329.6 }, { 98, 196, 246.9, 293.7 }, { 82.4, 164.8, 207.7, 246.9 }, { 146.8, 293.7, 370, 440 } };
    for (size_t i = 0; i < n; i++) {
        const double t = (double)i / wi.fmt.rate, in = fmod(t, 0.5), g = exp(-4 * in) * fmin(1, in * 200);
        double l = 0, r = 0;
        for (int k = 0; k < 4; k++) for (int h = 1; h < 6; h++) { const double x = sin(6.2831853 * hz[(int)(t / 2) * 7919 % 13 % 4][k] * h * t) / h / h; l += x * (k & 1 ? 0.6 : 1); r += x * (k & 1 ? 1 : 0.6); }
        const double s = 0.6 * sung[i];
        all[2 * i] = (int16_t)fmax(-32768, fmin(32767, s + 3000 * g * l)); all[2 * i + 1] = (int16_t)fmax(-32768, fmin(32767, s + 3000 * g * r));
    }
    const wav_fmt_t fmt = { wi.fmt.rate, 2, 16, false };
    wav_writer_t *w = wav_open(song, &fmt);
    CHECK(w && wav_write(w, all, n * 4) == 0 && wav_close(w, &(rec_tags_t){ .title = "Song", .artist = "Deck", .album = "Album", .track_no = 7, .encoder = "Tape Deck" }) == 0);

    /* apart and together again: to the bit */
    vocals_t *x = vocals_open(wi.fmt.rate); CHECK(x);
    int16_t *m = malloc(n * 4), *o = malloc(n * 4);
    size_t got = 0;
    for (size_t at = 0, k; at < n; at += k) { k = 1 + (size_t)rand() % 3000; if (k > n - at) k = n - at; got += vocals_split(x, all + 2 * at, k, m + 2 * got, o + 2 * got); }
    CHECK(got == n - vocals_late(x)); vocals_close(x);
    for (size_t i = 0; i < 2 * got; i++) CHECK(m[i] + o[i] == all[i]);

    CHECK(render_vocals(song, out, "[00:01.00]Once upon a time", tick, NULL) == RN_OK);
    media_info_t mi;
    CHECK(media_probe(out, &mi) == 0 && mi.stems && mi.channels == 2 && mi.file_channels == 4 && mi.from == FROM_KARAOKE && !strcmp(mi.album, "Album (Karaoke)") && !strcmp(mi.title, "Song") && mi.track_no == 7);
    const uint32_t ms = (uint32_t)((uint64_t)n * 1000 / wi.fmt.rate);
    CHECK(mi.duration_ms + 1 >= ms && mi.duration_ms <= ms + 1);
    char *words = media_lyrics(out); CHECK(words && !strcmp(words, "[00:01.00]Once upon a time")); free(words);
    CHECK(render_vocals(out, song, NULL, tick, NULL) == RN_ERR_KIND);

    /* against the song as the deck's own converter would have it, at the music's bitrate */
    char plain[300], again[300]; snprintf(plain, sizeof plain, "%s/plain.opus", argv[1]); snprintf(again, sizeof again, "%s/again.opus", argv[1]);
    CHECK(render_convert(song, plain, RN_TO_OPUS, 128, tick, NULL) == RN_OK && render_convert(song, again, RN_TO_OPUS, 510, tick, NULL) == RN_OK);
    const sound_t best = play(again, 100), one = play(plain, 100), full = play(out, 100), none = play(out, 0);
    size_t k = best.n < full.n ? best.n : full.n; if (one.n < k) k = one.n;
    const double e1 = off_by(best.pcm, one.pcm, k), e4 = off_by(best.pcm, full.pcm, k);
    /* with the voice down: what is left of it, by how much of the sung wave is still in there */
    double in_all = 0, in_none = 0;
    for (size_t i = 0; i < k; i++) { const size_t j = (size_t)((uint64_t)i * wi.fmt.rate / RATE); const double s = j < n ? sung[j] : 0; in_all += s * best.pcm[2 * i]; in_none += s * none.pcm[2 * i]; }
    const double left = 20 * log10(fabs(in_none) / fabs(in_all));
    printf("one Opus stream of 128 kbps: %.1f dB off. Music and voice added up: %.1f dB off. Voice down: %.1f dB of it left. %u kbps\n", e1, e4, left, mi.kbps);
    /* its slices are those of the sum: the same recording as the song */
    static uint8_t a[200 * SLICE_NARROW], b[200 * SLICE_NARROW], oa[200], ob[200]; int na, nb;
    CHECK(render_slices(song, a, 200, &na, tick, NULL) == RN_OK && render_slices(out, b, 200, &nb, tick, NULL) == RN_OK && abs(na - nb) <= 1);
    slices_plan_t plan; CHECK(slices_plan_make(&plan, SLICES_SCAN_WIDTH, 1)); slices_outline(plan, a, na, oa); slices_outline(plan, b, nb, ob);
    const float alike = slices_outlines(oa, na, ob, nb), same = slices_same(&(slices_song_t){ a, na, SLICE_NARROW }, &(slices_song_t){ b, nb, SLICE_NARROW });
    printf("slices of %d and %d blocks: the same places in %.2f of them, alike in %.2f of those\n", na, nb, alike, same);
    CHECK(alike >= SLICES_MAYBE && same >= SLICES_SAME);
    CHECK(e4 < -20 && e4 < e1 + 3 && left < -20);
    puts("vocals_test OK");
    return 0;
}
