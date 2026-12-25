#include "audio/usb_pcm.h"
#include "soundkit/resample.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FS      2147483648.0f
#define AIM_DB  -12.0f              /* as the ES8389's own level control (audio/mic.c) */
#define TOP_DB  -3.0f
#define MAX_DB  30.0f
#define MIN_DB  -12.0f
#define QUIET   -60.0f              /* below this it's a pause: don't turn the noise up */
#define UP_DB   0.24f               /* a block: 12 dB a second */

struct up {
    uint8_t  ch, bytes;
    size_t   frames;                /* of a block, at the microphone's rate */
    _Atomic bool automatic;
    _Atomic int  level;
    float    gain_db, edge;         /* AUTO's gain; the factor at the end of the last block written */
    float    held_peak;             /* of the block waiting in `held` */
    int32_t *held;                  /* left-justified samples */
    int16_t *tmp;
    rs_t    *rs;
};

up_t *up_create(uint8_t ch, uint8_t bytes, uint32_t rate)
{
    if (ch < 1 || ch > 2 || bytes < 2 || bytes > 4 || rate < 8000 || rate > 48000 || rate % 50) return NULL;
    up_t *u = calloc(1, sizeof *u);
    if (!u) return NULL;
    u->ch = ch;
    u->bytes = bytes;
    u->frames = rate / 50;
    u->automatic = true;
    u->edge = 1;
    u->held = calloc(u->frames * ch, sizeof *u->held);
    u->tmp = malloc(u->frames * 2 * sizeof *u->tmp);
    if (rate != 48000) u->rs = rs_create_rate(2, rate, 48000);
    if (!u->held || !u->tmp || (rate != 48000 && !u->rs)) { up_destroy(u); return NULL; }
    return u;
}

void up_destroy(up_t *u)
{
    if (!u) return;
    if (u->rs) rs_destroy(u->rs);
    free(u->held);
    free(u->tmp);
    free(u);
}

void up_set_level(up_t *u, bool automatic, int level)
{
    u->level = level < 0 ? 0 : level >= UP_LEVELS ? UP_LEVELS - 1 : level;
    u->automatic = automatic;
}

size_t up_in_bytes(const up_t *u) { return u->frames * u->ch * u->bytes; }
float  up_gain_db(const up_t *u) { return u->gain_db; }

static float db(float x) { return x > 1e-7f ? 20 * log10f(x) : -140; }
static float lin(float d) { return powf(10, d / 20); }

/* the gain for a block that peaks at pk */
static float follow(up_t *u, float pk)
{
    float p = db(pk);
    if (p > QUIET) {
        float want = AIM_DB - p;
        if (want > MAX_DB) want = MAX_DB;
        if (want < MIN_DB) want = MIN_DB;
        /* up slowly; down 4 times faster, and at once if it would come out too loud (see up_process) */
        float d = want - u->gain_db;
        u->gain_db += d > UP_DB ? UP_DB : d < -4 * UP_DB ? -4 * UP_DB : d;
    }
    if (p + u->gain_db > TOP_DB) u->gain_db = TOP_DB - p;
    return lin(u->gain_db);
}

size_t up_process(up_t *u, const uint8_t *in, int16_t *out, bool *clipped)
{
    const size_t n = u->frames * u->ch;
    /* the block before this one goes out, ending on a gain that suits both */
    float end, peak = 0;
    int shift = 32 - 8 * u->bytes;
    for (size_t i = 0; i < n; i++) {
        uint32_t v = 0;
        const uint8_t *p = in + i * u->bytes;
        for (int b = 0; b < u->bytes; b++) v |= (uint32_t)p[b] << (8 * b);
        float f = fabsf((float)(int32_t)(v << shift)) / FS;
        if (f > peak) peak = f;
    }
    if (peak > 0.9995f) *clipped = true;             /* too loud for the microphone itself */
    if (u->automatic) {
        end = follow(u, peak);
        if (end * u->held_peak > lin(TOP_DB)) end = lin(TOP_DB) / u->held_peak;
    } else {
        end = lin(3.0f * (float)u->level - 6);
        u->gain_db = db(end);
    }
    const float step = (end - u->edge) / (float)u->frames;
    float g = u->edge;
    for (size_t i = 0; i < u->frames; i++, g += step) {
        for (int c = 0; c < 2; c++) {
            float s = (float)u->held[i * u->ch + (u->ch == 2 ? c : 0)] / 65536.0f * g;
            if (s > 32767 || s < -32768) { *clipped = true; s = s > 0 ? 32767 : -32768; }
            u->tmp[2 * i + c] = (int16_t)lrintf(s);
        }
    }
    u->edge = end;
    u->held_peak = peak;
    for (size_t i = 0; i < n; i++) {
        uint32_t v = 0;
        for (int b = 0; b < u->bytes; b++) v |= (uint32_t)in[i * u->bytes + b] << (8 * b);
        u->held[i] = (int32_t)(v << shift);
    }
    if (u->rs) return rs_process(u->rs, u->tmp, u->frames, out, UP_MAX_OUT);
    memcpy(out, u->tmp, u->frames * 4);
    return u->frames;
}
