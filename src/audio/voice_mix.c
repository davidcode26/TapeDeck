#include "audio/voice_mix.h"
#include "soundkit/effects.h"
#include "audiofiles/pcm_conv.h"
#include "soundkit/resample.h"
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define FIFO 4096                           /* frames, a power of two: 85 ms */
#define AIM  1200                           /* 25 ms: what a step takes, a block that comes late, and a little */

struct vm {
    fx_t   *fx;
    bool    echo;
    float   level;                          /* glides */
    float   duck;                           /* limiter on the sum */
    /* USB: pushed by one thread, taken by the other */
    int16_t fifo[FIFO];
    atomic_uint head, tail;                 /* frames ever written and read */
    double  frac;
    float   fill;                           /* how full it has been lately */
    atomic_bool wanted, reading;
    bool    primed;
    pconv_t *pc;
    rs_t    *rs;
    wav_fmt_t fmt;
    int16_t *tmp, *tmp48;
};

vm_t *vm_create(void)
{
    vm_t *v = calloc(1, sizeof *v);
    if (v && !(v->fx = fx_create(48000, 1))) { free(v); return NULL; }
    if (v) { v->duck = 1; fx_set(v->fx, &(fx_params_t){ 0 }); }
    return v;
}

void vm_destroy(vm_t *v)
{
    if (!v) return;
    vm_usb_close(v);
    fx_destroy(v->fx);
    free(v);
}

void vm_reset(vm_t *v)
{
    fx_reset(v->fx);
    v->level = 0;
    v->duck = 1;
}

bool vm_usb_open(vm_t *v, const wav_fmt_t *f)
{
    v->fmt = *f;
    v->pc = pconv_new(f, 0, 1);
    uint32_t r = v->pc ? pconv_rate(v->pc) : 0;
    v->tmp = malloc((f->rate / 100 + 1) * sizeof(int16_t));
    if (r && r != 48000) { v->rs = rs_create_rate(1, r, 48000); if (v->rs) v->tmp48 = malloc(rs_max_out_of(v->rs, r / 100 + 1) * sizeof(int16_t)); }
    atomic_store(&v->head, 0);
    atomic_store(&v->tail, 0);
    v->frac = 0;
    v->fill = AIM;
    v->primed = false;
    bool ok = r && v->tmp && (r == 48000 || v->tmp48);
    atomic_store(&v->reading, true);
    atomic_store(&v->wanted, ok);
    return ok;
}

bool vm_usb_wanted(vm_t *v) { return atomic_load(&v->wanted); }
void vm_usb_gone(vm_t *v) { atomic_store(&v->wanted, false); atomic_store(&v->reading, false); }

void vm_usb_close(vm_t *v)
{
    atomic_store(&v->wanted, false);
    while (atomic_load(&v->reading)) usleep(2000);
    pconv_free(v->pc);
    rs_destroy(v->rs);
    free(v->tmp);
    free(v->tmp48);
    v->pc = NULL;
    v->rs = NULL;
    v->tmp = v->tmp48 = NULL;
}

void vm_usb_push(vm_t *v, const void *raw)
{
    size_t n = pconv_run(v->pc, raw, v->fmt.rate / 100, v->tmp);
    const int16_t *s = v->tmp;
    if (v->rs) { n = rs_process(v->rs, v->tmp, n, v->tmp48, rs_max_out_of(v->rs, n)); s = v->tmp48; }
    unsigned h = atomic_load(&v->head), room = FIFO - (h - atomic_load(&v->tail));
    if (n > room) n = room;
    for (size_t i = 0; i < n; i++) v->fifo[(h + i) % FIFO] = s[i];
    atomic_store(&v->head, h + (unsigned)n);
}

/* 10 ms out of the queue, a little faster or slower than it went in */
static void usb_take(vm_t *v, int16_t *out)
{
    unsigned t = atomic_load(&v->tail), have = atomic_load(&v->head) - t;
    memset(out, 0, VM_STEP * sizeof *out);
    if (have > 3 * AIM) { t += have - AIM; have = AIM; v->fill = AIM; }      /* something held us up: catch up at once */
    if (!v->primed) { if (have < AIM) return; v->primed = true; }
    v->fill += 0.02f * ((float)have - v->fill);
    double step = 1 + 0.005 * fmax(-1, fmin(1, (v->fill - AIM) / AIM));       /* up to 0.5 %: 8 cents, too little to hear */
    double p = v->frac;
    if ((unsigned)(p + step * VM_STEP) + 2 > have) { v->primed = false; atomic_store(&v->tail, t); return; }      /* ran dry */
    for (int i = 0; i < VM_STEP; i++, p += step) {
        unsigned k = (unsigned)p;
        float f = (float)(p - k), a = v->fifo[(t + k) % FIFO], b = v->fifo[(t + k + 1) % FIFO];
        out[i] = (int16_t)lrintf(a + f * (b - a));
    }
    unsigned used = (unsigned)p;
    v->frac = p - used;
    atomic_store(&v->tail, t + used);
}

void vm_mix(vm_t *v, int16_t *m, const int16_t *board, uint8_t level, bool echo)
{
    int16_t voice[VM_STEP];
    bool usb = atomic_load(&v->wanted), any = board || usb;
    if (board) for (int i = 0; i < VM_STEP; i++) voice[i] = (int16_t)((board[2 * i] + board[2 * i + 1]) / 2);
    else if (usb) usb_take(v, voice);
    else memset(voice, 0, sizeof voice);
    if (echo != v->echo) {
        v->echo = echo;
        fx_set(v->fx, &(fx_params_t){ .reverb = echo, .size = 45, .tone = 55, .mix = 30 });
    }
    fx_process(v->fx, voice, VM_STEP);
    /* 50 is as it comes, 100 four times that */
    float want = any ? (float)level * (float)level / 2500 : 0, step = (want - v->level) / VM_STEP;
    for (int i = 0; i < VM_STEP; i++) {
        v->level += step;
        const float sung = (float)voice[i] * v->level, l = m[2 * i] + sung, r = m[2 * i + 1] + sung, most = fmaxf(fabsf(l), fabsf(r));
        v->duck += 0.0002f * (1 - v->duck);
        if (most * v->duck > 32000) v->duck = 32000 / most;
        m[2 * i] = (int16_t)lrintf(l * v->duck);
        m[2 * i + 1] = (int16_t)lrintf(r * v->duck);
    }
    v->level = want;
}
