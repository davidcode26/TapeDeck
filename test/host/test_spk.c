/* The board's own speaker: a player, a controller and a USB microphone all at it, on a pretend codec chip.
 * Made for ThreadSanitizer; it also checks that the music arrives whole and in order. */
#include "fake.h"
#include "audio/spk_out.h"
#include "audio/usb_mic.h"
#include "freertos/stream_buffer.h"
#include <math.h>
#include <time.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); _exit(1); } } while (0)

struct fake_sb { pthread_mutex_t m; size_t n, cap; uint8_t *d; };
StreamBufferHandle_t xStreamBufferCreateWithCaps(size_t n, size_t t, int c) { (void)t; (void)c; StreamBufferHandle_t s = calloc(1, sizeof *s); s->d = malloc(n); s->cap = n; pthread_mutex_init(&s->m, NULL); return s; }
size_t xStreamBufferBytesAvailable(StreamBufferHandle_t s) { pthread_mutex_lock(&s->m); size_t n = s->n; pthread_mutex_unlock(&s->m); return n; }
size_t xStreamBufferSpacesAvailable(StreamBufferHandle_t s) { pthread_mutex_lock(&s->m); size_t n = s->cap - s->n; pthread_mutex_unlock(&s->m); return n; }
size_t xStreamBufferSend(StreamBufferHandle_t s, const void *p, size_t n, TickType_t w) { (void)w; pthread_mutex_lock(&s->m); if (n > s->cap - s->n) n = s->cap - s->n; memcpy(s->d + s->n, p, n); s->n += n; pthread_mutex_unlock(&s->m); return n; }
size_t xStreamBufferReceive(StreamBufferHandle_t s, void *p, size_t n, TickType_t w) { (void)w; pthread_mutex_lock(&s->m); if (n > s->n) n = s->n; memcpy(p, s->d, n); memmove(s->d, s->d + n, s->n -= n); pthread_mutex_unlock(&s->m); return n; }
int xStreamBufferReset(StreamBufferHandle_t s) { pthread_mutex_lock(&s->m); s->n = 0; pthread_mutex_unlock(&s->m); return 1; }

/* codec: ten times faster than life. The music is a count, so what comes out can be checked. */
#include "audio/mic.h"
esp_err_t mic_ear(mic_tap_t t) { (void)t; return 0; }
static _Atomic int s_opened, s_vol = -1; static _Atomic long s_out, s_steps_bad; static _Atomic bool s_check = true, s_restart; static int s_last;
static int x_dev; esp_codec_dev_handle_t board_codec(void) { return &x_dev; }
int esp_codec_dev_open(esp_codec_dev_handle_t d, esp_codec_dev_sample_info_t *f) { (void)d; CHECK(!s_opened && f->channel == 2 && f->sample_rate == 48000); s_opened = 1; s_restart = true; return 0; }
int esp_codec_dev_close(esp_codec_dev_handle_t d) { (void)d; CHECK(s_opened); s_opened = 0; return 0; }
int esp_codec_dev_set_out_vol(esp_codec_dev_handle_t d, int v) { (void)d; CHECK(s_opened && v >= 0 && v <= 100); s_vol = v; return 0; }
int esp_codec_dev_set_in_gain(esp_codec_dev_handle_t d, float g) { (void)d; (void)g; CHECK(s_opened); return 0; }
int esp_codec_dev_read(esp_codec_dev_handle_t d, void *p, int n) { (void)d; CHECK(s_opened && n == 1920); usleep(1000); memset(p, 0, (size_t)n); return 0; }
int esp_codec_dev_write(esp_codec_dev_handle_t d, void *p, int n)
{
    (void)d; CHECK(s_opened && n == 1920);
    const int16_t *s = p;
    if (s_restart) { s_restart = false; s_last = 0; }
    for (int i = 0; i < 480; i++) {
        CHECK(s[2 * i] == s[2 * i + 1]);
        if (!s_check || !s[2 * i]) continue;                 /* 0: nothing was queued */
        if (s_last && s[2 * i] != s_last % 20000 + 1) s_steps_bad++;
        s_last = s[2 * i];
    }
    s_out++;
    return 0;
}

