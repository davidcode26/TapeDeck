/* The board's speaker: AAudio. As on the iPhone (mac/sound.c) some sound is kept ready while a song plays, because Android fetches it in
 * pieces and may be late with the screen off: a whole piece (over Bluetooth 170 ms) and SND_MORE_MS, at least SND_KEEP_MS. When headphones come or go Android ends the stream, and the next sound opens one to what is there
 * then.
 * The microphone is open only while the ear listens: reading it then sets the pace, and else the speaker does. Android asks the user the
 * first time, and until that is answered nothing else happens here. It is the sound as speech recognition gets it: of that Android wants
 * that nothing is taken out of it and nobody rides its level, which would make of music something else. */
#include "android.h"
#include "chip.h"
#include "mac.h"
#include <aaudio/AAudio.h>
#include <math.h>
#include <stdatomic.h>

struct chip_codec { esp_codec_dev_sample_info_t f; bool open; };
static struct chip_codec s_dev;
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;     /* for all of these, but s_st, which only the speaker's task sets, with s_st_m held */
static pthread_cond_t s_c;                              /* its clock doesn't jump */
static pthread_once_t s_once = PTHREAD_ONCE_INIT;
static int16_t *s_d;
static size_t s_cap, s_n, s_first;                      /* samples */
static int s_ch;
#define SND_MORE_MS 80
static _Atomic uint32_t s_keep = SND_KEEP_MS;           /* ms */
static AAudioStream *s_st;
static pthread_mutex_t s_st_m = PTHREAD_MUTEX_INITIALIZER;
static _Atomic bool s_dead;                             /* Android has ended it */
static _Atomic float s_gain = 1;
static _Atomic uint32_t s_missing;                      /* frames of silence, because nothing was there in time */
static int64_t s_told;

esp_codec_dev_handle_t board_codec(void);
esp_codec_dev_handle_t board_codec(void) { return &s_dev; }
static void once(void) { pthread_condattr_t a; pthread_condattr_init(&a); pthread_condattr_setclock(&a, CLOCK_MONOTONIC); pthread_cond_init(&s_c, &a); }
static bool nap(int64_t end)                            /* s_m held */
{
    const int64_t left = end - esp_timer_get_time();
    if (left <= 0) return false;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_nsec += (long)(left % 1000000 * 1000);
    t.tv_sec += (time_t)(left / 1000000) + t.tv_nsec / 1000000000;
    t.tv_nsec %= 1000000000;
    pthread_cond_timedwait(&s_c, &s_m, &t);
    return true;
}
static void take(int16_t *o, size_t n) { for (size_t i = 0; i < n; i++) { o[i] = s_d[s_first]; if (++s_first == s_cap) s_first = 0; } s_n -= n; }
static void put(const int16_t *p, size_t n) { for (size_t i = 0, at = (s_first + s_n) % s_cap; i < n; i++) { s_d[at] = p[i]; if (++at == s_cap) at = 0; } s_n += n; }

