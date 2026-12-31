/* Hearing the recording: the queue between two clocks in virtual time, then the real monitor task between
 * a pretend phone and pretend speakers that run a little faster or slower. */
#include "fake.h"
#include "audio/monitor.h"
#include "audio/spk_out.h"
#include "audio/usb_spk.h"
#include "audio/vu.h"
#include "fake_ring.h"
#include "soundkit/drift.h"
#include <math.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static void test_drift(void)
{
    drift_t *d = drift_new();
    for (int k = 0; k < 4; k++) {
        const double off = (double[]){ 1, 1.0005, 0.9995, 1.002 }[k];      /* the source against the speaker */
        const uint32_t aim = k & 1 ? 1920 : 9600, block = k & 1 ? 960 : 1024;
        drift_reset(d, aim);
        double due = 0, ph = 0; int silent = 0, jump = 0; double was = 0, was2 = 0; int16_t in[2048], out[960];
        for (int t = 0; t < 12000; t++) {                    /* two minutes, 10 ms at a time */
            for (due += 480 * off; due >= block; due -= block) {
                for (uint32_t i = 0; i < block; i++, ph += 2 * M_PI * 440 / 48000) { in[2 * i] = (int16_t)lrint(16000 * sin(ph)); in[2 * i + 1] = (int16_t)-in[2 * i]; }
                drift_push(d, in, block);
            }
            if (!drift_take(d, out, 480)) { silent++; CHECK(!out[0] && !out[959]); was = was2 = 0; continue; }
            for (int i = 0; i < 480; i++) {
                CHECK(abs(out[2 * i] + out[2 * i + 1]) <= 1);           /* the sides stay sides */
                double x = out[2 * i];
                if (was || was2) if (fabs(x - 2 * was + was2) > 16000 * .0034 + 3) jump++;       /* a sine bends no more than this */
                was2 = was; was = x;
            }
        }
        CHECK(silent * 480 <= (int)aim + 2 * 1024 && jump <= 2);          /* only before the first sound */
    }
    /* a stall is caught up with; too much is not kept */
    drift_reset(d, 1920);
    int16_t z[960] = { 0 }; for (int i = 0; i < 60; i++) drift_push(d, z, 480);
    CHECK(drift_take(d, z, 480)); int left = 0; while (drift_take(d, z, 480)) left++;
    CHECK(left <= 4);
    for (int i = 0; i < 200; i++) drift_push(d, z, 480);
    drift_free(d);
}

/* ---- pretend speakers ---- */
static _Atomic bool s_usb_on, s_usb_sel, s_brd_on, s_brd_sel, s_plugged = true;
static _Atomic long s_heard, s_loud, s_starts;
static int s_ch = 2; static uint32_t s_rate = 48000; static double s_speed = 1;
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + t.tv_nsec / 1e9; }
static double s_t0, s_sent;
static uint32_t queued(void) { double q = s_sent - (now_s() - s_t0) * s_speed; if (q < 0) { s_sent -= q; q = 0; } return (uint32_t)(q * 1e6); }
static void take(const int16_t *p, size_t n, int ch, uint32_t rate)
{
    for (size_t i = 0; i < n; i++, p += ch) {
        s_heard++;
        if (abs(p[0]) > 3000) s_loud++;
        for (int c = 2; c < ch; c++) CHECK(!p[c]);                       /* stereo stays in front */
    }
    s_sent += (double)n / rate;
}
bool usb_spk_ready(void) { return s_plugged; }
void usb_spk_select(bool on) { s_usb_sel = on; if (!on) s_usb_on = false; }
bool usb_spk_start(void) { CHECK(s_usb_sel); if (!s_plugged) return false; if (!s_usb_on) { s_starts++; s_t0 = now_s(); s_sent = 0; } s_usb_on = true; return true; }
bool usb_spk_running(void) { return s_usb_on; }
uint32_t usb_spk_rate(void) { return s_rate; }
void usb_spk_map(cm_map_t *m) { cm_default(m, (uint8_t)s_ch); }
uint32_t usb_spk_queued_us(void) { return s_usb_on ? queued() : 0; }
bool usb_spk_write(const int16_t *p, size_t n) { if (!s_usb_on) return false; take(p, n, s_ch, s_rate); return true; }
void spk_out_select(bool on) { s_brd_sel = on; if (!on) s_brd_on = false; }
bool spk_out_start(void) { CHECK(s_brd_sel); if (!s_brd_on) { s_t0 = now_s(); s_sent = 0; } s_brd_on = true; return true; }
bool spk_out_write(const int16_t *p, size_t n) { while (s_brd_on && queued() > 100000) usleep(1000); if (!s_brd_on) return false; take(p, n, 2, 48000); return true; }

