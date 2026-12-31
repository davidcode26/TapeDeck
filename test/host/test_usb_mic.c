/* USB microphones: the real descriptor reader, sample conversion and driver against a pretend USB host
 * with pretend microphones: USB Audio 1.0 and 2.0, full and high speed. */
#include "usb/usb_host.h"
#include "freertos/stream_buffer.h"
#include "audio/usb_audio.h"
#include "audio/usb_mic.h"
#include "audio/usb_pcm.h"
#include "dsp/in_strip.h"
#include "app/app_events.h"
#include <math.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- descriptors ---- */
#define L16(x) (uint8_t)(x), (uint8_t)((x) >> 8)
#define L24(x) L16(x), (uint8_t)((x) >> 16)
#define CONFIG(n) 9, 2, L16(n), 2, 1, 0, 0x80, 50
/* a common full-speed 1.0 microphone: mono, 16 bit 44.1/48 kHz, or 24 bit 48 kHz in setting 2; a HID button too */
static const uint8_t k_uac1[] = { CONFIG(9+9+9+12+9 + 9+9+7+14+9+7 + 9+7+11+9+7 + 9+7),
    9, 4, 0, 0, 0, 1, 1, 0, 0,   9, 0x24, 1, L16(0x100), L16(30), 1, 1,
    12, 0x24, 2, 1, L16(0x201), 0, 1, L16(0), 0, 0,   9, 0x24, 3, 2, L16(0x101), 0, 1, 0,
    9, 4, 1, 0, 0, 1, 2, 0, 0,
    9, 4, 1, 1, 1, 1, 2, 0, 0,   7, 0x24, 1, 2, 1, L16(1),   14, 0x24, 2, 1, 1, 2, 16, 2, L24(44100), L24(48000),
    9, 5, 0x81, 5, L16(100), 1, 0, 0,   7, 0x25, 1, 1, 0, L16(0),
    9, 4, 1, 2, 1, 1, 2, 0, 0,   7, 0x24, 1, 2, 1, L16(1),   11, 0x24, 2, 1, 1, 3, 24, 1, L24(48000),
    9, 5, 0x81, 5, L16(150), 1, 0, 0,   7, 0x25, 1, 1, 0, L16(0),
    9, 4, 2, 0, 1, 3, 0, 0, 0,   7, 5, 0x82, 3, L16(8), 10 };
/* a high-speed 2.0 one: CH channels of 24 bit in 32, behind a clock selector (second pin in use) */
#define UAC2(CH, MPS) { CONFIG(9+9+9+8+8+8+17+12 + 9+9+16+6+7+8), \
    9, 4, 0, 0, 0, 1, 1, 0x20, 0,   9, 0x24, 1, L16(0x200), 1, L16(71), 0, \
    8, 0x24, 0x0A, 9, 1, 1, 0, 0,   8, 0x24, 0x0A, 10, 3, 3, 0, 0,   8, 0x24, 0x0B, 11, 2, 9, 10, 0, \
    17, 0x24, 2, 1, L16(0x201), 0, 11, CH, 0, 0, 0, 0, 0, L16(0), 0,   12, 0x24, 3, 2, L16(0x101), 0, 1, 11, L16(0), 0, \
    9, 4, 1, 0, 0, 1, 2, 0x20, 0,   9, 4, 1, 1, 1, 1, 2, 0x20, 0, \
    16, 0x24, 1, 2, 0, 1, 1, 0, 0, 0, CH, 0, 0, 0, 0, 0,   6, 0x24, 2, 1, 4, 24, \
    7, 5, 0x81, 5, L16(MPS), 1,   8, 0x25, 1, 0, 0, 0, L16(0) }
static const uint8_t k_uac2[] = UAC2(2, 72), k_many[] = UAC2(8, 224), k_fast[] = UAC2(8, 416);
/* a tetrahedral microphone: 4 channels, each with a gain of its own (entity 5), 48 kHz only */
static const uint8_t k_quad[] = { CONFIG(9+9+9+8+17+26+12 + 9+9+16+6+7+8),
    9, 4, 0, 0, 0, 1, 1, 0x20, 0,   9, 0x24, 1, L16(0x200), 1, L16(72), 0,   8, 0x24, 0x0A, 10, 3, 3, 0, 0,
    17, 0x24, 2, 1, L16(0x201), 0, 10, 4, 0, 0, 0, 0, 0, L16(0), 0,
    26, 0x24, 6, 5, 1, 0, 0, 0, 0, 12, 0, 0, 0, 12, 0, 0, 0, 12, 0, 0, 0, 12, 0, 0, 0, 0,
    12, 0x24, 3, 2, L16(0x101), 0, 5, 10, L16(0), 0,
    9, 4, 1, 0, 0, 1, 2, 0x20, 0,   9, 4, 1, 1, 1, 1, 2, 0x20, 0,
    16, 0x24, 1, 2, 0, 1, 1, 0, 0, 0, 4, 0, 0, 0, 0, 0,   6, 0x24, 2, 1, 4, 24,
    7, 5, 0x81, 5, L16(112), 1,   8, 0x25, 1, 0, 0, 0, L16(0) };
static const uint8_t k_disk[] = { CONFIG(9 + 9 + 7), 9, 4, 0, 0, 1, 8, 6, 80, 0, 7, 5, 0x81, 2, L16(512), 0 };

static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static size_t ranges(uint8_t *b)            /* 44.1, 48 and 96 kHz */
{
    static const uint32_t r[] = { 44100, 48000, 96000 };
    b[0] = 3; b[1] = 0;
    for (int i = 0; i < 3; i++) { put32(b + 2 + 12 * i, r[i]); put32(b + 6 + 12 * i, r[i]); put32(b + 10 + 12 * i, 0); }
    return 38;
}

