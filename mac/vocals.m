/* play/vocals.h with Apple's AUSoundIsolation, in both apps. */
#import <AudioToolbox/AudioToolbox.h>
#include "play/vocals.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <math.h>

static const char *TAG = "vocals";
#define PIECE 1024                                    /* frames it gets at once, at most */
struct vocals {
    AudioUnit au;
    uint32_t  rate, late, at, held;
    double    time;                                   /* of the unit, in frames */
    float     in[2][PIECE], voice[2][PIECE], gain;
    int16_t  *dry;                                    /* the last `late` frames of the song */
    bool      bad;
    int64_t   spent; uint32_t frames;                 /* of the first 10 s, to say it once */
};

static AudioComponent isolation(void)
{
    const AudioComponentDescription d = { kAudioUnitType_Effect, kAudioUnitSubType_AUSoundIsolation, kAudioUnitManufacturer_Apple, 0, 0 };
    return AudioComponentFindNext(NULL, &d);
}
bool vocals_here(void) { return isolation() != NULL; }

static OSStatus feed(void *ctx, AudioUnitRenderActionFlags *f, const AudioTimeStamp *t, UInt32 bus, UInt32 n, AudioBufferList *to)
{
    vocals_t *v = ctx;
    for (UInt32 c = 0; c < to->mNumberBuffers && c < 2; c++) {
        if (to->mBuffers[c].mData) memcpy(to->mBuffers[c].mData, v->in[c], n * sizeof(float));
        else to->mBuffers[c].mData = v->in[c];
        to->mBuffers[c].mDataByteSize = n * sizeof(float);
    }
    return noErr;
}

static bool isolate(vocals_t *v, uint32_t n)          /* in to voice */
{
    struct { AudioBufferList l; AudioBuffer more; } b = { .l.mNumberBuffers = 2 };
    AudioBuffer *const to = b.l.mBuffers;
    for (int c = 0; c < 2; c++) to[c] = (AudioBuffer){ 1, n * (UInt32)sizeof(float), v->voice[c] };
    AudioUnitRenderActionFlags f = 0;
    const AudioTimeStamp t = { .mSampleTime = v->time, .mFlags = kAudioTimeStampSampleTimeValid };
    v->time += n;
    const OSStatus rc = AudioUnitRender(v->au, &f, &t, 0, n, &b.l);
    if (rc == noErr) {
        for (int c = 0; c < 2; c++) if (to[c].mData != v->voice[c]) memcpy(v->voice[c], to[c].mData, n * sizeof(float));
        return true;
    }
    if (!v->bad) ESP_LOGW(TAG, "the isolation gives nothing: %d", (int)rc);
    v->bad = true;
    memset(v->voice, 0, sizeof v->voice);             /* then all of it is music */
    return false;
}

void vocals_reset(vocals_t *v)
{
    AudioUnitReset(v->au, kAudioUnitScope_Global, 0);
    v->at = v->held = 0;
    v->gain = 1;
}

