/*
 * Makes the sound a soundscape's few lines of text ask for, as a WAV file, and brings it down to 44.1 kHz on the way:
 *
 *     scene SCENE.txt OUT.wav          where SCENE.txt has, say:   scene = rain
 *                                                                  length = 20 s
 *     cc -std=c11 -O2 -Iinclude src/[a-z]*.c examples/scene.c -o scene -lm -lpthread
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "soundkit/resample.h"
#include "soundkit/scape.h"

#define RATE  44100
#define BLOCK 4096                                         /* frames; any multiple of SURF_BLOCK */

static void le(uint8_t *p, uint32_t v, int n) { for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> 8 * i); }
static bool header(FILE *f, uint32_t frames)
{
    uint8_t h[44] = "RIFF....WAVEfmt ";
    le(h + 4, 36 + frames * 4, 4); le(h + 16, 16, 4); le(h + 20, 1, 2); le(h + 22, 2, 2); le(h + 24, RATE, 4); le(h + 28, RATE * 4, 4);
    le(h + 32, 4, 2); le(h + 34, 16, 2); memcpy(h + 36, "data", 4); le(h + 40, frames * 4, 4);
    return !fseek(f, 0, SEEK_SET) && fwrite(h, 1, sizeof h, f) == sizeof h;
}

int main(int argc, char **argv)
{
    if (argc != 3) { fprintf(stderr, "usage: %s SCENE.txt OUT.wav\n", argv[0]); return 2; }
    static char text[SCAPE_TEXT];
    FILE *in = fopen(argv[1], "rb");
    const size_t n = in ? fread(text, 1, sizeof text, in) : 0;
    if (in) fclose(in);
    scape_t sc;
    if (!scape_parse(text, n, &sc)) { fprintf(stderr, "%s isn't a scene\n", argv[1]); return 1; }

    scape_player_t *p = scape_open(&sc);                                   /* makes 48 kHz stereo, block by block */
    rs_t *rs = rs_create_rate(2, SCAPE_RATE, RATE);
    FILE *out = fopen(argv[2], "wb");
    int16_t *a = malloc(BLOCK * 2 * sizeof *a), *b = malloc(BLOCK * 2 * sizeof *b);   /* going down, never more frames come out than went in */
    bool ok = p && rs && out && a && b && header(out, 0);
    uint32_t frames = 0;
    size_t got;
    while (ok && (got = scape_read(p, a, BLOCK))) {
        const size_t made = rs_process(rs, a, got, b, BLOCK);
        ok = fwrite(b, 4, made, out) == made;                              /* this computer is little endian, as a WAV file is */
        frames += (uint32_t)made;
    }
    ok = ok && header(out, frames);
    if (out && fclose(out)) ok = false;
    scape_close(p); rs_destroy(rs); free(a); free(b);
    if (!ok) { fprintf(stderr, "%s couldn't be written\n", argv[2]); return 1; }
    printf("%s: %u.%u s\n", sc.title[0] ? sc.title : "untitled", frames / RATE, frames % RATE * 10 / RATE);
    return 0;
}