static void test_descriptors(void)
{
    ua_alt_t a[8];
    int i = -1; uint32_t rate = 0;
    CHECK(ua_parse(k_uac1, sizeof k_uac1, a, 8) == 2);
    CHECK(a[0].ver == 1 && a[0].iface == 1 && a[0].alt == 1 && a[0].channels == 1 && a[0].bytes == 2 && a[0].nrates == 2 && a[0].mps == 100 && a[0].rate_ctl && a[0].ep == 0x81);
    CHECK(ua_choose(a, 2, false, &i, &rate) == UA_OK && i == 1 && rate == 48000);          /* 24 bit wins */
    CHECK(ua_parse(k_uac1, sizeof k_uac1, a, 1) == 1);

    CHECK(ua_parse(k_uac2, sizeof k_uac2, a, 8) == 1 && a[0].ver == 2 && a[0].clock == 9 && a[0].selector == 11 && a[0].channels == 2 && a[0].bytes == 4 && a[0].bits == 24);
    CHECK(ua_choose(a, 1, true, &i, &rate) == UA_NONE);                                    /* no rates yet */
    CHECK(ua_selector_pin(k_uac2, sizeof k_uac2, 0, 11, 2) == 10 && !ua_selector_pin(k_uac2, sizeof k_uac2, 0, 11, 3) && !ua_selector_pin(k_uac2, sizeof k_uac2, 0, 9, 1));
    uint8_t r[64]; size_t n = ranges(r);
    ua_add_ranges(&a[0], r, n);
    CHECK(a[0].nrates == 3 && ua_choose(a, 1, true, &i, &rate) == UA_OK && rate == 48000);
    a[0].multi = true; CHECK(ua_choose(a, 1, true, &i, &rate) == UA_NONE);
    CHECK(ua_parse(k_many, sizeof k_many, a, 8) == 1);
    ua_add_ranges(&a[0], r, n);
    CHECK(ua_choose(a, 1, true, &i, &rate) == UA_MANY_CHANNELS);
    /* 224 bytes a packet are enough for 48 kHz, 416 for 96 */
    CHECK(ua_choose_raw(a, 1, true, 192000, &i, &rate) == UA_OK && rate == 48000 && ua_choose_raw(a, 1, true, 44100, &i, &rate) == UA_OK && rate == 44100);
    CHECK(ua_choose_raw(a, 1, true, 32000, &i, &rate) == UA_NONE);
    CHECK(ua_parse(k_fast, sizeof k_fast, a, 8) == 1); ua_add_ranges(&a[0], r, n);
    CHECK(ua_choose_raw(a, 1, true, 192000, &i, &rate) == UA_OK && rate == 96000 && ua_choose_raw(a, 1, true, 48000, &i, &rate) == UA_OK && rate == 48000);
    CHECK(ua_parse(k_disk, sizeof k_disk, a, 8) == 0);

    /* a broken or hostile device: cut short everywhere, then random bytes (address sanitizer watches) */
    static const struct { const uint8_t *d; size_t n; } all[] = { { k_uac1, sizeof k_uac1 }, { k_uac2, sizeof k_uac2 }, { k_many, sizeof k_many } };
    srandom(1);
    for (int k = 0; k < 3; k++) {
        for (size_t len = 0; len <= all[k].n; len++) {
            uint8_t *c = malloc(len + 1); memcpy(c, all[k].d, len);
            uint8_t *exact = realloc(c, len ? len : 1);
            int m = ua_parse(exact, len, a, 8); ua_choose(a, m, k > 0, &i, &rate);
            free(exact);
        }
        for (int t = 0; t < 100000; t++) {
            uint8_t *c = malloc(all[k].n); memcpy(c, all[k].d, all[k].n);
            for (int m = 1 + (int)(random() % 6); m; m--) c[(size_t)random() % all[k].n] = (uint8_t)random();
            int m = ua_parse(c, all[k].n, a, 8);
            for (int q = 0; q < m; q++) ua_add_ranges(&a[q], c, all[k].n);
            ua_choose(a, m, random() & 1, &i, &rate);
            ua_selector_pin(c, all[k].n, 0, (uint8_t)random(), (uint8_t)random());
            free(c);
        }
    }
}

/* ---- conversion ---- */
static void pack(uint8_t *p, int bytes, double v)
{
    int64_t s = llrint(v * 2147483647.0);
    uint32_t u = (uint32_t)(int32_t)s >> (32 - 8 * bytes);
    for (int b = 0; b < bytes; b++) p[b] = (uint8_t)(u >> (8 * b));
}

