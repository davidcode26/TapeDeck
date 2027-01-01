/* sound.c with an output that fetches as a phone does over Bluetooth, 170 ms at once, and the phone's own speaker, a few ms: between the first
 * sound and the last there must be no gap. The player and the speaker's task are as in src/play/player.c and src/audio/spk_out.c, only simpler. */
#include <pthread.h>
#include <time.h>
#ifdef __APPLE__                                        /* its conditions know only the other clock */
#undef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC CLOCK_REALTIME
#define pthread_condattr_setclock(a, c) ((void)(a))
#endif
#include SOUND_C

#define RATE 48000
#define STEP 480                                        /* frames, 10 ms */
#define LEAD 400000
#define ROOM 50                                         /* steps in the queue: SPK_QUEUE_MS */
static int s_piece, s_gaps, s_zero, s_bad;
static _Atomic bool s_runs;
static bool s_heard;
static _Atomic int s_queued;
static AAudioStream_dataCallback s_cb;
static pthread_t s_bt, s_mix;
struct AAudioStreamStruct { int x; };
struct AAudioStreamBuilderStruct { int x; };
static struct AAudioStreamStruct s_stream;
static struct AAudioStreamBuilderStruct s_builder;

int64_t esp_timer_get_time(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
void chip_log(char l, const char *tag, const char *f, ...) { (void)l; (void)tag; (void)f; }
static void until(int64_t at) { const int64_t d = at - esp_timer_get_time(); if (d > 0) usleep((useconds_t)d); }
static void piece(void)
{
    static int16_t b[RATE * 2];
    s_cb(&s_stream, NULL, b, s_piece);
    for (int i = 0; i < s_piece; i++) {
        if (b[2 * i]) { if (s_heard && s_zero) { s_gaps++; s_bad += s_zero; } s_heard = true; s_zero = 0; }
        else if (s_heard) s_zero++;
    }
}
static void *bt(void *a)
{
    piece();                                            /* two pieces lie with Android */
    const int64_t t0 = esp_timer_get_time();
    for (int64_t n = 0; s_runs; n++) { until(t0 + n * s_piece * 1000000ll / RATE); if (s_runs) piece(); }
    return a;
}
aaudio_result_t AAudio_createStreamBuilder(AAudioStreamBuilder **b) { *b = &s_builder; return AAUDIO_OK; }
void AAudioStreamBuilder_setFormat(AAudioStreamBuilder *b, aaudio_format_t f) { (void)b; (void)f; }
void AAudioStreamBuilder_setSampleRate(AAudioStreamBuilder *b, int32_t r) { (void)b; (void)r; }
void AAudioStreamBuilder_setChannelCount(AAudioStreamBuilder *b, int32_t n) { (void)b; (void)n; }
void AAudioStreamBuilder_setUsage(AAudioStreamBuilder *b, aaudio_usage_t u) { (void)b; (void)u; }
void AAudioStreamBuilder_setContentType(AAudioStreamBuilder *b, aaudio_content_type_t t) { (void)b; (void)t; }
void AAudioStreamBuilder_setDataCallback(AAudioStreamBuilder *b, AAudioStream_dataCallback f, void *a) { (void)b; (void)a; s_cb = f; }
void AAudioStreamBuilder_setErrorCallback(AAudioStreamBuilder *b, AAudioStream_errorCallback f, void *a) { (void)b; (void)f; (void)a; }
aaudio_result_t AAudioStreamBuilder_openStream(AAudioStreamBuilder *b, AAudioStream **st) { (void)b; *st = &s_stream; return AAUDIO_OK; }
aaudio_result_t AAudioStreamBuilder_delete(AAudioStreamBuilder *b) { (void)b; return AAUDIO_OK; }
aaudio_result_t AAudioStream_requestStart(AAudioStream *s) { (void)s; s_runs = true; pthread_create(&s_bt, NULL, bt, NULL); return AAUDIO_OK; }
aaudio_result_t AAudioStream_requestStop(AAudioStream *s) { (void)s; s_runs = false; pthread_join(s_bt, NULL); return AAUDIO_OK; }
aaudio_result_t AAudioStream_close(AAudioStream *s) { (void)s; return AAUDIO_OK; }
int32_t AAudioStream_getFramesPerBurst(AAudioStream *s) { (void)s; return s_piece; }
int32_t AAudioStream_getBufferSizeInFrames(AAudioStream *s) { (void)s; return 2 * s_piece; }
int64_t AAudioStream_getFramesWritten(AAudioStream *s) { (void)s; return 0; }
aaudio_result_t AAudioStream_getTimestamp(AAudioStream *s, clockid_t c, int64_t *f, int64_t *n) { (void)s; (void)c; (void)f; (void)n; return -1; }
const char *AAudio_convertResultToText(aaudio_result_t e) { (void)e; return "?"; }

static _Atomic bool s_goes;
static void *mix(void *a)                               /* the speaker's task */
{
    static int16_t in[STEP * 2], out[STEP * 2];
    bool hold = true;
    while (s_goes) {
        esp_codec_dev_read(&s_dev, in, sizeof in);
        if (hold && s_queued >= 4) hold = false;
        const bool got = !hold && s_queued > 0;
        for (int i = 0; i < STEP * 2; i++) out[i] = got ? 1000 : 0;
        if (got) s_queued--;
        esp_codec_dev_write(&s_dev, out, sizeof out);
    }
    return a;
}
static bool plays(int piece_ms, int s)
{
    s_piece = piece_ms * RATE / 1000;
    s_gaps = s_bad = s_zero = s_queued = 0;
    s_heard = false;
    esp_codec_dev_sample_info_t f = { .sample_rate = RATE, .channel = 2, .bits_per_sample = 16 };
    esp_codec_dev_open(&s_dev, &f);
    s_goes = true;
    pthread_create(&s_mix, NULL, mix, NULL);
    usleep(300000);
    const int64_t t0 = esp_timer_get_time();
    for (int64_t sent = 0; sent < s * 1000000ll;) {
        const int64_t ahead = sent - (esp_timer_get_time() - t0);
        if (ahead > LEAD) { usleep((useconds_t)(ahead - LEAD) + 1000); continue; }
        if (s_queued >= ROOM) { usleep(5000); continue; }
        s_queued++;
        sent += 10000;
    }
    s_goes = false;
    pthread_join(s_mix, NULL);
    esp_codec_dev_close(&s_dev);
    printf("sound: fetched %d ms at once for %d s: %d gaps, %d ms in all\n", piece_ms, s, s_gaps, s_bad * 1000 / RATE);
    return !s_gaps && s_heard;
}
int main(void)
{
    bool ok = true;
    const int of[] = { 170, 20, 4, 100, 250 };
    for (int i = 0; i < 5; i++) ok &= plays(of[i], 5);
    puts(ok ? "sound: OK" : "sound: FAIL");
    return !ok;
}