/* pretend AAC: a packet is where its square wave is, and in the length of a real one */
static _Atomic long s_decoded;
void vu_feed_aac(const uint8_t *au, size_t len, uint32_t rate, uint8_t ch, uint32_t in, void (*to)(const int16_t *, size_t, uint8_t, uint32_t))
{
    static int16_t b[1024 * 2]; double ph;
    CHECK(len == 700 && rate == 44100 && ch == 2 && !in && to);
    memcpy(&ph, au, sizeof ph);
    for (int i = 0; i < 1024; i++, ph += 2 * M_PI * 440 / rate) b[2 * i] = b[2 * i + 1] = (int16_t)(16000 * (sin(ph) > 0 ? 1 : -1));
    s_decoded++;
    to(b, 1024, 2, rate);
}

/* pretend SBC: frames of 128, each with where its square wave is and its own length; the decoder has its own memory, from open to close */
static _Atomic long s_sbc_decoded, s_vu; static _Atomic int s_sbc_open;
void vu_feed(const int16_t *p, size_t n, uint8_t ch, uint32_t rate, uint32_t in) { CHECK(p && n == 128 && ch == 2 && rate == 44100 && !in); s_vu++; }
esp_audio_err_t esp_aac_dec_open(void *c, uint32_t n, void **h) { CHECK(((esp_sbc_dec_cfg_t *)c)->sbc_mode == ESP_SBC_MODE_STD && ((esp_sbc_dec_cfg_t *)c)->ch_num == 2 && n == sizeof(esp_sbc_dec_cfg_t)); s_sbc_open++; *h = malloc(1); return 0; }
esp_audio_err_t esp_aac_dec_close(void *h) { s_sbc_open--; free(h); return 0; }
esp_audio_err_t esp_aac_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f)
{
    double ph; int16_t *b = (int16_t *)o->buffer;
    *(volatile char *)h = 1;
    CHECK(i->len % 119 == 0 && o->len >= 512);
    if (i->buffer[118]) return -1;                                      /* damaged */
    memcpy(&ph, i->buffer, sizeof ph);
    for (int k = 0; k < 128; k++, ph += 2 * M_PI * 440 / 44100) b[2 * k] = b[2 * k + 1] = (int16_t)(16000 * (sin(ph) > 0 ? 1 : -1));
    *f = (esp_audio_dec_info_t){ 44100, 2, 16 }; o->decoded_size = 512; i->consumed = 119; s_sbc_decoded++;
    return 0;
}

/* ---- a pretend phone, or microphone ---- */
static _Atomic bool s_feed = true; static _Atomic int s_kind;
static void *source(void *a)
{
    (void)a;
    static int16_t b[1024 * 2]; static uint8_t raw[960 * 3 * 3]; double t = now_s(), ph = 0;
    while (s_feed) {
        if (s_kind == 3) {                                              /* SBC, five packets of eight frames at once */
            static uint8_t sb[8 * 119];
            for (int k = 0; k < 5; k++) { for (int f = 0; f < 8; f++, ph += 128 * 2 * M_PI * 440 / 44100) memcpy(sb + f * 119, &ph, sizeof ph); monitor_feed_phone(true, sb, sizeof sb, 2, 44100); }
            t += 5 * 1024 / 44100.0;
            double w = t - now_s(); if (w > 0) usleep((unsigned)(w * 1e6)); else if (w < -1) t = now_s();
            continue;
        }
        if (s_kind == 2) {                                              /* AAC, five packets at once as a phone may */
            static uint8_t au[700];
            for (int k = 0; k < 5; k++, ph += 1024 * 2 * M_PI * 440 / 44100) { memcpy(au, &ph, sizeof ph); monitor_feed_phone(false, au, sizeof au, 2, 44100); }
            t += 5 * 1024 / 44100.0;
            double w = t - now_s(); if (w > 0) usleep((unsigned)(w * 1e6)); else if (w < -1) t = now_s();
            continue;
        }
        const int kind = s_kind; const uint32_t rate = kind == 1 ? 96000 : 44100; const int n = kind == 1 ? 960 : 1024;
        for (int i = 0; i < n; i++, ph += 2 * M_PI * 440 / rate) {
            int16_t v = (int16_t)(16000 * (sin(ph) > 0 ? 1 : -1));
            b[2 * i] = b[2 * i + 1] = v;
            if (kind == 1) for (int c = 0; c < 3; c++) { uint8_t *p = raw + 9 * i + 3 * c; p[0] = 0; p[1] = (uint8_t)v; p[2] = (uint8_t)(v >> 8); }
        }
        if (kind == 1) monitor_feed_raw(raw, (size_t)n, &(wav_fmt_t){ .rate = rate, .channels = 3, .bits = 24 }); else monitor_feed(b, (size_t)n, 2, rate);
        t += (double)n / rate;
        double w = t - now_s(); if (w > 0) usleep((unsigned)(w * 1e6)); else if (w < -1) t = now_s();
    }
    return NULL;
}

