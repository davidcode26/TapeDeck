#include "play/wind.h"
#include "esp_heap_caps.h"
#include <stdlib.h>
#include <string.h>

#define AAC_BEFORE_MS 100                   /* AAC needs the frames before; the reader sees to that for Opus and MP3 */
#define EDGE_MS       8                     /* faded, or every piece would click */

/* Put where it belongs, not one after the other: a frame that can't be decoded leaves a hole and moves nothing */
static void take(void *ctx, int16_t *pcm, size_t frames, uint8_t ch)
{
    wind_t *w = ctx;
    if (!w->want) {                                             /* only now it is known what comes out (AAC+) */
        w->want = (size_t)w->d->rate * WIND_PIECE_MS / 1000;
        w->ch = ch;
        const size_t need = w->want * ch;
        if (need > w->cap) {
            free(w->pcm);
            w->pcm = heap_caps_malloc(need * sizeof(int16_t), MALLOC_CAP_SPIRAM);
            w->cap = w->pcm ? need : 0;
        }
        if (!w->pcm) { w->failed = true; return; }
        memset(w->pcm, 0, need * sizeof(int16_t));
    }
    if (w->failed || ch != w->ch) return;
    int64_t at = w->raw * w->d->rate / w->mi->sample_rate - w->from * w->d->rate / 1000;
    w->raw += (int64_t)frames * w->mi->sample_rate / w->d->rate;
    if (at < 0) {
        if (-at >= (int64_t)frames) return;
        pcm += -at * ch;
        frames -= (size_t)-at;
        at = 0;
    }
    if (at >= (int64_t)w->want) return;
    if (frames > w->want - (size_t)at) frames = w->want - (size_t)at;
    memcpy(w->pcm + (size_t)at * ch, pcm, frames * ch * sizeof(int16_t));
    if ((size_t)at + frames > w->frames) w->frames = (size_t)at + frames;
}

static void finish(wind_t *w)
{
    const size_t n = w->frames, ch = w->ch;
    size_t edge = (size_t)w->d->rate * EDGE_MS / 1000;
    if (edge > n / 2) edge = n / 2;
    for (size_t i = 0; i < n; i++) {
        const size_t near = i < n - 1 - i ? i : n - 1 - i;
        for (size_t c = 0; c < ch; c++) {
            int32_t v = w->pcm[i * ch + c];
            if (near < edge) v = v * (int32_t)near / (int32_t)edge;
            w->pcm[i * ch + c] = (int16_t)(v / (1 << WIND_QUIET));
        }
    }
    if (!w->back) return;
    for (size_t a = 0, b = n - 1; a < b; a++, b--)
        for (size_t c = 0; c < ch; c++) {
            const int16_t t = w->pcm[a * ch + c];
            w->pcm[a * ch + c] = w->pcm[b * ch + c];
            w->pcm[b * ch + c] = t;
        }
}

int wind_piece(wind_t *w, media_reader_t *r, const media_info_t *mi, decoder_t *d, uint8_t *buf, size_t cap, uint32_t from_ms, bool back)
{
    w->mi = mi;
    w->d = d;
    w->from = from_ms;
    w->back = back;
    w->failed = false;
    w->want = w->frames = 0;
    const uint32_t before = mi->fmt == MF_M4A ? AAC_BEFORE_MS : 0;
    if (mi->duration_ms && from_ms >= mi->duration_ms) return 0;
    if (mr_seek_ms(r, from_ms > before ? from_ms - before : 0)) return -1;
    if (mi->fmt != MF_M4A) decoder_reset(d);                    /* an AAC one would be made anew, eight times a second */
    for (;;) {
        const int64_t raw = (int64_t)mr_raw_samples(r) - mi->pre_skip;
        if (raw * 1000 >= (int64_t)(from_ms + WIND_PIECE_MS) * mi->sample_rate) break;
        size_t len;
        uint32_t samples;
        const int rc = mr_read(r, buf, cap, &len, &samples);
        if (rc < 0) return -1;
        if (!rc) break;
        if (len > cap) continue;
        w->raw = raw;
        decoder_run(d, buf, len, take, w);                      /* right after an MP3 seek the first ones may fail */
        if (w->failed) return -1;
    }
    if (!w->frames) return w->want || !mi->duration_ms ? 0 : -1;
    finish(w);
    return 1;
}

void wind_free(wind_t *w)
{
    free(w->pcm);
    w->pcm = NULL;
    w->cap = 0;
}
