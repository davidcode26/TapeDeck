/* Microphones to .opus files: the real recorder.c and mic.c on fake hardware (fake/fake.h). The
 * fake microphone counts blocks, so a lost, repeated or reordered block shows up in the file. */
#include "fake.h"
#include "audio/mic.h"
#include "rec/recorder.h"
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ring buffer: a list with a byte limit */
struct item { struct item *next; size_t n; bool ready; _Alignas(8) uint8_t d[]; };
struct fake_rb { pthread_mutex_t m; struct item *head, **tail; size_t used, cap; };
RingbufHandle_t xRingbufferCreateWithCaps(size_t n, int type, int caps)
{ (void)type; (void)caps; RingbufHandle_t r = calloc(1, sizeof *r); pthread_mutex_init(&r->m, NULL); r->tail = &r->head; r->cap = n; return r; }
int xRingbufferSendAcquire(RingbufHandle_t r, void **p, size_t n, TickType_t w)
{
    (void)w;
    pthread_mutex_lock(&r->m);
    int ok = r->used + n <= r->cap;
    if (ok) { struct item *i = calloc(1, sizeof *i + n); i->n = n; r->used += n; *r->tail = i; r->tail = &i->next; *p = i->d; }
    pthread_mutex_unlock(&r->m);
    return ok;
}
int xRingbufferSendComplete(RingbufHandle_t r, void *p)
{ pthread_mutex_lock(&r->m); ((struct item *)((uint8_t *)p - offsetof(struct item, d)))->ready = true; pthread_mutex_unlock(&r->m); return 1; }
void *xRingbufferReceive(RingbufHandle_t r, size_t *n, TickType_t w)
{
    for (unsigned t = 0; ; t++) {
        pthread_mutex_lock(&r->m);
        struct item *i = r->head;
        if (i && i->ready) { r->head = i->next; if (!r->head) r->tail = &r->head; pthread_mutex_unlock(&r->m); *n = i->n; return i->d; }
        pthread_mutex_unlock(&r->m);
        if (t >= w) return NULL;
        usleep(1000);
    }
}
void vRingbufferReturnItem(RingbufHandle_t r, void *p)
{ struct item *i = (struct item *)((uint8_t *)p - offsetof(struct item, d)); pthread_mutex_lock(&r->m); r->used -= i->n; pthread_mutex_unlock(&r->m); free(i); }
size_t xRingbufferGetCurFreeSize(RingbufHandle_t r) { return r->cap - r->used; }

/* codecs */
esp_audio_err_t esp_aac_dec_open(void *c, uint32_t n, void **h) { (void)c; (void)n; (void)h; CHECK(!"decoder used"); return -1; }
esp_audio_err_t esp_aac_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f) { (void)h; (void)i; (void)o; (void)f; return -1; }
esp_audio_err_t esp_aac_dec_close(void *h) { (void)h; return 0; }
static int s_enc_open;
esp_audio_err_t esp_opus_enc_open(void *c, uint32_t n, void **h)
{ esp_opus_enc_config_t *e = c; (void)n; CHECK(e->sample_rate == 48000 && e->channel == 2 && e->bitrate == 160000); s_enc_open++; *h = malloc(1); return 0; }
esp_audio_err_t esp_opus_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o)
{ (void)h; CHECK(i->len == 960 * 4); o->buffer[0] = 0xfc; memcpy(o->buffer + 1, i->buffer, 4); o->encoded_bytes = 5; return 0; }
esp_audio_err_t esp_opus_enc_get_info(void *h, esp_audio_enc_info_t *i) { (void)h; (void)i; return -1; }
esp_audio_err_t esp_opus_enc_get_frame_size(void *h, int *in, int *out) { (void)h; *in = 3840; *out = 1500; return 0; }
void esp_opus_enc_close(void *h) { s_enc_open--; free(h); }

/* the codec chip: 100x faster than life; block n carries n on the left, -n on the right */
static int s_reg[256], s_opened, s_held; static float s_gain; static volatile int s_block; static volatile bool s_go = true, s_loud, s_dead;
int esp_codec_dev_open(esp_codec_dev_handle_t d, esp_codec_dev_sample_info_t *fs) { (void)d; CHECK(s_held); CHECK(fs->sample_rate == 48000 && fs->channel == 2 && fs->bits_per_sample == 16); s_opened++; return 0; }
int esp_codec_dev_close(esp_codec_dev_handle_t d) { (void)d; s_opened--; return 0; }
int esp_codec_dev_read(esp_codec_dev_handle_t d, void *p, int n)
{
    (void)d; CHECK(n == 3840);
    if (s_dead) return -1;
    while (!s_go) usleep(100);
    usleep(200);
    int16_t *s = p; int b = ++s_block;
    for (int i = 0; i < 960; i++) { s[2 * i] = (int16_t)b; s[2 * i + 1] = (int16_t)-b; }
    if (s_loud) s[100] = 32767;
    return 0;
}
int esp_codec_dev_write_reg(esp_codec_dev_handle_t d, int r, int v) { (void)d; CHECK(v >= 0 && v < 256); s_reg[r] = v; return 0; }
int esp_codec_dev_set_in_gain(esp_codec_dev_handle_t d, float db) { (void)d; s_gain = db; return 0; }
esp_codec_dev_handle_t board_codec(void) { static int x; return &x; }
static int s_amp_off; void board_amp_off(void) { s_amp_off++; }
bool deck_sounds_hold(bool h) { s_held = h; return true; }
static volatile unsigned s_vu; void vu_feed(const int16_t *p, size_t n, uint8_t ch, uint32_t r, uint32_t in) { (void)p; (void)n; (void)ch; (void)r; (void)in; s_vu++; }
void vu_feed_aac(const uint8_t *a, size_t l, uint32_t r, uint8_t c, uint32_t i) { (void)a; (void)l; (void)r; (void)c; (void)i; }
void vu_reset(void) {}