/* USB microphone */
static _Atomic bool s_plugged = true; static _Atomic int s_usb;
bool usb_mic_ready(void) { return s_plugged; }
static wav_fmt_t s_big = { 44100, 2, 24, false };
esp_err_t usb_mic_start_raw(uint32_t r, wav_fmt_t *f) { CHECK(r == 48000 && !s_usb); s_usb = 1; *f = s_big; return 0; }
void usb_mic_stop(void) { CHECK(s_usb); s_usb = 0; }
esp_err_t usb_mic_read_raw(void *p) { if (!s_plugged) { usleep(3000); return -1; } CHECK(s_usb); usleep(1000); memset(p, 0x11, 441 * 6); return 0; }

static _Atomic bool s_go = true;
static int16_t s_old[480], s_new[2880 * 2];
static _Atomic int s_swaps;
static int s_v;
static void cross(size_t got) { int v = got ? s_old[0] : s_v; for (int i = 0; i < 2880; i++) { if (i || !got) v = v % 20000 + 1; s_new[2 * i] = s_new[2 * i + 1] = (int16_t)v; } s_v = v; }
static void *player(void *a)
{
    (void)a; int v = 0; int16_t b[960];
    while (s_go) {
        if (!spk_out_running() && !spk_out_start()) { usleep(500); v = 0; continue; }
        for (int i = 0; i < 480; i++) { v = v % 20000 + 1; b[2 * i] = b[2 * i + 1] = (int16_t)v; }
        if (!spk_out_write(b, 480)) v = 0;
        if (rand() % 20 == 0 && (s_v = v, spk_out_swap(s_old, 240, cross, s_new, 2880) >= 0)) { v = s_v; s_swaps++; }     /* it goes on from where it was taken back */
        if (rand() % 400 == 0) { spk_out_stop(); v = 0; }
    }
    spk_out_stop();
    return NULL;
}

#define SOON(x) do { for (int i_ = 0; i_ < 5000 && !(x); i_++) usleep(1000); CHECK(x); } while (0)     /* the Mac may be busy */

int main(void)
{
    spk_out_stop(); spk_out_select(false); CHECK(!spk_out_start() && !spk_out_running());
    pthread_t t; pthread_create(&t, NULL, player, NULL);
    spk_out_select(true);
    usleep(800000); CHECK(s_out > 200 && s_steps_bad == 0);
    s_check = false;                                         /* with a voice on top it isn't a count any more */
    for (int i = 0; i < 300; i++) {
        switch (rand() % 6) {
        case 0: spk_out_select(false); CHECK(!s_opened && !s_usb); spk_out_select(true); break;
        case 1: spk_out_sing(SING_USB, (uint8_t)(rand() % 101), rand() & 1); break;
        case 2: spk_out_sing(SING_BOARD, 50, rand() & 1); break;
        case 3: spk_out_sing(SING_OFF, 0, false); break;
        case 4: spk_out_volume((uint8_t)rand()); break;
        case 5: s_plugged = !s_plugged; break;
        }
        usleep((useconds_t)(rand() % 12000));
    }
    s_plugged = true; spk_out_sing(SING_OFF, 0, false); usleep(200000); spk_out_sing(SING_USB, 50, true); SOON(spk_out_singing() && s_usb);
    s_plugged = false; SOON(!spk_out_singing() && spk_out_running() && !s_usb);      /* the music goes on */
    spk_out_select(false); CHECK(!s_opened && !spk_out_write((int16_t[2]){ 0 }, 1));
    /* a microphone with frames bigger than there is room for isn't sung into */
    s_big = (wav_fmt_t){ 192000, 32, 32, false }; s_plugged = true; spk_out_select(true); spk_out_sing(SING_USB, 50, false); usleep(300000); CHECK(!spk_out_singing()); spk_out_select(false);
    s_go = false; pthread_join(t, NULL);
    CHECK(s_swaps > 5); printf("test_spk OK: %ld blocks, %d times taken back\n", (long)s_out, (int)s_swaps);
    return 0;
}