static aaudio_data_callback_result_t fetch(AAudioStream *st, void *arg, void *to, int32_t frames)
{
    (void)st; (void)arg;
    int16_t *o = to;
    const size_t want = (size_t)frames * (size_t)s_ch;
    pthread_mutex_lock(&s_m);
    const size_t n = s_n < want ? s_n : want;
    take(o, n);
    if (s_told) s_missing += (uint32_t)((want - n) / (size_t)s_ch);
    pthread_cond_broadcast(&s_c);
    pthread_mutex_unlock(&s_m);
    const float g = s_gain;
    if (g < 1) for (size_t i = 0; i < n; i++) o[i] = (int16_t)((float)o[i] * g);
    memset(o + n, 0, (want - n) * 2);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
static void ended(AAudioStream *st, void *arg, aaudio_result_t e)
{
    (void)st; (void)arg;
    chip_log('I', "sound", "Android has ended the speaker's stream: %s", AAudio_convertResultToText(e));
    s_dead = true;
}
static void shut(void)
{
    pthread_mutex_lock(&s_st_m);
    AAudioStream *st = s_st;
    s_st = NULL;
    pthread_mutex_unlock(&s_st_m);
    if (!st) return;
    AAudioStream_requestStop(st);
    AAudioStream_close(st);
}
static bool start(void)
{
    AAudioStreamBuilder *b;
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return false;
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setSampleRate(b, (int32_t)s_dev.f.sample_rate);
    AAudioStreamBuilder_setChannelCount(b, s_dev.f.channel);
    AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_MEDIA);
    AAudioStreamBuilder_setContentType(b, AAUDIO_CONTENT_TYPE_MUSIC);
    AAudioStreamBuilder_setDataCallback(b, fetch, NULL);
    AAudioStreamBuilder_setErrorCallback(b, ended, NULL);
    AAudioStream *st = NULL;
    s_dead = false;
    aaudio_result_t e = AAudioStreamBuilder_openStream(b, &st);
    AAudioStreamBuilder_delete(b);
    if (e == AAUDIO_OK && (e = AAudioStream_requestStart(st)) != AAUDIO_OK) { AAudioStream_close(st); st = NULL; }
    if (e != AAUDIO_OK) { chip_log('E', "sound", "the speaker doesn't start: %s", AAudio_convertResultToText(e)); return false; }
    chip_log('I', "sound", "the speaker is on: Android fetches %d ms at once and keeps %d", (int)(AAudioStream_getFramesPerBurst(st) * 1000 / (int)s_dev.f.sample_rate),
             (int)(AAudioStream_getBufferSizeInFrames(st) * 1000 / (int)s_dev.f.sample_rate));
    const uint32_t keep = (uint32_t)(AAudioStream_getFramesPerBurst(st) * 1000 / (int)s_dev.f.sample_rate) + SND_MORE_MS;
    s_keep = keep < SND_KEEP_MS ? SND_KEEP_MS : keep > 400 ? 400 : keep;
    pthread_mutex_lock(&s_st_m);
    s_st = st;
    pthread_mutex_unlock(&s_st_m);
    return true;
}

int esp_codec_dev_open(esp_codec_dev_handle_t d, esp_codec_dev_sample_info_t *f)
{
    if (d->open) return -1;
    pthread_once(&s_once, once);
    d->f = *f;
    s_ch = f->channel;
    s_cap = f->sample_rate / 1000 * SND_QUEUE_MS * (size_t)s_ch;
    s_d = calloc(s_cap, 2);
    s_n = s_first = 0;
    s_told = 0;
    s_missing = 0;
    d->open = true;
    return 0;
}