vocals_t *vocals_open(uint32_t rate)
{
    AudioComponent c = isolation();
    vocals_t *v = c ? calloc(1, sizeof *v) : NULL;
    if (!v) return NULL;
    v->rate = rate;
    const AudioStreamBasicDescription f = { .mSampleRate = rate, .mFormatID = kAudioFormatLinearPCM, .mFormatFlags = kAudioFormatFlagsNativeFloatPacked | kAudioFormatFlagIsNonInterleaved,
                                            .mBytesPerPacket = 4, .mFramesPerPacket = 1, .mBytesPerFrame = 4, .mChannelsPerFrame = 2, .mBitsPerChannel = 32 };
    const UInt32 most = PIECE;
    const AURenderCallbackStruct cb = { feed, v };
    AudioUnitParameterValue what = kAUSoundIsolationSoundType_Voice;
    if (@available(iOS 18.0, macOS 15.0, *)) what = kAUSoundIsolationSoundType_HighQualityVoice;
    Float64 late = 0;
    UInt32 size = sizeof late;
    bool ok = AudioComponentInstanceNew(c, &v->au) == noErr
        && AudioUnitSetProperty(v->au, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof f) == noErr
        && AudioUnitSetProperty(v->au, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &f, sizeof f) == noErr
        && AudioUnitSetProperty(v->au, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &most, sizeof most) == noErr
        && AudioUnitSetProperty(v->au, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb) == noErr
        && AudioUnitSetParameter(v->au, kAUSoundIsolationParam_SoundToIsolate, kAudioUnitScope_Global, 0, what, 0) == noErr
        && AudioUnitSetParameter(v->au, kAUSoundIsolationParam_WetDryMixPercent, kAudioUnitScope_Global, 0, 100, 0) == noErr
        && AudioUnitInitialize(v->au) == noErr
        && AudioUnitGetProperty(v->au, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0, &late, &size) == noErr;
    v->late = (uint32_t)lrint(late * rate);
    ok = ok && v->late && v->late <= rate && (v->dry = calloc(v->late, 2 * sizeof *v->dry));
    for (uint32_t n = 0; ok && n < rate / 2; n += PIECE) ok = isolate(v, PIECE);        /* the first ones are slow */
    if (ok) { vocals_reset(v); return v; }
    ESP_LOGW(TAG, "no voice isolation at %u Hz", (unsigned)rate);
    vocals_close(v);
    return NULL;
}

void vocals_close(vocals_t *v)
{
    if (!v) return;
    if (v->au) { AudioUnitUninitialize(v->au); AudioComponentInstanceDispose(v->au); }
    free(v->dry);
    free(v);
}

uint32_t vocals_late(const vocals_t *v) { return v->late; }

static int16_t s16(float x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : (int16_t)lrintf(x); }

size_t vocals_split(vocals_t *v, const int16_t *pcm, size_t frames, int16_t *music, int16_t *voice)
{
    const float back = 1 / (0.3f * v->rate);
    size_t out = 0;
    const int64_t t0 = esp_timer_get_time();
    const size_t all = frames;
    for (size_t n; frames; pcm += 2 * n, frames -= n) {
        n = frames < PIECE ? frames : PIECE;
        for (size_t i = 0; i < n; i++) for (int c = 0; c < 2; c++) v->in[c][i] = pcm[2 * i + c] / 32768.0f;
        isolate(v, (uint32_t)n);
        for (size_t i = 0; i < n; i++) {
            int16_t *d = v->dry + 2 * v->at;
            const int16_t was[2] = { d[0], d[1] };
            d[0] = pcm[2 * i];
            d[1] = pcm[2 * i + 1];
            if (++v->at == v->late) v->at = 0;
            if (v->held < v->late) { v->held++; continue; }
            const float l = was[0] - 32768 * v->voice[0][i], r = was[1] - 32768 * v->voice[1][i], peak = fmaxf(fabsf(l), fabsf(r));
            if (v->gain < 1 && (v->gain += back) > 1) v->gain = 1;
            if (peak * v->gain > 32767) v->gain = 32767 / peak;
            music[2 * out] = s16(l * v->gain);
            music[2 * out + 1] = s16(r * v->gain);
            voice[2 * out] = s16((float)was[0] - music[2 * out]);
            voice[2 * out + 1] = s16((float)was[1] - music[2 * out + 1]);
            out++;
        }
    }
    if (v->frames < 10 * v->rate) {
        v->spent += esp_timer_get_time() - t0;
        if ((v->frames += (uint32_t)all) >= 10 * v->rate)
            ESP_LOGI(TAG, "at %u Hz %u ms late, and 10 s of sound took %d ms", (unsigned)v->rate, (unsigned)(v->late * 1000ull / v->rate), (int)(v->spent / 1000));
    }
    return out;
}