static void test_convert(void)
{
    static const struct { int ch, bytes; uint32_t rate; } f[] = { {1,2,48000},{2,3,48000},{1,3,44100},{2,4,48000},{2,2,16000},{1,2,8000},{1,3,32000} };
    int16_t out[UP_MAX_OUT * 2];
    for (int k = 0; k < 7; k++) {
        up_t *u = up_create((uint8_t)f[k].ch, (uint8_t)f[k].bytes, f[k].rate);
        CHECK(u && up_in_bytes(u) == f[k].rate / 50 * (unsigned)(f[k].ch * f[k].bytes));
        up_set_level(u, false, 2);                                   /* 0 dB: a 1 kHz tone comes through as it is */
        uint8_t *in = malloc(up_in_bytes(u));
        bool clip = false; size_t total = 0, t = 0; double e = 0, c = 0, s = 0, el = 0;
        for (int b = 0; b < 100; b++) {
            for (unsigned i = 0; i < f[k].rate / 50; i++, t++)
                for (int q = 0; q < f[k].ch; q++) pack(in + (i * (unsigned)f[k].ch + (unsigned)q) * (unsigned)f[k].bytes, f[k].bytes, (q ? .25 : .5) * sin(2 * M_PI * 1000 * t / f[k].rate));
            size_t n = up_process(u, in, out, &clip);
            CHECK(n <= UP_MAX_OUT);
            if (b >= 50) for (size_t i = 0; i < n; i++) {
                double x = out[2 * i + 1] / 32768.0, w = 2 * M_PI * 1000 * (double)(total + i) / 48000;
                e += x * x; c += x * cos(w); s += x * sin(w); el += 1;
            }
            total += n;
        }
        CHECK(!clip && total >= 95990 && total <= 96010);            /* 2 s stay 2 s */
        double amp = 2 * hypot(c, s) / el, want = f[k].ch == 2 ? .25 : .5, noise = e / el - amp * amp / 2;
        CHECK(fabs(amp / want - 1) < .02 && 10 * log10(amp * amp / 2 / (noise > 1e-12 ? noise : 1e-12)) > 60);
        up_destroy(u); free(in);
    }
    CHECK(!up_create(3, 2, 48000) && !up_create(1, 1, 48000) && !up_create(1, 2, 96000));

    /* AUTO: a quiet voice comes up slowly to about -12 dB, a sudden shout never clips, silence stays silent */
    up_t *u = up_create(1, 3, 48000);
    uint8_t in[960 * 3]; bool clip = false; int peak = 0; size_t t = 0;
    float quiet_gain = 0;
    for (int b = 0; b < 900; b++) {
        double a = b < 250 ? .02 : b < 260 ? .99 : b < 500 ? .02 : b < 700 ? .0002 : .05;
        for (int i = 0; i < 960; i++, t++) pack(in + 3 * i, 3, a * sin(2 * M_PI * 440 * t / 48000));
        up_process(u, in, out, &clip);
        int p = 0; for (int i = 0; i < 1920; i++) if (abs(out[i]) > p) p = abs(out[i]);
        if (p > peak) peak = p;
        if (b == 249) CHECK(p > 7000 && p < 9500);                   /* -12 dB is 8231 */
        if (b == 10) CHECK(p < 1200);
        if (b == 499) quiet_gain = up_gain_db(u);
        if (b == 699) CHECK(up_gain_db(u) == quiet_gain);            /* a pause isn't turned up */
    }
    CHECK(!clip && peak < 23400);                                    /* never over -3 dB */
    up_set_level(u, false, 11); clip = false;
    for (int b = 0; b < 4; b++) up_process(u, in, out, &clip);
    CHECK(clip);                                                     /* by hand it can, and says so */
    up_destroy(u);
}

/* ---- stream buffer ---- */
struct fake_sb { pthread_mutex_t m; uint8_t *d; size_t cap, n; };
StreamBufferHandle_t xStreamBufferCreateWithCaps(size_t n, size_t t, int c) { (void)t; (void)c; StreamBufferHandle_t s = calloc(1, sizeof *s); s->d = malloc(n); s->cap = n; pthread_mutex_init(&s->m, NULL); return s; }
size_t xStreamBufferBytesAvailable(StreamBufferHandle_t s) { pthread_mutex_lock(&s->m); size_t n = s->n; pthread_mutex_unlock(&s->m); return n; }
size_t xStreamBufferSpacesAvailable(StreamBufferHandle_t s) { pthread_mutex_lock(&s->m); size_t n = s->cap - s->n; pthread_mutex_unlock(&s->m); return n; }
size_t xStreamBufferSend(StreamBufferHandle_t s, const void *p, size_t n, TickType_t w)
{ (void)w; pthread_mutex_lock(&s->m); if (n > s->cap - s->n) n = s->cap - s->n; memcpy(s->d + s->n, p, n); s->n += n; pthread_mutex_unlock(&s->m); return n; }
size_t xStreamBufferReceive(StreamBufferHandle_t s, void *p, size_t n, TickType_t w)
{
    for (unsigned t = 0;; t++) {
        pthread_mutex_lock(&s->m);
        size_t k = s->n < n ? s->n : n;
        if (k) { memcpy(p, s->d, k); memmove(s->d, s->d + k, s->n -= k); }
        pthread_mutex_unlock(&s->m);
        if (k || t >= w) return k;
        usleep(1000);
    }
}
int xStreamBufferReset(StreamBufferHandle_t s) { pthread_mutex_lock(&s->m); s->n = 0; pthread_mutex_unlock(&s->m); return 1; }

/* ---- the pretend host: one port, one client. It checks what the real library insists on. ---- */
struct fake_dev { const uint8_t *cfg; usb_speed_t speed; _Atomic bool gone, open; _Atomic int alt, claimed, pending, ctl_pending, halted; _Atomic uint32_t rate; uint8_t pin; _Atomic bool wrong_rate, mute_ctrl; _Atomic int vol[4], refuses; int hi[4]; };
static struct fake_dev *_Atomic s_port;
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;
static usb_host_client_config_t s_cc;
static usb_host_client_event_msg_t s_msg[8]; static int s_nmsg;
static usb_transfer_t *s_q[8]; static int s_nq;             /* finished or running, in order */
static _Atomic bool s_wake, s_in_cb; static _Atomic int s_allocs;
static double s_phase; static _Atomic int s_fail_every, s_stall; static _Atomic long s_count, s_packets;
static uint32_t s_frac, s_tick; static _Atomic int s_sets;
static _Atomic unsigned s_slow, s_drip;                     /* ms: before each answer; between single frames of sound */
static uint8_t *s_cfg; static size_t s_cut;                 /* s_cut: bytes it promises but never sends */

esp_err_t usb_host_install(const usb_host_config_t *c) { (void)c; return 0; }
esp_err_t usb_host_lib_handle_events(TickType_t t, uint32_t *f) { (void)t; (void)f; pause(); return 0; }
esp_err_t usb_host_client_register(const usb_host_client_config_t *c, usb_host_client_handle_t *h) { s_cc = *c; *h = (void *)1; return 0; }
esp_err_t usb_host_client_unblock(usb_host_client_handle_t h) { (void)h; s_wake = true; return 0; }

