/* The board's speaker and microphones, and Bluetooth ones: Audio Queues of CoreAudio, which convert whatever rate the device has. */
#include "chip.h"
#include "mac.h"
#include <AudioToolbox/AudioToolbox.h>
#include <TargetConditionals.h>
#include <mach/mach_time.h>
#include <math.h>
#include <stdatomic.h>
#if TARGET_OS_IPHONE
void ios_session(bool in, bool on);                      /* ios/devices.m: asks iOS for the sound */
extern _Atomic uint32_t ios_mic_may;                     /* there, too: goes up when iOS lets a microphone be opened that it refused before; 0: it doesn't yet */
#endif

#define BUFS (SND_AHEAD_MS / 10)                        /* of 10 ms */
struct snd {
    AudioQueueRef q;
    pthread_mutex_t m;
    pthread_cond_t c;
    int16_t *d;
    size_t cap, n, first;                               /* samples */
    uint8_t ch;
    uint32_t rate;
    _Atomic float gain;
    bool in, closing;
    _Atomic uint32_t missing;                           /* frames of silence, because nothing was there in time */
    int64_t told;
    bool started, given_up;                             /* begin() is through; nobody waits for it any more */
    OSStatus e;
};

_Atomic int mac_mics;
static void take(snd_t *s, int16_t *out, size_t n) { for (size_t i = 0; i < n; i++) { out[i] = s->d[s->first]; s->first = (s->first + 1) % s->cap; } s->n -= n; }
static void put(snd_t *s, const int16_t *p, size_t n) { for (size_t i = 0, at = (s->first + s->n) % s->cap; i < n; i++) { s->d[at] = p[i]; at = (at + 1) % s->cap; } s->n += n; }
static void louder(int16_t *p, size_t n, float g)
{
    if (g == 1) return;
    for (size_t i = 0; i < n; i++) { const float v = (float)p[i] * g; p[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
}

static void on_out(void *arg, AudioQueueRef q, AudioQueueBufferRef b)
{
    snd_t *s = arg;
    const size_t want = b->mAudioDataBytesCapacity / 2;
    int16_t *out = b->mAudioData;
    pthread_mutex_lock(&s->m);
    const size_t n = s->n < want ? s->n : want;
    take(s, out, n);
    const bool closing = s->closing;
    if (s->told && !closing) s->missing += (uint32_t)((want - n) / s->ch);
    pthread_cond_broadcast(&s->c);
    pthread_mutex_unlock(&s->m);
    louder(out, n, s->gain);
    /* silent in the simulator and worked by a script (click.py): it comes out of the Mac, whatever is on there. TD_LOUD=1 to hear it */
    static int loud = -1;
    if (loud < 0) loud = getenv("TD_LOUD") || !(TARGET_OS_SIMULATOR || getenv("TD_QUIET"));
    if (!loud) memset(out, 0, n * 2);
    memset(out + n, 0, (want - n) * 2);
    b->mAudioDataByteSize = b->mAudioDataBytesCapacity;
    if (!closing) AudioQueueEnqueueBuffer(q, b, 0, NULL);
}

/* How old the newest sound is when it gets here. CoreAudio says when a piece began, and the device how long it takes before that */
static _Atomic uint32_t s_in_late = 30;
uint32_t mac_in_before_ms(void);                        /* devices */
uint32_t mac_in_late_ms(void);
uint32_t mac_in_late_ms(void) { return s_in_late + mac_in_before_ms(); }
static void lateness(const AudioTimeStamp *t, size_t frames, double rate)
{
    static _Atomic float mean;
    if (!t || !(t->mFlags & kAudioTimeStampHostTimeValid) || rate < 1) return;
    static mach_timebase_info_data_t b;
    if (!b.denom) mach_timebase_info(&b);
    const double ms = (double)(int64_t)(mach_absolute_time() - t->mHostTime) * b.numer / b.denom / 1e6 - (double)frames * 1000 / rate;
    if (ms < 0 || ms > 500) return;
    mean = mean > 0 ? mean + ((float)ms - mean) / 50 : (float)ms;        /* some come together: over half a second */
    s_in_late = (uint32_t)mean;
}
static void on_in(void *arg, AudioQueueRef q, AudioQueueBufferRef b, const AudioTimeStamp *t, UInt32 np, const AudioStreamPacketDescription *d)
{
    (void)np; (void)d;
    snd_t *s = arg;
    const size_t n = b->mAudioDataByteSize / 2;
    lateness(t, n / s->ch, s->rate);
    louder(b->mAudioData, n, s->gain);
    pthread_mutex_lock(&s->m);
    if (n > s->cap - s->n) { const size_t drop = n - (s->cap - s->n); s->first = (s->first + drop) % s->cap; s->n -= drop; }     /* nobody reads: the oldest go */
    put(s, b->mAudioData, n);
    const bool closing = s->closing;
    pthread_cond_broadcast(&s->c);
    pthread_mutex_unlock(&s->m);
    if (!closing) AudioQueueEnqueueBuffer(q, b, 0, NULL);
}

/* Some outputs never start, such as that of a meeting program that isn't running, and CoreAudio waits for them for ever. */
static void *begin(void *arg)
{
    snd_t *s = arg;
    const OSStatus e = AudioQueueStart(s->q, NULL);
    pthread_mutex_lock(&s->m);
    s->e = e;
    s->started = true;
    const bool given_up = s->given_up;
    pthread_cond_broadcast(&s->c);
    pthread_mutex_unlock(&s->m);
    if (given_up) snd_close(s);
    return NULL;
}
static bool nap(snd_t *s, int64_t end);

static snd_t *start(uint32_t rate, uint8_t ch, uint32_t ms, const char *uid, bool in)
{
    snd_t *s = calloc(1, sizeof *s);
    pthread_mutex_init(&s->m, NULL);
    pthread_cond_init(&s->c, NULL);
    s->ch = ch;
    s->rate = rate;
    s->in = in;
    if (in) mac_mics++;
    s->gain = 1;
#if TARGET_OS_IPHONE
    ios_session(in, true);
#endif
    s->cap = (size_t)rate * ms / 1000 * ch;
    s->d = calloc(s->cap, 2);
    const AudioStreamBasicDescription f = { .mSampleRate = rate, .mFormatID = kAudioFormatLinearPCM, .mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked,
                                            .mBytesPerPacket = 2u * ch, .mFramesPerPacket = 1, .mBytesPerFrame = 2u * ch, .mChannelsPerFrame = ch, .mBitsPerChannel = 16 };
    OSStatus e = in ? AudioQueueNewInput(&f, on_in, s, NULL, NULL, 0, &s->q) : AudioQueueNewOutput(&f, on_out, s, NULL, NULL, 0, &s->q);
#if !TARGET_OS_IPHONE
    if (!e && uid) {
        CFStringRef u = CFStringCreateWithCString(NULL, uid, kCFStringEncodingUTF8);
        e = AudioQueueSetProperty(s->q, kAudioQueueProperty_CurrentDevice, &u, sizeof u);
        CFRelease(u);
    }
#endif
    for (int i = 0; !e && i < BUFS; i++) {
        AudioQueueBufferRef b;
        if ((e = AudioQueueAllocateBuffer(s->q, rate / 100 * 2 * ch, &b))) break;
        if (in) e = AudioQueueEnqueueBuffer(s->q, b, 0, NULL);
        else on_out(s, s->q, b);
    }
    pthread_t id;
    if (!e && !uid) e = AudioQueueStart(s->q, NULL);
    else if (!e && !(e = pthread_create(&id, NULL, begin, s))) {
        pthread_detach(id);
        const int64_t end = esp_timer_get_time() + (in ? 60 : 5) * 1000000ll;      /* macOS may ask first whether the app may listen */
        pthread_mutex_lock(&s->m);
        while (!s->started && nap(s, end)) {}
        s->given_up = !s->started;
        e = s->started ? s->e : kAudioQueueErr_CannotStart;
        const bool given_up = s->given_up;
        pthread_mutex_unlock(&s->m);
        if (given_up) return NULL;                      /* begin() clears it away, should it ever come back */
    }
    if (!e) return s;
    chip_log('E', "sound", "the Mac's %s doesn't start: %d", in ? "microphone" : "speaker", (int)e);
    snd_close(s);
    return NULL;
}
snd_t *snd_out(uint32_t rate, uint8_t ch, uint32_t queue_ms, const char *uid) { return start(rate, ch, queue_ms, uid, false); }
snd_t *snd_in(uint32_t rate, const char *uid) { return start(rate, 1, 200, uid, true); }
void snd_gain(snd_t *s, float db) { s->gain = powf(10, db / 20); }

void snd_close(snd_t *s)
{
    if (!s) return;
    pthread_mutex_lock(&s->m);
    s->closing = true;
    pthread_mutex_unlock(&s->m);
    if (s->q) AudioQueueDispose(s->q, true);            /* no callback is running when this returns */
    if (s->in) mac_mics--;
#if TARGET_OS_IPHONE
    ios_session(s->in, false);
#endif
    pthread_mutex_destroy(&s->m);
    pthread_cond_destroy(&s->c);
    free(s->d);
    free(s);
}

static bool nap(snd_t *s, int64_t end)
{
    const int64_t left = end - esp_timer_get_time();
    if (left <= 0) return false;
    const struct timespec t = { left / 1000000, left % 1000000 * 1000 };
    pthread_cond_timedwait_relative_np(&s->c, &s->m, &t);
    return true;
}
size_t snd_write(snd_t *s, const int16_t *p, size_t frames, uint32_t ms)
{
    const int64_t end = esp_timer_get_time() + ms * 1000ll;
    size_t left = frames * s->ch;
    pthread_mutex_lock(&s->m);
    while (left) {
        size_t k = (s->cap - s->n) / s->ch * s->ch;
        if (k > left) k = left;
        put(s, p, k);
        p += k;
        left -= k;
        if (left && !k && !nap(s, end)) break;
    }
    pthread_mutex_unlock(&s->m);
    return frames - left / s->ch;
}
bool snd_read(snd_t *s, int16_t *p, size_t frames, uint32_t ms)
{
    const int64_t end = esp_timer_get_time() + ms * 1000ll;
    pthread_mutex_lock(&s->m);
    while (s->n < frames && nap(s, end)) {}
    const bool ok = s->n >= frames;
    if (ok) take(s, p, frames);
    pthread_mutex_unlock(&s->m);
    return ok;
}
void snd_drained(snd_t *s, size_t frames, uint32_t ms)
{
    const int64_t end = esp_timer_get_time() + ms * 1000ll;
    pthread_mutex_lock(&s->m);
    while (s->n > frames * s->ch && nap(s, end)) {}
    pthread_mutex_unlock(&s->m);
}

/* More room, filled up with silence: only for songs, as the keys' sounds would come late. */
static void store(snd_t *s, size_t frames)
{
    const size_t want = frames * s->ch, cap = want + s->cap;
    pthread_mutex_lock(&s->m);
    int16_t *d = s->cap < want ? calloc(cap, 2) : NULL;
    if (d) {
        const size_t n = s->n, quiet = n < want ? want - n : 0;
        take(s, d + quiet, n);
        free(s->d);
        s->d = d;
        s->cap = cap;
        s->first = 0;
        s->n = quiet + n;
    }
    pthread_mutex_unlock(&s->m);
}

/* ---- the board's codec ----
 * On the board, reading the microphones sets the pace of the speaker, so the deck reads them all the time. Here the Mac's
 * microphone is opened only once the deck has set its level, which it does before it wants to hear anything. */
struct chip_codec { snd_t *out, *in; uint32_t picked, in_picked; esp_codec_dev_sample_info_t f; float gain; bool open, automatic, wants_in; int64_t in_tried; uint32_t in_may; };
esp_codec_dev_handle_t board_codec(void);
esp_codec_dev_handle_t board_codec(void) { static struct chip_codec c = { .automatic = true }; return &c; }

int esp_codec_dev_open(esp_codec_dev_handle_t d, esp_codec_dev_sample_info_t *f)
{
    if (d->open) return -1;
    d->f = *f;
    d->open = true;
    return 0;
}
int esp_codec_dev_close(esp_codec_dev_handle_t d)
{
    snd_close(d->out);
    snd_close(d->in);
    d->out = d->in = NULL;
    d->open = d->wants_in = false;
    return 0;
}
static float s_vol = 90;
int esp_codec_dev_set_out_vol(esp_codec_dev_handle_t d, int v)
{
    s_vol = (float)v;
    if (d->out) snd_gain(d->out, v ? -50 + s_vol / 2 : -120);
    return 0;
}
/* What waits here, except the next SND_STAY_MS: how many frames; the first of them go to old (stereo). Whoever writes to it waits meanwhile */
size_t mac_out_back(int16_t *old, size_t want, size_t *got);
size_t mac_out_back(int16_t *old, size_t want, size_t *got)
{
    esp_codec_dev_handle_t d = board_codec();
    snd_t *s = d->out;
    *got = 0;
    if (!s || s->ch != 2) return 0;
    pthread_mutex_lock(&s->m);
    const size_t stay = d->f.sample_rate / 1000 * SND_STAY_MS * 2, back = s->n > stay ? (s->n - stay) / 2 : 0;
    *got = back < want ? back : want;
    for (size_t i = 0; i < *got * 2; i++) old[i] = s->d[(s->first + stay + i) % s->cap];
    s->n -= back * 2;
    pthread_cond_broadcast(&s->c);
    pthread_mutex_unlock(&s->m);
    return back;
}
int esp_codec_dev_write(esp_codec_dev_handle_t d, void *p, int n)
{
    if (!d->open) return -1;
    if (d->out && d->picked != mac_out_picked) { snd_close(d->out); d->out = NULL; }
    if (!d->out) {
        char uid[128];
        d->picked = mac_out_picked;
        const bool picked = mac_device(false, uid);
        d->out = snd_out(d->f.sample_rate, d->f.channel, SND_QUEUE_MS, picked ? uid : NULL);
        if (!d->out && picked) { mac_device_dead(false); d->out = snd_out(d->f.sample_rate, d->f.channel, SND_QUEUE_MS, NULL); }
        if (!d->out) return -1;
        esp_codec_dev_set_out_vol(d, (int)s_vol);
    }
    const size_t frames = (size_t)n / 2 / d->f.channel;
    const int64_t now = esp_timer_get_time();
    if (!d->out->told) d->out->told = now;
    else if (now - d->out->told > 10000000) {           /* gaps are written down, so that they can be looked for */
        const uint32_t gone = atomic_exchange(&d->out->missing, 0);
        if (gone) chip_log('W', "sound", "%u ms of silence in the last %d s: too late", (unsigned)(gone * 1000ull / d->f.sample_rate), (int)((now - d->out->told) / 1000000));
        d->out->told = now;
    }
    if (snd_write(d->out, p, frames, 1000 + (uint32_t)(frames * 1000 / d->f.sample_rate)) == frames) return 0;
    snd_close(d->out);                                  /* it was unplugged: the next one opens what there is then */
    d->out = NULL;
    return -1;
}
static float mic_db(esp_codec_dev_handle_t d) { return d->automatic ? 0 : d->gain - 18.5f; }      /* what the Mac's own level comes to */
static void open_in(esp_codec_dev_handle_t d)
{
#if TARGET_OS_IPHONE
    /* iOS lets no app open one that wasn't on the screen yet: the deck is ready some 0.7 s before that, or is started while the iPhone is locked.
     * So it waits until iOS says that it is there, instead of being refused */
    if (!(d->in_may = ios_mic_may)) return;
#endif
    char uid[128];
    d->in_picked = mac_in_picked;
    const bool picked = mac_device(true, uid);
    d->in = snd_in(d->f.sample_rate, picked ? uid : NULL);
    if (!d->in && picked) { mac_device_dead(true); d->in = snd_in(d->f.sample_rate, NULL); }
    if (d->in) snd_gain(d->in, mic_db(d));
}
int esp_codec_dev_set_in_gain(esp_codec_dev_handle_t d, float db)
{
    d->gain = db;
    d->wants_in = d->open;
    if (d->open && !d->in) open_in(d);
    if (d->in) snd_gain(d->in, mic_db(d));
    return 0;
}
int chip_codec_reg(int reg, int v) { if (reg == 0x2B) board_codec()->automatic = v != 0; return 0; }      /* the ES8389's automatic level; the Mac rides its own */
int esp_codec_dev_read(esp_codec_dev_handle_t d, void *p, int n)
{
    int16_t *o = p;
    const size_t frames = (size_t)n / 2 / d->f.channel;
    if (!d->open) return -1;
    if (d->in && d->in_picked != mac_in_picked) {       /* another microphone was picked while this one is on */
        snd_close(d->in);
        d->in = NULL;
        open_in(d);
    }
    if (d->in) {
        if (!snd_read(d->in, o, frames, 500)) return -1;
        for (size_t i = frames; i--;) for (int c = d->f.channel; c--;) o[i * d->f.channel + (size_t)c] = o[i];
        return 0;
    }
    /* It isn't open yet, or was refused. The ear thought it listened, nothing held the app awake, and iOS put it to sleep */
#if TARGET_OS_IPHONE
    if (d->wants_in && d->in_may != ios_mic_may) open_in(d);
#else
    if (d->wants_in && esp_timer_get_time() - d->in_tried > 10000000) {
        d->in_tried = esp_timer_get_time();
        open_in(d);
    }
#endif
    memset(p, 0, (size_t)n);
    if (d->out) {                                       /* the speaker's clock */
        const size_t keep = d->f.sample_rate / 1000 * SND_KEEP_MS;
        if (keep > frames) store(d->out, keep);
        snd_drained(d->out, keep > frames ? keep : frames, 100);
    }
    else usleep((useconds_t)(frames * 1000000 / d->f.sample_rate));
    return 0;
}