/* the app */
static deck_settings_t s_set = { .rec_mode = REC_MODE_LOSSLESS, .opus_bitrate_kbps = 160, .auto_split_tracks = true, .min_track_seconds = 20 };
deck_settings_t *app_settings(void) { return &s_set; }
static td_saved_track_t s_saved[8]; static volatile int s_nsaved, s_ndisc, s_nerr, s_lasterr = -1;
esp_err_t td_post(td_event_id_t id, const void *d, size_t n)
{
    (void)n;
    if (id == TD_EVT_REC_TRACK_SAVED) { s_saved[s_nsaved] = *(const td_saved_track_t *)d; s_nsaved++; }
    if (id == TD_EVT_REC_DISCARDED) s_ndisc++;
    if (id == TD_EVT_REC_ERROR) { s_nerr++; s_lasterr = *(const td_rec_error_t *)d; }
    return 0;
}

static void blocks(int n) { int to = s_block + n; s_go = true; while (s_block < to) usleep(50); s_go = false; usleep(3000); }

int main(void)
{
    s_go = false;
    CHECK(recorder_init() == 0);

    /* ready to record: meters move, nothing is written, the level can be set either way */
    mic_set_level(true, 0);
    CHECK(mic_start() == 0 && s_opened == 1 && s_amp_off == 1);
    CHECK(s_reg[0x2b] == 0xF7 && (s_reg[0x2c] & 31) == 15 && (s_reg[0x2d] & 31) == 24 && s_gain == 18.5f);
    mic_set_level(false, 99); CHECK(s_reg[0x2b] == 0 && s_gain == 36.5f);
    mic_set_level(false, -1); CHECK(s_gain == 3.5f);
    s_loud = true; blocks(5); s_loud = false;
    CHECK(s_vu >= 5 && mic_clipped() && !mic_clipped() && s_nsaved == 0);

    /* record 3 s, pause (dropped), 1 s more, cut, 2 s, stop. A phone's last song must not leak in. */
    td_track_meta_t phone = { .title = "Phone Song", .artist = "Phone Artist" };
    recorder_push_meta(&phone);
    recorder_note_position(60000);
    recorder_new_tape();
    CHECK(recorder_start(REC_MODE_LOSSLESS, true) == 0);
    blocks(150);
    recorder_pause(true); blocks(40); recorder_pause(false);
    blocks(50);
    usleep(1100000);                                   /* clips are named to the second */
    recorder_split_now();
    blocks(100);
    uint32_t total = recorder_elapsed_ms();
    recorder_stop();
    CHECK(s_nsaved == 2 && s_ndisc == 0 && s_nerr == 0 && s_enc_open == 0);
    CHECK(total >= 5900 && total <= 6100);
    CHECK(s_saved[0].duration_ms >= 3960 && s_saved[0].duration_ms <= 4040 && s_saved[1].duration_ms >= 1960 && s_saved[1].duration_ms <= 2040);
    CHECK(!s_saved[0].partial && !strcmp(s_saved[0].artist, "Microphones") && strcmp(s_saved[0].title, s_saved[1].title));
    CHECK(strlen(s_saved[0].title) == 19 && strstr(s_saved[0].path, "/Microphones/Tape 01/") && strstr(s_saved[0].path, ".opus"));

    /* a slip of the finger is dropped, 1.5 s is not (the 20 s rule is for songs) */
    CHECK(recorder_start(REC_MODE_OPUS, true) == 0); blocks(20); recorder_stop();
    CHECK(s_ndisc == 1 && s_nsaved == 2);
    CHECK(recorder_start(REC_MODE_OPUS, true) == 0); blocks(75); recorder_stop();
    CHECK(s_nsaved == 3);

    /* microphones that stop answering are reported once */
    s_dead = true; s_go = true; usleep(1300000);
    CHECK(s_nerr == 1 && s_lasterr == TD_REC_ERR_MIC);
    mic_stop();
    CHECK(s_opened == 0 && !s_held);
    for (int i = 0; i < s_nsaved; i++) printf("%s\n", s_saved[i].path);
    fprintf(stderr, "test_mic OK\n");
    return 0;
}