static void fill(struct fake_dev *d, usb_transfer_t *t)
{
    /* what the device sends: a 1 kHz tone at its rate; the right channel is half as loud */
    bool v2 = d->cfg != k_uac1, many = d->cfg == k_many || d->cfg == k_fast, quad = d->cfg == k_quad;
    int ch = quad ? 4 : many ? 8 : v2 ? 2 : 1, by = v2 ? 4 : d->alt == 2 ? 3 : 2;
    uint32_t pps = d->speed == USB_SPEED_HIGH ? 8000 : 1000;
    for (int i = 0; i < t->num_isoc_packets; i++) {
        s_frac += d->rate; uint32_t n = s_frac / pps; s_frac %= pps;
        usb_isoc_packet_desc_t *p = &t->isoc_packet_desc[i];
        CHECK((int)n * ch * by <= p->num_bytes);
        uint8_t *o = t->data_buffer + i * p->num_bytes;
        for (uint32_t k = 0; k < n; k++) {
            double x = .4 * sin(s_phase); s_phase += 2 * M_PI * 1000 / d->rate;
            if (quad) { for (int c = 0; c < 4; c++, o += 4) put32(o, (uint32_t)(c + 1) << 20); continue; }         /* -60 dB and up: 2^20, 2 * 2^20, … */
            if (many) { for (int c = 0; c < 8; c++, o += 4) put32(o, (s_tick * 8 + (uint32_t)c) << 8); s_tick++; continue; }    /* numbered */
            for (int c = 0; c < ch; c++) { pack(o, by, c ? x / 2 : x); o += by; }
        }
        s_packets++;
        bool bad = s_fail_every && ++s_count % s_fail_every == 0;
        p->status = bad ? USB_TRANSFER_STATUS_SKIPPED : USB_TRANSFER_STATUS_COMPLETED;
        p->actual_num_bytes = bad || (s_drip && i) ? 0 : s_drip ? ch * by : (int)n * ch * by;
    }
    if (s_drip) usleep(s_drip * 1000);
    t->status = USB_TRANSFER_STATUS_COMPLETED;
}