/* ---- the microphone ---- */
#define MIC_KEEP_MS 300                                 /* may wait here before some is lost */
static AAudioStream *s_in;                              /* one task at a time has it: whoever started the microphones, or reads them */
static bool s_wants;                                    /* they are to be on */
static int64_t s_tried;
static _Atomic uint32_t s_in_late = 30;
enum { MAY_NOT = 1, MAY };
static pthread_mutex_t s_may_m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_may_c = PTHREAD_COND_INITIALIZER;
static int s_may;                                       /* 0: not answered */
void and_mic_may(bool yes) { pthread_mutex_lock(&s_may_m); s_may = yes ? MAY : MAY_NOT; pthread_cond_broadcast(&s_may_c); pthread_mutex_unlock(&s_may_m); }
static bool may_listen(void)                            /* asks, and waits for the answer. Without one it is no */
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += 60;
    pthread_mutex_lock(&s_may_m);
    s_may = 0;
    pthread_mutex_unlock(&s_may_m);
    and_call("mic", 0);
    pthread_mutex_lock(&s_may_m);
    while (!s_may && !pthread_cond_timedwait(&s_may_c, &s_may_m, &t)) {}
    const bool yes = s_may == MAY;
    pthread_mutex_unlock(&s_may_m);
    return yes;
}
static void in_shut(void)
{
    if (!s_in) return;
    AAudioStream_requestStop(s_in);
    AAudioStream_close(s_in);
    s_in = NULL;
}
static void in_start(uint32_t rate)
{
    AAudioStreamBuilder *b;
    s_tried = esp_timer_get_time();
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return;
    AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_INPUT);
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setSampleRate(b, (int32_t)rate);
    AAudioStreamBuilder_setChannelCount(b, 1);
    AAudioStreamBuilder_setInputPreset(b, AAUDIO_INPUT_PRESET_VOICE_RECOGNITION);
    AAudioStreamBuilder_setBufferCapacityInFrames(b, (int32_t)(rate / 1000 * MIC_KEEP_MS));
    AAudioStream *st = NULL;
    aaudio_result_t e = AAudioStreamBuilder_openStream(b, &st);
    AAudioStreamBuilder_delete(b);
    if (e == AAUDIO_OK && (e = AAudioStream_requestStart(st)) != AAUDIO_OK) { AAudioStream_close(st); st = NULL; }
    if (e != AAUDIO_OK) { chip_log('E', "sound", "the microphone doesn't start: %s", AAudio_convertResultToText(e)); return; }
    chip_log('I', "sound", "the microphone is on: Android gives %d ms at once", (int)(AAudioStream_getFramesPerBurst(st) * 1000 / (int)rate));
    s_in = st;
}
/* How old the newest sound is when it gets here: Android says when one of them was at the microphone */
static void in_late(uint32_t rate)
{
    static float mean;
    int64_t frame, ns;
    if (AAudioStream_getTimestamp(s_in, CLOCK_MONOTONIC, &frame, &ns) != AAUDIO_OK) return;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    const double ms = (double)((int64_t)t.tv_sec * 1000000000 + t.tv_nsec - ns) / 1e6 - (double)(AAudioStream_getFramesRead(s_in) - frame) * 1000 / rate;
    if (ms < 0 || ms > 500) return;
    mean = mean > 0 ? mean + ((float)ms - mean) / 50 : (float)ms;
    s_in_late = (uint32_t)mean;
}
uint32_t mac_in_late_ms(void);
uint32_t mac_in_late_ms(void) { return s_in_late; }
static bool in_read(esp_codec_dev_handle_t d, int16_t *o, size_t frames)        /* one channel, for all of them */
{
    size_t n = 0;
    while (n < frames) {
        const aaudio_result_t r = AAudioStream_read(s_in, o + n, (int32_t)(frames - n), 500000000);
        if (r <= 0) {                                   /* a headset came or went, or somebody else has it: the next one opens it anew */
            if (r) chip_log('W', "sound", "the microphone is gone: %s", AAudio_convertResultToText(r));
            in_shut();
            return false;
        }
        n += (size_t)r;
    }
    in_late(d->f.sample_rate);
    for (size_t i = frames; i--;) for (int c = d->f.channel; c--;) o[i * d->f.channel + (size_t)c] = o[i];
    return true;
}
/* The deck sets its level only when it is going to listen */
int esp_codec_dev_set_in_gain(esp_codec_dev_handle_t d, float db)
{
    (void)db;
    if (!d->open || s_wants) return 0;
    s_wants = may_listen();
    if (s_wants) in_start(d->f.sample_rate);
    return 0;
}

int esp_codec_dev_close(esp_codec_dev_handle_t d)
{
    s_wants = false;
    in_shut();
    shut();                                             /* nothing is fetched any more when this returns */
    pthread_mutex_lock(&s_m);
    free(s_d);
    s_d = NULL;
    s_cap = s_n = s_first = 0;
    d->open = false;
    pthread_mutex_unlock(&s_m);
    return 0;
}
int esp_codec_dev_set_out_vol(esp_codec_dev_handle_t d, int v) { (void)d; s_gain = v ? powf(10, (-50 + (float)v / 2) / 20) : 0; return 0; }
int chip_codec_reg(int reg, int v) { (void)reg; (void)v; return 0; }

