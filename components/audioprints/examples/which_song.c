/*
 * Which of these songs is in this clip?    which_song clip.wav song1.wav song2.wav ...
 *
 * Makes a print of each song, then listens to the clip as a microphone would deliver it and says which song it is and where
 * in it the clip begins. WAV files with 16 bits, any rate from 8 kHz and any number of channels.
 *
 *     cc -std=c11 -O2 -Iinclude src/tones.c src/print.c src/rough.c examples/which_song.c -lm -o which_song
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audioprints/print.h"

typedef struct { uint8_t *steps; int n, room; } song_t;      /* a print: PRINT_STEP bytes for each 0.48 s */
static song_t *s_songs;

static uint32_t le(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }

/* the samples of a WAV file */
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

/* tones gives 8 values a second; every TONES_STEP-th one becomes a step of the print */
static void to_print(void *arg, uint32_t n, const float v[TONES])
{
    song_t *s = arg;
    if (n % TONES_STEP) return;
    if (s->n == s->room && !(s->steps = realloc(s->steps, (size_t)(s->room += 512) * PRINT_STEP))) exit(1);
    print_pack(v, s->steps + (size_t)s->n++ * PRINT_STEP);
}

static void to_search(void *arg, uint32_t n, const float v[TONES]) { (void)n; print_find_heard(arg, v); }

/* the search asks for parts of a print again; here they are in memory, in Tape Deck on the card */
static int read_steps(void *arg, uint32_t song, int step, int n, uint8_t *out)
{
    (void)arg;
    const song_t *s = &s_songs[song];
    if (step >= s->n) return 0;
    if (n > s->n - step) n = s->n - step;
    memcpy(out, s->steps + (size_t)step * PRINT_STEP, (size_t)n * PRINT_STEP);
    return n;
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s clip.wav song.wav ...\n", argv[0]); return 2; }
    const int songs = argc - 2;
    uint32_t rate;
    int ch;
    size_t frames;
    int16_t *pcm;
    if (!(s_songs = calloc((size_t)songs, sizeof *s_songs))) return 1;

    for (int i = 0; i < songs; i++) {                        /* 1. a print of each song: once, and kept */
        if (!(pcm = wav(argv[i + 2], &rate, &ch, &frames))) return 1;
        tones_t *t = tones_create(rate, ch, to_print, &s_songs[i]);
        if (!t) return 1;
        tones_feed(t, pcm, frames);
        tones_destroy(t);
        free(pcm);
        printf("%s: %d steps, %d bytes\n", argv[i + 2], s_songs[i].n, s_songs[i].n * PRINT_STEP);
    }

    if (!(pcm = wav(argv[1], &rate, &ch, &frames))) return 1;
    print_find_t *f = print_find_create();
    tones_t *t = f ? tones_create(rate, ch, to_search, f) : NULL;
    if (!t) return 1;
    print_find_start(f);
    print_hit_t hit;
    bool found = false, all = false;
    for (size_t at = 0; at < frames && !found; at += rate) {  /* 2. the clip, a second at a time */
        tones_feed(t, pcm + at * (size_t)ch, frames - at < rate ? frames - at : rate);
        if (!print_find_part(f, read_steps, NULL)) continue; /* too early: under 4.8 s */
        if (!all) {                                          /* 3. every song gets its turn, once */
            for (int i = 0; i < songs; i++) {
                print_find_song(f, (uint32_t)i);
                print_find_look(f, s_songs[i].steps, (size_t)s_songs[i].n);
            }
            print_find_all(f);
            all = true;
        }
        found = print_find_answer(f, &hit, read_steps, NULL, NULL);     /* 4. only when one is clearly ahead */
        if (found) printf("after %.1f s: %s, the clip begins %.1f s into it (like %.2f)\n", (double)(at + rate) / rate, argv[hit.song + 2], hit.at * 0.48, (double)hit.like);
    }
    if (!found) printf("none of them for certain\n");
    tones_destroy(t);
    print_find_destroy(f);
    free(pcm);
    return found ? 0 : 1;
}