esp_err_t usb_host_client_handle_events(usb_host_client_handle_t h, TickType_t w)
{
    (void)h;
    CHECK(!s_in_cb);                                       /* never from inside a callback */
    for (unsigned t = 0;; t++) {
        pthread_mutex_lock(&s_m);
        if (s_nmsg) {
            usb_host_client_event_msg_t m = s_msg[0]; memmove(s_msg, s_msg + 1, sizeof *s_msg * (size_t)--s_nmsg);
            pthread_mutex_unlock(&s_m);
            s_in_cb = true; s_cc.async.client_event_callback(&m, s_cc.async.callback_arg); s_in_cb = false;
            return 0;
        }
        if (s_nq) {
            usb_transfer_t *x = s_q[0]; struct fake_dev *d = x->device_handle;
            bool ctl = !x->num_isoc_packets, stuck = ctl ? d->mute_ctrl && !d->gone : s_stall && !d->gone && !d->halted;
            if (!stuck) {
                memmove(s_q, s_q + 1, sizeof *s_q * (size_t)--s_nq);
                if (ctl) d->ctl_pending--; else d->pending--;
                pthread_mutex_unlock(&s_m);
                if (d->gone) x->status = USB_TRANSFER_STATUS_NO_DEVICE;
                else if (!ctl) { if (d->halted) x->status = USB_TRANSFER_STATUS_CANCELED; else { fill(d, x); usleep(300); } }
                s_in_cb = true; x->callback(x); s_in_cb = false;
                return 0;
            }
        }
        pthread_mutex_unlock(&s_m);
        if (s_wake) { s_wake = false; return 0; }
        if (w != portMAX_DELAY && t >= w) return 0x107;
        usleep(1000);
    }
}
esp_err_t usb_host_device_open(usb_host_client_handle_t h, uint8_t a, usb_device_handle_t *d) { (void)h; CHECK(a == 5); if (!s_port) return -1; CHECK(!s_port->open); s_port->open = true; *d = s_port; return 0; }
esp_err_t usb_host_device_close(usb_host_client_handle_t h, usb_device_handle_t d) { (void)h; CHECK(d->open && !d->claimed && !d->pending && !d->ctl_pending); d->open = false; return 0; }
esp_err_t usb_host_device_info(usb_device_handle_t d, usb_device_info_t *i)
{ static _Alignas(2) uint8_t nm[] = { 12, 3, 'T',0,'e',0,'s',0,'t',0,0xe9,0 }; i->speed = d->speed; i->bMaxPacketSize0 = 64; i->str_desc_product = (void *)nm; return 0; }
esp_err_t usb_host_get_device_descriptor(usb_device_handle_t d, const usb_device_desc_t **dd) { (void)d; static const usb_device_desc_t v = { 0x1234, 0x5678 }; *dd = &v; return 0; }
esp_err_t usb_host_get_active_config_descriptor(usb_device_handle_t d, const usb_config_desc_t **c)
{ size_t n = d->cfg[2] | d->cfg[3] << 8; free(s_cfg); s_cfg = malloc(n - s_cut); memcpy(s_cfg, d->cfg, n - s_cut); *c = (void *)s_cfg; return 0; }
esp_err_t usb_host_interface_claim(usb_host_client_handle_t h, usb_device_handle_t d, uint8_t i, uint8_t alt) { (void)h; CHECK(!d->claimed && i == 1 && alt); d->claimed = alt; return 0; }
esp_err_t usb_host_interface_release(usb_host_client_handle_t h, usb_device_handle_t d, uint8_t i) { (void)h; (void)i; CHECK(d->claimed && !d->pending); d->claimed = 0; d->halted = 0; return 0; }
esp_err_t usb_host_endpoint_halt(usb_device_handle_t d, uint8_t ep) { CHECK(ep == 0x81 && d->claimed); d->halted = 1; return 0; }
esp_err_t usb_host_endpoint_flush(usb_device_handle_t d, uint8_t ep) { CHECK(ep == 0x81 && d->halted); return 0; }
esp_err_t usb_host_endpoint_clear(usb_device_handle_t d, uint8_t ep) { CHECK(ep == 0x81); d->halted = 0; return 0; }
esp_err_t usb_host_transfer_alloc(size_t n, int p, usb_transfer_t **t)
{ *t = calloc(1, sizeof **t + sizeof(usb_isoc_packet_desc_t) * (size_t)p); (*t)->data_buffer = calloc(1, n); (*t)->data_buffer_size = n; (*t)->num_isoc_packets = p; s_allocs++; return 0; }
esp_err_t usb_host_transfer_free(usb_transfer_t *t) { if (t) { free(t->data_buffer); free(t); s_allocs--; } return 0; }
static esp_err_t enqueue(usb_transfer_t *t)
{
    if (t->device_handle->gone) return -1;
    pthread_mutex_lock(&s_m); CHECK(s_nq < 8); s_q[s_nq++] = t; if (t->num_isoc_packets) t->device_handle->pending++; else t->device_handle->ctl_pending++; pthread_mutex_unlock(&s_m); return 0;
}
esp_err_t usb_host_transfer_submit(usb_transfer_t *t)
{
    struct fake_dev *d = t->device_handle; int every = 1, sum = 0;
    CHECK(d->claimed && t->num_isoc_packets * every <= 61);
    for (int i = 0; i < t->num_isoc_packets; i++) sum += t->isoc_packet_desc[i].num_bytes;
    CHECK(sum == t->num_bytes && (size_t)sum <= t->data_buffer_size);
    if (d->halted) return -1;
    CHECK(d->alt == d->claimed);                            /* the device was told as well */
    return enqueue(t);
}
esp_err_t usb_host_transfer_submit_control(usb_host_client_handle_t h, usb_transfer_t *t)
{
    (void)h;
    usb_setup_packet_t *p = (void *)t->data_buffer; uint8_t *b = t->data_buffer + 8; struct fake_dev *d = t->device_handle;
    CHECK(!s_in_cb && t->num_bytes == 8 + (p->bmRequestType & 0x80 ? (p->wLength + 63) / 64 * 64 : p->wLength) && (size_t)t->num_bytes <= t->data_buffer_size);
    uint8_t type = p->bmRequestType, req = p->bRequest; uint16_t idx = p->wIndex;
    int n = -1; bool v2 = d->cfg != k_uac1;
    if (type == 0x01 && req == 0x0B) { d->alt = p->wValue; n = 0; }
    else if (!v2 && type == 0x22 && req == 1 && idx == 0x81) { CHECK(d->alt); d->rate = b[0] | b[1] << 8 | b[2] << 16; n = 3; }
    else if (!v2 && type == 0xA2 && req == 0x81) { put32(b, d->rate); n = 3; }
    else if (v2 && type == 0xA1 && req == 1 && idx == 11 << 8) { b[0] = d->pin; n = 1; }
    else if (v2 && type == 0xA1 && req == 2 && idx == d->pin * 0 + (10 << 8)) n = (int)ranges(b);
    else if (v2 && type == 0x21 && req == 1 && idx == 10 << 8) { CHECK(!d->alt); if (!d->wrong_rate) d->rate = b[0] | b[1] << 8 | b[2] << 16; n = 4; }
    else if (v2 && type == 0xA1 && req == 1 && idx == 10 << 8) { put32(b, d->rate); n = 4; }
    else if (d->cfg == k_quad && idx == 5 << 8 && p->wValue >> 8 == 2) {
        const int c = (p->wValue & 255) - 1; CHECK(c >= 0 && c < 4);
        if (type == 0xA1 && req == 2) { const int16_t r[] = { 1, 0, (int16_t)d->hi[c], 256 * 3 }; memcpy(b, r, 8); n = 8; }
        else if (type == 0xA1 && req == 1) { int16_t x = (int16_t)d->vol[c]; memcpy(b, &x, 2); n = 2; }
        else if (type == 0x21 && req == 1 && d->refuses != c + 1) { int16_t x; memcpy(&x, b, 2); d->vol[c] = x; s_sets++; n = 2; }
    }
    if (s_slow) usleep(s_slow * 1000);
    t->status = n < 0 ? USB_TRANSFER_STATUS_STALL : USB_TRANSFER_STATUS_COMPLETED;
    t->actual_num_bytes = 8 + (n < 0 ? 0 : n);
    return enqueue(t);
}

static td_usb_mic_t s_last; static pthread_mutex_t s_last_m = PTHREAD_MUTEX_INITIALIZER; static _Atomic int s_nev;
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { CHECK(id == TD_EVT_USB_MIC && n == sizeof s_last); pthread_mutex_lock(&s_last_m); s_last = *(const td_usb_mic_t *)d; pthread_mutex_unlock(&s_last_m); s_nev++; return 0; }
static td_usb_mic_t last_ev(void) { pthread_mutex_lock(&s_last_m); const td_usb_mic_t e = s_last; pthread_mutex_unlock(&s_last_m); return e; }
#define s_ev (last_ev())                                    /* the newest event, as another thread left it */
static void msg(usb_host_client_event_msg_t m) { pthread_mutex_lock(&s_m); s_msg[s_nmsg++] = m; pthread_mutex_unlock(&s_m); }
static void wait_ev(int n) { for (int i = 0; s_nev < n; i++) { CHECK(i < 4000); usleep(1000); } }
static void plug(struct fake_dev *d) { int n = s_nev; s_port = d; msg((usb_host_client_event_msg_t){ .event = USB_HOST_CLIENT_EVENT_NEW_DEV, .new_dev.address = 5 }); wait_ev(n + 1); }
static void unplug(struct fake_dev *d)
{
    pthread_mutex_lock(&s_m); d->gone = true; pthread_mutex_unlock(&s_m); s_port = NULL;
    msg((usb_host_client_event_msg_t){ .event = USB_HOST_CLIENT_EVENT_DEV_GONE, .dev_gone.dev_hdl = d });
    for (int i = 0; d->open; i++) { CHECK(i < 4000); usleep(1000); }
    usleep(5000);
    CHECK(s_allocs == 1);                                   /* only the control transfer is left */
}
/* n blocks must be a clean 1 kHz tone: phase runs on, nothing lost, doubled or swapped */
static void listen(int n, double left, double right, bool strict)
{
    double c = 0, s = 0, e = 0, r = 0; int16_t b[1920]; bool clip = false; long k = 0;
    for (int i = 0; i < 5; i++) CHECK(usb_mic_read(b, 960, &clip) == ESP_OK);
    for (int i = 0; i < n; i++) {
        CHECK(usb_mic_read(b, 960, &clip) == ESP_OK);
        for (int j = 0; j < 960; j++, k++) { double x = b[2 * j] / 32768.0, y = b[2 * j + 1] / 32768.0, w = 2 * M_PI * 1000 * k / 48000; c += x * cos(w); s += x * sin(w); e += x * x; r += y * y; }
    }
    double a = 2 * hypot(c, s) / k, noise = e / k - a * a / 2;
    CHECK(!clip);
    if (strict) CHECK(fabs(a / left - 1) < .02 && fabs(sqrt(2 * r / k) / right - 1) < .02 && 10 * log10(a * a / 2 / (noise > 1e-12 ? noise : 1e-12)) > 50);
}