int esp_codec_dev_write(esp_codec_dev_handle_t d, void *p, int n)
{
    if (!d->open) return -1;
    if (s_st && s_dead) shut();
    if (!s_st && !start()) { usleep(100000); return -1; }
    const int64_t now = esp_timer_get_time();
    if (!s_told) s_told = now;
    else if (now - s_told > 10000000) {                 /* gaps are written down, so that they can be looked for */
        const uint32_t gone = atomic_exchange(&s_missing, 0);
        if (gone) chip_log('W', "sound", "%u ms of silence in the last %d s: too late", (unsigned)(gone * 1000ull / d->f.sample_rate), (int)((now - s_told) / 1000000));
        s_told = now;
    }
    const int16_t *in = p;
    size_t left = (size_t)n / 2;
    pthread_mutex_lock(&s_m);
    while (left && !s_dead) {
        size_t k = (s_cap - s_n) / (size_t)s_ch * (size_t)s_ch;
        if (k > left) k = left;
        put(in, k);
        in += k;
        left -= k;
        if (left && !k && !nap(now + 1000000)) break;
    }
    pthread_mutex_unlock(&s_m);
    if (!left) return 0;
    shut();                                             /* the next sound opens it anew */
    return -1;
}
/* The microphone, or else the speaker's clock: until there is room for the next piece. The first time more room is made, filled up with silence */
int esp_codec_dev_read(esp_codec_dev_handle_t d, void *p, int n)
{
    if (!d->open) return -1;
    if (s_wants) {
        if (!s_in && esp_timer_get_time() - s_tried > 1000000) in_start(d->f.sample_rate);
        if (!s_in) return -1;
        return in_read(d, p, (size_t)n / 2 / d->f.channel) ? 0 : -1;
    }
    memset(p, 0, (size_t)n);
    if (!s_st || s_dead) { usleep((useconds_t)((size_t)n / 2 / d->f.channel * 1000000 / d->f.sample_rate)); return 0; }
    const size_t want = d->f.sample_rate / 1000 * s_keep * (size_t)s_ch;
    const int64_t end = esp_timer_get_time() + 100000;
    pthread_mutex_lock(&s_m);
    if (s_cap < want) {
        const size_t cap = want + s_cap, was = s_n, quiet = was < want ? want - was : 0;
        int16_t *o = calloc(cap, 2);
        take(o + quiet, was);
        free(s_d);
        s_d = o;
        s_cap = cap;
        s_first = 0;
        s_n = quiet + was;
    }
    while (s_n > want && !s_dead && nap(end)) {}
    pthread_mutex_unlock(&s_m);
    return 0;
}

/* What waits here, except the next SND_STAY_MS: how many frames; the first of them go to old (stereo). Whoever writes to it waits meanwhile */
size_t mac_out_back(int16_t *old, size_t want, size_t *got);
size_t mac_out_back(int16_t *old, size_t want, size_t *got)
{
    *got = 0;
    if (!s_st || s_ch != 2) return 0;
    pthread_mutex_lock(&s_m);
    const size_t stay = s_dev.f.sample_rate / 1000 * SND_STAY_MS * 2, back = s_n > stay ? (s_n - stay) / 2 : 0;
    *got = back < want ? back : want;
    for (size_t i = 0; i < *got * 2; i++) old[i] = s_d[(s_first + stay + i) % s_cap];
    s_n -= back * 2;
    pthread_cond_broadcast(&s_c);
    pthread_mutex_unlock(&s_m);
    return back;
}
uint32_t mac_out_delay_ms(void);
uint32_t mac_out_delay_ms(void)                         /* until what is written now is heard */
{
    static _Atomic uint32_t ms = SND_KEEP_MS + 60;
    static _Atomic int64_t at = -1000000;
    const int64_t now = esp_timer_get_time();
    if (now - at < 500000) return ms;                   /* asked for every bit of sound */
    at = now;
    int64_t frame, ns;
    if (pthread_mutex_trylock(&s_st_m)) return ms;
    if (s_st && AAudioStream_getTimestamp(s_st, CLOCK_MONOTONIC, &frame, &ns) == AAUDIO_OK) {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        const double heard = (double)frame + (double)((int64_t)t.tv_sec * 1000000000 + t.tv_nsec - ns) * s_dev.f.sample_rate / 1e9;
        const double d = ((double)AAudioStream_getFramesWritten(s_st) - heard) * 1000 / s_dev.f.sample_rate;
        if (d >= 0 && d < 1000) ms = s_keep + (uint32_t)d;
    }
    pthread_mutex_unlock(&s_st_m);
    return ms;
}