static void hear(monitor_t to, bool mic, int ms)
{
    monitor_set(to, mic); CHECK(monitor_on() == to);
    usleep(500000); s_heard = s_loud = 0; usleep((unsigned)ms * 1000);
    const long h = s_heard, l = s_loud; const double want = ms / 1000.0 * s_rate * s_speed;
    CHECK(h > want * .85 && h < want * 1.15);
    CHECK(l > h * 9 / 10);                                              /* no holes: a square wave is always loud */
}

int main(void)
{
    test_drift();
    pthread_t t; pthread_create(&t, NULL, source, NULL);
    CHECK(monitor_on() == MON_OFF); monitor_set(MON_OFF, false);
    /* what a pretend speaker is like changes only while nobody plays to it */
#define NEXT(...) do { monitor_set(MON_OFF, false); CHECK(!s_usb_sel && !s_brd_sel); __VA_ARGS__; } while (0)
    hear(MON_USB, false, 700);
    NEXT(s_speed = 1.002; s_ch = 8); hear(MON_USB, false, 700);
    NEXT(s_speed = 1); hear(MON_BOARD, false, 700); CHECK(!s_usb_sel && s_brd_sel);
    NEXT(s_rate = 44100; s_ch = 2; s_kind = 1); hear(MON_USB, true, 700);       /* 3 inputs at 96 kHz */
    NEXT(s_rate = 192000; s_kind = 0); hear(MON_USB, false, 400);
    NEXT(s_rate = 48000); hear(MON_USB, false, 400);
    /* a phone's AAC is decoded here; with no speaker, for the meters; not for a microphone, nor when it is off */
    NEXT(s_kind = 2); hear(MON_USB, false, 700);
    NEXT(); hear(MON_BOARD, false, 700);
    uint8_t au[700] = { 0 };
    NEXT(s_plugged = false); CHECK(!monitor_feed_phone(false, au, sizeof au, 2, 44100) && !monitor_feed_phone(true, au, 119, 2, 44100));
    monitor_set(MON_USB, false); s_decoded = 0; usleep(600000); CHECK(s_decoded > 10);
    s_kind = 3; usleep(200000); s_sbc_decoded = s_vu = 0; usleep(600000); CHECK(s_sbc_decoded > 80 && s_vu > 80);      /* its SBC, too */
    NEXT(s_plugged = true); monitor_set(MON_USB, true); CHECK(!monitor_feed_phone(false, au, sizeof au, 2, 44100) && !monitor_feed_phone(true, au, 119, 2, 44100));
    NEXT(); CHECK(!s_sbc_open);
    hear(MON_BOARD, false, 700); CHECK(s_sbc_open == 1);
    NEXT(); hear(MON_USB, false, 400);
    uint8_t bad[3 * 119] = { 0 }; bad[2 * 119 - 1] = 1; CHECK(monitor_feed_phone(true, bad, sizeof bad, 2, 44100)); hear(MON_USB, false, 400);      /* damaged: that packet's rest is left out */
    s_kind = 2; usleep(300000); hear(MON_USB, false, 400);                                      /* from one to the other */
    NEXT(s_kind = 0); CHECK(!s_sbc_open); hear(MON_USB, false, 400);
    /* pulled out and put back */
    long n = s_starts; s_plugged = false; s_usb_on = false; usleep(100000); s_heard = 0; usleep(50000); CHECK(!s_heard);
    s_plugged = true; usleep(400000); CHECK(s_starts == n + 1 && s_heard);
    for (int i = 0; i < 40; i++) { monitor_set(i % 3 == 0 ? MON_OFF : i % 3 == 1 ? MON_USB : MON_BOARD, i & 1); usleep((unsigned)(i * 700)); }
    monitor_set(MON_OFF, false); CHECK(!s_usb_sel && !s_brd_sel);
    s_feed = false; pthread_join(t, NULL);
    puts("test_monitor OK");
    return 0;
}