static void test_strips(void)
{
    static in_strip_t s;
    for (int by = 2; by <= 4; by++) for (uint32_t mask = 0; mask < 32; mask++) {
        uint8_t b[5 * 4 * 48], *p = b; const int sh = 8 * by - 16;
        for (int c = 0; c < IS_MAX; c++) s.gain[c] = is_gain(c == 1 ? 600 : c == 2 ? -2000 : c == 3 ? 5000 : 0);
        for (int i = 0; i < 48; i++) for (int c = 0; c < 5; c++, p += by) { uint32_t v = (uint32_t)((i & 1 ? -1 : 1) * (1000 + 100 * c + i)) << sh; memcpy(p, &v, (size_t)by); }
        is_begin(&s, 5, (uint8_t)by, mask);
        uint32_t m = mask ? mask : 31; int n = __builtin_popcount(m);
        CHECK(s.n == n && is_run(&s, b, 48) == (size_t)(48 * n * by));
        p = b;
        for (int i = 0; i < 48; i++) for (int c = 0; c < 5; c++) {
            if (!(m >> c & 1)) continue;
            int32_t v = 0; memcpy((uint8_t *)&v + 4 - by, p, (size_t)by); p += by;
            double x = (i & 1 ? -1 : 1) * (1000 + 100 * c + i), w = x * (c == 1 ? 1.99526 : c == 2 ? .1 : c == 3 ? 316.23 : 1);
            if (w > 32767) w = 32767.99; if (w < -32768) w = -32768;
            CHECK(fabs(v / 65536.0 - w) <= 1.01);
        }
        bool clip; uint16_t pk = is_take(&s, 0, &clip); CHECK(!clip && pk >= 1046 && pk <= 1047 && !is_take(&s, 0, &clip));
        pk = is_take(&s, 3, &clip); CHECK(clip && pk == 32767); is_take(&s, 3, &clip); CHECK(!clip);
    }
    /* a gain that changes glides there within the block */
    uint8_t b[960]; for (int i = 0; i < 480; i++) { b[2 * i] = 0; b[2 * i + 1] = 16; }
    for (int c = 0; c < IS_MAX; c++) s.gain[c] = IS_UNITY;
    is_begin(&s, 1, 2, 1); s.gain[0] = 2 * IS_UNITY; is_run(&s, b, 480);
    for (int i = 1, was = 4096; i < 480; i++) { int v = b[2 * i] | b[2 * i + 1] << 8; CHECK(v >= was && v - was < 20 && v <= 8192); was = v; }
}

