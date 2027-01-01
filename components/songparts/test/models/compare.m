/* Does the model say the same with Core ML as with songparts/net.h? Each song is read, its stretches go through both, and both records are compared: where
 * its parts are, which letters they have, and how alike their sounds are. The songs come in by their paths, a line each. run.sh beside it runs several */
#import <AudioToolbox/AudioToolbox.h>
#import <Foundation/Foundation.h>
#include <sys/stat.h>
#include "songparts/coreml.h"
#include "songparts/net.h"
#include "songparts/songparts.h"

#define DIM 512
static const songparts_model_t *s_apple, *s_net;
static float s_like[4000];
static int s_n;
static double s_ms[2];

static double now(void) { return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e6; }
static bool both(void *arg, const float *in, float *out)
{
    (void)arg;
    float v[DIM];
    const double a = now();
    if (!s_apple->hear(s_apple->arg, in, out)) return false;
    const double b = now();
    if (!s_net->hear(s_net->arg, in, v)) return false;
    s_ms[0] += b - a;
    s_ms[1] += now() - b;
    double d = 0, n = 0, m = 0;                              /* as in a record: without what all songs have in common */
    for (int i = 0; i < DIM; i++) { const double p = out[i] - s_apple->mean[i], q = v[i] - s_apple->mean[i]; d += p * q; n += p * p; m += q * q; }
    if (s_n < 4000) s_like[s_n++] = (float)(d / sqrt(n * m));
    return true;
}
static songparts_t *read_song(const char *path)
{
    ExtAudioFileRef f;
    if (ExtAudioFileOpenURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(path)], &f)) return NULL;
    AudioStreamBasicDescription d;
    UInt32 size = sizeof d;
    ExtAudioFileGetProperty(f, kExtAudioFileProperty_FileDataFormat, &size, &d);
    const UInt32 ch = d.mChannelsPerFrame > 1 ? 2 : 1;
    const AudioStreamBasicDescription o = { d.mSampleRate, kAudioFormatLinearPCM, kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked, 2 * ch, 1, 2 * ch, ch, 16, 0 };
    ExtAudioFileSetProperty(f, kExtAudioFileProperty_ClientDataFormat, sizeof o, &o);
    songparts_t *s = songparts_create((uint32_t)d.mSampleRate, (int)ch);
    bool ok = s && songparts_spectra(s);
    static int16_t pcm[2 * 8192];
    while (ok) {
        AudioBufferList l = { 1, { { ch, sizeof pcm, pcm } } };
        UInt32 n = 8192;
        if (ExtAudioFileRead(f, &n, &l) || !n) break;
        ok = songparts_feed(s, pcm, n);
    }
    ExtAudioFileDispose(f);
    if (ok) return s;
    songparts_destroy(s);
    return NULL;
}
int main(int argc, char **argv)
{
    char why[200] = "MODEL.mlmodelc MODEL.net EAR.bin < SONGS", path[2000];
    if (argc != 4 || !(s_apple = songparts_coreml_open(argv[1], argv[3], 1, why, sizeof why)) || !(s_net = songparts_net_open(argv[2], argv[3], 1, why, sizeof why))) { puts(why); return 1; }
    songparts_model_t m = *s_apple;
    m.hear = both;
    while (fgets(path, sizeof path, stdin)) @autoreleasepool {
        path[strcspn(path, "\n")] = 0;
        struct stat st;
        if (stat(path, &st) || (st.st_flags & SF_DATALESS)) continue;        /* only in the cloud: not fetched for this */
        songparts_t *s = read_song(path);
        if (!s) { puts("unreadable"); continue; }
        s_n = 0;
        size_t na, nb;
        uint8_t *a = songparts_describe(s, &m, &na), *b = songparts_describe(s, s_net, &nb);
        songparts_destroy(s);
        if (!a || !b) { puts("no record"); return 1; }
        const int parts = songparts_record_parts(a), sounds = songparts_record_sounds(a);
        bool same = parts == songparts_record_parts(b) && sounds == songparts_record_sounds(b);
        for (int i = 0; same && i < parts; i++) {
            songparts_part_t p, q;
            same = songparts_record_part(a, i, &p) == songparts_record_part(b, i, &q) && p.letter == q.letter && p.form == q.form && fabsf(p.from - q.from) < .02f;
        }
        float worst = 1;
        for (int i = 0; same && i < sounds; i++) worst = fminf(worst, songparts_alike(songparts_record_sound(a, i), songparts_record_sound(b, i)));
        printf("song %d %.5f\n", same, same ? worst : 0);
        for (int i = 0; i < s_n; i++) printf("heard %.5f\n", s_like[i]);
        fflush(stdout);
        free(a);
        free(b);
    }
    printf("ms %.0f %.0f\n", s_ms[0], s_ms[1]);
    return 0;
}