static uint32_t at24(const uint8_t *q) { return q[0] | q[1] << 8 | (uint32_t)q[2] << 16; }
static void quad_wait(struct fake_dev *d, int c, int v) { for (int i = 0; d->vol[c] != v; i++) { CHECK(i < 3000); usleep(1000); } }
static void quad_level(int n, const double *want)            /* dB over how the pretend microphone sends it; what is picked */
{
    uint8_t q[480 * 12]; bool ok = false;
    for (int t = 0; t < 400 && !ok; t++) {                  /* until the change has come through the queue */
        CHECK(usb_mic_read_raw(q) == ESP_OK); ok = true;
        for (int k = 0; k < n; k++) { const uint8_t *f = q + 3 * (479 * n + k); if (fabs(20 * log10(at24(f) / 4096.0) - want[k]) > .02) ok = false; }
    }
    CHECK(ok);
}
static void test_inputs(void)
{
    usb_inputs_t in; wav_fmt_t wf; bool clip;
    usb_mic_inputs(&in); CHECK(!in.channels && !usb_mic_picked());
    usb_mic_input_gain(0, 10); usb_mic_pick(3);              /* nothing there */

    /* 8 inputs, no controls: two picked, and it can be recorded the usual way */
    struct fake_dev m = { .cfg = k_many, .speed = USB_SPEED_HIGH, .pin = 2 }; plug(&m);
    usb_mic_inputs(&in);
    CHECK(in.channels == 8 && in.picked == 255 && !in.own && !in.linked && in.vid == 0x1234 && in.pid == 0x5678 && !strcmp(in.name, "Test?") && usb_mic_raw_only());
    usb_mic_pick(0); usb_mic_pick(256); CHECK(usb_mic_picked() == 255);
    usb_mic_pick(1 << 2 | 1 << 5 | 1 << 7); CHECK(usb_mic_raw_only() && usb_mic_start() != ESP_OK && usb_mic_start_raw(96000, &wf) == ESP_OK && wf.channels == 3 && wf.bits == 24);
    uint8_t q[480 * 9]; CHECK(usb_mic_read_raw(q) == ESP_OK);
    for (int i = 0; i < 480; i++) CHECK(at24(q + 9 * i) % 8 == 2 && at24(q + 9 * i + 3) == at24(q + 9 * i) + 3 && at24(q + 9 * i + 6) == at24(q + 9 * i) + 5);
    usb_mic_stop();
    usb_mic_pick(1 << 6); CHECK(!usb_mic_raw_only() && usb_mic_start() == ESP_OK);
    int16_t b[1920]; for (int i = 0; i < 20; i++) CHECK(usb_mic_read(b, 960, &clip) == ESP_OK);
    usb_mic_stop(); unplug(&m);
    usb_mic_inputs(&in); CHECK(!in.channels);

    /* 4 channels with controls of 0 to 30 dB in steps of 3: linked from the start, and left as they are */
    s_sets = 0;
    struct fake_dev d = { .cfg = k_quad, .speed = USB_SPEED_HIGH, .vol = { 1536, 1536, 1536, 1536 }, .hi = { 7680, 7680, 7680, 7680 } }; plug(&d);
    usb_mic_inputs(&in); CHECK(in.channels == 4 && in.linked && in.own == 15 && in.gain[0] == 6 && in.gain[3] == 6 && !s_sets && usb_mic_raw_only());
    CHECK(usb_mic_start_raw(48000, &wf) == ESP_OK && wf.channels == 4);
    const double lv[4] = { 0, 20 * log10(2), 20 * log10(3), 20 * log10(4) };
    quad_level(4, lv); CHECK(!s_sets);
    /* moving any moves all: 11 dB is 9 there and 2 here */
    usb_mic_input_gain(2, 11); for (int c = 0; c < 4; c++) quad_wait(&d, c, 9 * 256);
    double w[4]; for (int c = 0; c < 4; c++) w[c] = lv[c] + 2;
    quad_level(4, w);
    usb_mic_input_gain(0, 36); for (int c = 0; c < 4; c++) quad_wait(&d, c, 30 * 256);       /* beyond what they do */
    for (int c = 0; c < 4; c++) w[c] = lv[c] + 6;
    quad_level(4, w);
    /* one that stops answering takes the others along: all four in the deck, from the same 0 dB */
    d.refuses = 3; usb_mic_input_gain(0, 12);
    for (int i = 0; ; i++) { usb_mic_inputs(&in); if (!(in.own & 4)) break; CHECK(i < 3000); usleep(1000); }
    quad_wait(&d, 0, 0); quad_wait(&d, 1, 0); quad_wait(&d, 3, 0);
    for (int c = 0; c < 4; c++) w[c] = lv[c] + 12;
    quad_level(4, w);
    usb_mic_stop(); unplug(&d);

    /* controls that differ: linked they aren't used, each for itself they are */
    struct fake_dev e = { .cfg = k_quad, .speed = USB_SPEED_HIGH, .hi = { 7680, 7680, 3072, 7680 } }; plug(&e);
    usb_mic_input_gain(1, 20); CHECK(usb_mic_start_raw(48000, &wf) == ESP_OK);
    for (int c = 0; c < 4; c++) w[c] = lv[c] + 20;
    quad_level(4, w); CHECK(!e.vol[0] && !e.vol[1] && !e.vol[2] && !e.vol[3]);
    usb_mic_link(false); usb_mic_input_gain(2, 0);
    quad_wait(&e, 0, 18 * 256); quad_wait(&e, 1, 18 * 256); quad_wait(&e, 3, 18 * 256); quad_wait(&e, 2, 0);
    for (int c = 0; c < 4; c++) w[c] = lv[c] + (c == 2 ? 0 : 2);
    quad_level(4, w);
    usb_mic_stop();
    usb_mic_pick(2 | 8); CHECK(usb_mic_start_raw(48000, &wf) == ESP_OK && wf.channels == 2);
    quad_level(2, (double[]){ w[1], w[3] });
    usb_mic_peak(3, &clip); usleep(1000); usb_mic_read_raw(q); CHECK(usb_mic_peak(3, &clip) > 0 && !clip);
    usb_mic_stop(); unplug(&e);
}

static double since(struct timespec *t0) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)(t.tv_sec - t0->tv_sec) + (double)(t.tv_nsec - t0->tv_nsec) / 1e9; }
/* devices that keep us waiting as long as they can, and one that breaks off its own description */
static void test_spite(void)
{
    struct timespec t0; bool clip; int16_t b[1920]; static uint8_t q[960 * 8 * 4]; wav_fmt_t wf;
    struct fake_dev d = { .cfg = k_uac2, .speed = USB_SPEED_HIGH, .pin = 2 }; plug(&d);
    s_drip = 60;
    clock_gettime(CLOCK_MONOTONIC, &t0); CHECK(usb_mic_start() == ESP_OK); for (int i = 0; i < 3; i++) CHECK(usb_mic_read(b, 960, &clip) != ESP_OK); usb_mic_stop(); CHECK(since(&t0) < 3);
    clock_gettime(CLOCK_MONOTONIC, &t0); CHECK(usb_mic_start_raw(48000, &wf) == ESP_OK); for (int i = 0; i < 3; i++) CHECK(usb_mic_read_raw(q) != ESP_OK); usb_mic_stop(); CHECK(since(&t0) < 3);
    s_drip = 0; unplug(&d);
    struct fake_dev e = { .cfg = k_quad, .speed = USB_SPEED_HIGH, .hi = { 7680, 7680, 7680, 7680 } }; s_slow = 700;
    clock_gettime(CLOCK_MONOTONIC, &t0); plug(&e); CHECK(since(&t0) < 4);
    clock_gettime(CLOCK_MONOTONIC, &t0); usb_mic_start_raw(48000, &wf); usb_mic_stop(); CHECK(since(&t0) < 8);
    s_slow = 0; unplug(&e);
    for (s_cut = 1; s_cut < 40; s_cut += 7) { struct fake_dev c = { .cfg = k_uac2, .speed = USB_SPEED_HIGH, .pin = 2 }; plug(&c); CHECK(s_ev.state != TD_USB_MIC_READY && !usb_mic_ready()); unplug(&c); }
    s_cut = 0;
}

int main(void)
{
    test_strips();
    test_descriptors();
    test_convert();

    CHECK(usb_mic_init() == 0 && !usb_mic_ready() && usb_mic_start() != ESP_OK);
    usb_mic_set_level(false, 2);

    /* 1.0, full speed, mono: the 24-bit setting, both channels the same */
    struct fake_dev a = { .cfg = k_uac1, .speed = USB_SPEED_FULL };
    plug(&a);
    CHECK(s_ev.state == TD_USB_MIC_READY && s_ev.channels == 1 && !strcmp(s_ev.name, "Test?") && usb_mic_ready());
    CHECK(usb_mic_start() == ESP_OK && a.alt == 2 && a.rate == 48000);
    listen(50, .4, .4, true);
    usb_mic_stop();
    CHECK(a.alt == 0 && !a.claimed && s_allocs == 1);
    CHECK(usb_mic_start() == ESP_OK); listen(20, .4, .4, true);
    /* lost packets become silence: time doesn't shift */
    s_fail_every = 50; s_count = 0; s_packets = 0;
    listen(50, .4, .4, false);
    s_fail_every = 0;
    /* a stream that stalls is an error to the reader; unplugging in the middle is clean */
    int16_t b[1920]; bool clip; s_stall = 1;
    int bad = 0; for (int i = 0; i < 40 && !bad; i++) bad = usb_mic_read(b, 960, &clip) != ESP_OK;
    CHECK(bad);
    s_stall = 0; listen(10, .4, .4, false);
    unplug(&a);
    CHECK(s_ev.state == TD_USB_MIC_GONE && !usb_mic_ready());
    bad = 0; for (int i = 0; i < 40 && !bad; i++) bad = usb_mic_read(b, 960, &clip) != ESP_OK;
    CHECK(bad);
    usb_mic_stop();

    /* 2.0, high speed, stereo, clock behind a selector */
    struct fake_dev h = { .cfg = k_uac2, .speed = USB_SPEED_HIGH, .pin = 2, .rate = 96000 };
    plug(&h);
    CHECK(s_ev.state == TD_USB_MIC_READY && s_ev.channels == 2);
    CHECK(usb_mic_start() == ESP_OK && h.rate == 48000 && h.alt == 1);
    listen(50, .4, .2, true);
    usb_mic_stop();
    h.wrong_rate = true; h.rate = 96000;
    CHECK(usb_mic_start() != ESP_OK && !h.claimed && s_allocs == 1);       /* wouldn't be at the right speed */
    h.wrong_rate = false;
    CHECK(usb_mic_start() == ESP_OK); usb_mic_stop();
    h.mute_ctrl = true;
    CHECK(usb_mic_start() != ESP_OK);                                      /* no answer: gives up */
    unplug(&h);

    /* 8 channels: only as they come, every sample of them, packed into 24 bits */
    for (int f = 0; f < 3; f++) {
        struct fake_dev m = { .cfg = f == 1 ? k_fast : k_many, .speed = USB_SPEED_HIGH, .pin = 2 }; plug(&m);
        wav_fmt_t wf = { 0 };
        CHECK(s_ev.state == TD_USB_MIC_READY && s_ev.channels == 8 && usb_mic_ready() && usb_mic_raw_only() && usb_mic_start() != ESP_OK);
        CHECK(usb_mic_start_raw(f == 1 ? 192000 : f ? 16000 : 96000, &wf) == ESP_OK);     /* 16 kHz: it can't, so the next it can */
        CHECK(wf.channels == 8 && wf.bits == 24 && !wf.is_float && wf.rate == (f == 1 ? 96000 : f ? 48000 : 48000) && m.rate == wf.rate);
        size_t nb = wf.rate / 100 * 8;
        uint8_t *q = malloc(nb * 3); uint32_t at = 0;
        for (int i = 0; i < 100; i++) {
            CHECK(usb_mic_read_raw(q) == ESP_OK);
            if (!i) at = q[0] | q[1] << 8 | (uint32_t)q[2] << 16;
            CHECK(at % 8 == 0);
            for (size_t j = 0; j < nb; j++, at = (at + 1) & 0xffffff) CHECK((q[3 * j] | q[3 * j + 1] << 8 | (uint32_t)q[3 * j + 2] << 16) == at);
        }
        if (f) { usb_mic_stop(); CHECK(!m.claimed && s_allocs == 1); unplug(&m); }
        else { unplug(&m); int gone = 0; for (int i = 0; i < 40 && !gone; i++) gone = usb_mic_read_raw(q) != ESP_OK; CHECK(gone); usb_mic_stop(); }
        free(q);
    }
    /* a stereo one can be had either way */
    struct fake_dev st = { .cfg = k_uac2, .speed = USB_SPEED_HIGH, .pin = 2 }; plug(&st);
    wav_fmt_t wf; uint8_t raw[960 * 6];
    CHECK(!usb_mic_raw_only() && usb_mic_start_raw(48000, &wf) == ESP_OK && wf.channels == 2 && wf.bits == 24 && usb_mic_read_raw(raw) == ESP_OK); usb_mic_stop();
    CHECK(usb_mic_start() == ESP_OK); listen(20, .4, .2, true); usb_mic_stop();
    unplug(&st);

    test_inputs();
    test_spite();

    /* things that aren't for us */
    struct fake_dev k = { .cfg = k_disk, .speed = USB_SPEED_HIGH }; plug(&k);
    CHECK(s_ev.state == TD_USB_NOT_A_MIC); unplug(&k);
    struct fake_dev a2 = { .cfg = k_uac1, .speed = USB_SPEED_FULL }; plug(&a2);
    CHECK(usb_mic_ready() && usb_mic_start() == ESP_OK); listen(20, .4, .4, true); usb_mic_stop();
    fprintf(stderr, "test_usb_mic OK\n");
    return 0;
}
