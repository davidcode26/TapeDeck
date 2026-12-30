/* USB speakers: the real descriptor reader, driver and channel mixer against a pretend USB host with
 * pretend speakers. They check that every sample arrives once, in order, in its own channel, as fast
 * as their own clock wants it. */
#include "usb/usb_host.h"
#include "freertos/stream_buffer.h"
#include "audio/usb_audio.h"
#include "audio/usb_client.h"
#include "audio/usb_spk.h"
#include "app/app_events.h"
#include <math.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define L16(x) (uint8_t)(x), (uint8_t)((x) >> 8)
#define L24(x) L16(x), (uint8_t)((x) >> 16)
#define L32(x) L24(x), (uint8_t)((uint32_t)(x) >> 24)
#define CONFIG(n) 9, 2, L16(n), 2, 1, 0, 0x80, 50

/* an old full-speed 5.1 set: 1.0, stereo in setting 1, six channels in setting 2, 48 kHz, follows our clock; a volume knob per
 * channel. Its microphone is setting 1 of interface 2. */
#define AS1(alt, ch, mps, attr) 9, 4, 1, alt, 1, 1, 2, 0, 0,   7, 0x24, 1, 1, 1, L16(1),   11, 0x24, 2, 1, ch, 2, 16, 1, L24(48000), \
    9, 5, 0x02, attr, L16(mps), 1, 0, 0,   7, 0x25, 1, 1, 0, L16(0)
static const uint8_t k_old51[] = { CONFIG(9 + 9+9+12+14+9 + 9 + 2 * 43 + 9 + 9+7+11+9+7),
    9, 4, 0, 0, 0, 1, 1, 0, 0,   9, 0x24, 1, L16(0x100), L16(44), 1, 1,
    12, 0x24, 2, 1, L16(0x101), 0, 6, L16(0x3F), 0, 0,   14, 0x24, 6, 5, 1, 1, 1, 2, 2, 2, 2, 2, 2, 0,   9, 0x24, 3, 6, L16(0x301), 0, 5, 0,
    9, 4, 1, 0, 0, 1, 2, 0, 0,   AS1(1, 2, 200, 9), AS1(2, 6, 588, 9),
    9, 4, 2, 0, 0, 1, 2, 0, 0,
    9, 4, 2, 1, 1, 1, 2, 0, 0,   7, 0x24, 1, 9, 1, L16(1),   11, 0x24, 2, 1, 1, 2, 16, 1, L24(48000),   9, 5, 0x83, 5, L16(100), 1, 0, 0,   7, 0x25, 1, 1, 0, L16(0) };
/* the same speed, 44.1 kHz only, its own clock with a feedback endpoint in 10.14 */
static const uint8_t k_fs44[] = { CONFIG(9 + 9+9+12+9 + 9 + 9+7+11+9+7+9),
    9, 4, 0, 0, 0, 1, 1, 0, 0,   9, 0x24, 1, L16(0x100), L16(30), 1, 1,   12, 0x24, 2, 1, L16(0x101), 0, 2, L16(3), 0, 0,   9, 0x24, 3, 6, L16(0x301), 0, 1, 0,
    9, 4, 1, 0, 0, 1, 2, 0, 0,
    9, 4, 1, 1, 2, 1, 2, 0, 0,   7, 0x24, 1, 1, 1, L16(1),   11, 0x24, 2, 1, 2, 3, 24, 1, L24(44100),
    9, 5, 0x02, 5, L16(276), 1, 0, 0x82,   7, 0x25, 1, 0, 0, L16(0),   9, 5, 0x82, 1, L16(3), 1, 2, 0 };
/* a high-speed 2.0 interface: CH channels of 24 bit in 32, its own clock, feedback in 16.16 */
#define UAC2(CH, MASK, MPS) { CONFIG(9 + 9+9+8+17+18+12 + 9 + 9+16+6+7+8+7), \
    9, 4, 0, 0, 0, 1, 1, 0x20, 0,   9, 0x24, 1, L16(0x200), 1, L16(64), 0,   8, 0x24, 0x0A, 9, 3, 3, 0, 0, \
    17, 0x24, 2, 1, L16(0x101), 0, 9, CH, L32(MASK), 0, L16(0), 0,   18, 0x24, 6, 7, 1, L32(0xF), L32(0), L32(0), 0,   12, 0x24, 3, 2, L16(0x301), 0, 7, 9, L16(0), 0, \
    9, 4, 1, 0, 0, 1, 2, 0x20, 0, \
    9, 4, 1, 1, 2, 1, 2, 0x20, 0,   16, 0x24, 1, 1, 0, 1, L32(1), CH, L32(MASK), 0,   6, 0x24, 2, 1, 4, 24, \
    7, 5, 0x02, 5, L16(MPS), 1,   8, 0x25, 1, 0, 0, 0, L16(0),   7, 5, 0x82, 0x11, L16(4), 4 }
static const uint8_t k_hs71[] = UAC2(8, 0x63F, 256), k_hs10[] = UAC2(10, 0, 280);
static const uint8_t k_disk[] = { CONFIG(9 + 9 + 7), 9, 4, 0, 0, 1, 8, 6, 80, 0, 7, 5, 0x02, 2, L16(512), 0 };

static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }

static void test_descriptors(void)
{
    ua_alt_t a[8]; int i = -1; uint32_t rate = 0; ua_feature_t f;
    CHECK(sizeof k_old51 == (k_old51[2] | k_old51[3] << 8) && sizeof k_fs44 == (k_fs44[2] | k_fs44[3] << 8) && sizeof k_hs71 == (k_hs71[2] | k_hs71[3] << 8));
    CHECK(ua_parse_out(k_old51, sizeof k_old51, a, 8) == 2 && a[1].channels == 6 && a[1].mask == 0x3F && a[0].mask == 0 && !a[1].async && a[1].ep == 2 && !a[1].fb_ep);
    CHECK(ua_choose_out(a, 2, false, 1024, &i, &rate) == UA_OK && i == 1 && rate == 48000);
    CHECK(ua_choose_out(a, 2, false, 512, &i, &rate) == UA_OK && i == 0);                /* what the library's own buffer split would have left */
    CHECK(ua_feature(k_old51, sizeof k_old51, 1, 0, 1, &f) && f.unit == 5 && f.mute == 1 && f.volume == 0x7E);
    CHECK(!ua_feature(k_old51, sizeof k_old51, 1, 0, 6, &f));
    CHECK(ua_parse(k_old51, sizeof k_old51, a, 8) == 1 && a[0].ep == 0x83);              /* the microphone's driver sees only that */
    CHECK(ua_parse_out(k_fs44, sizeof k_fs44, a, 8) == 1 && a[0].async && a[0].fb_ep == 0x82 && a[0].fb_mps == 3 && a[0].mask == 3);
    CHECK(ua_choose_out(a, 1, false, 1024, &i, &rate) == UA_OK && rate == 44100);
    CHECK(ua_parse(k_fs44, sizeof k_fs44, a, 8) == 0);                                   /* feedback is not a microphone */
    CHECK(ua_parse_out(k_hs71, sizeof k_hs71, a, 8) == 1 && a[0].ver == 2 && a[0].clock == 9 && a[0].channels == 8 && a[0].mask == 0x63F && a[0].fb_ep == 0x82 && a[0].fb_interval == 4);
    CHECK(ua_choose_out(a, 1, true, 1024, &i, &rate) == UA_NONE);                        /* no rates yet */
    CHECK(ua_feature(k_hs71, sizeof k_hs71, 2, 0, 1, &f) && f.unit == 7 && f.mute == 1 && f.volume == 1);
    CHECK(ua_parse_out(k_disk, sizeof k_disk, a, 8) == 0);

    /* feedback in every dialect: 10.14 in three bytes, 16.16 in four, either at either speed */
    uint8_t b[4]; const uint32_t n48 = 48 << 16, n6 = 6 << 16;
    put32(b, 48 << 14); CHECK(ua_feedback(b, 3, n48) == n48); CHECK(ua_feedback(b, 4, n48) == n48);
    put32(b, n48 + 700); CHECK(ua_feedback(b, 4, n48) == n48 + 700);
    put32(b, n6 - 13); CHECK(ua_feedback(b, 4, n6) == n6 - 13);
    put32(b, 6 << 13); CHECK(ua_feedback(b, 4, n6) == n6);
    put32(b, 0); CHECK(!ua_feedback(b, 4, n6)); put32(b, 9 << 16); CHECK(!ua_feedback(b, 4, n6)); CHECK(!ua_feedback(b, 2, n6));

    /* broken or hostile */
    static const struct { const uint8_t *d; size_t n; } all[] = { { k_old51, sizeof k_old51 }, { k_fs44, sizeof k_fs44 }, { k_hs71, sizeof k_hs71 } };
    srandom(1);
    for (int k = 0; k < 3; k++) for (int t = 0; t < 100000; t++) {
        size_t len = t < (int)all[k].n ? (size_t)t : all[k].n;
        uint8_t *c = malloc(len ? len : 1); memcpy(c, all[k].d, len);
        if (t > (int)all[k].n) for (int m = 1 + (int)(random() % 6); m; m--) c[(size_t)random() % len] = (uint8_t)random();
        int m = ua_parse_out(c, len, a, 8);
        for (int q = 0; q < m; q++) { ua_feature(c, len, a[q].ver, a[q].ac_iface, a[q].terminal, &f); ua_add_ranges(&a[q], c, len); }
        ua_choose_out(a, m, random() & 1, 1024, &i, &rate); ua_feature(c, len, 1 + (random() & 1), (uint8_t)random(), (uint8_t)random(), &f);
        free(c);
    }
}

/* ---- stream buffer ---- */
struct fake_sb { pthread_mutex_t m; uint8_t *d; size_t cap, n; };
StreamBufferHandle_t xStreamBufferCreateWithCaps(size_t n, size_t t, int c) { (void)t; (void)c; StreamBufferHandle_t s = calloc(1, sizeof *s); s->d = malloc(n); s->cap = n; pthread_mutex_init(&s->m, NULL); return s; }
size_t xStreamBufferBytesAvailable(StreamBufferHandle_t s) { pthread_mutex_lock(&s->m); size_t n = s->n; pthread_mutex_unlock(&s->m); return n; }
size_t xStreamBufferSpacesAvailable(StreamBufferHandle_t s) { return s->cap - xStreamBufferBytesAvailable(s); }
size_t xStreamBufferSend(StreamBufferHandle_t s, const void *p, size_t n, TickType_t w)
{ (void)w; pthread_mutex_lock(&s->m); if (n > s->cap - s->n) n = s->cap - s->n; memcpy(s->d + s->n, p, n); s->n += n; pthread_mutex_unlock(&s->m); return n; }
size_t xStreamBufferReceive(StreamBufferHandle_t s, void *p, size_t n, TickType_t w)
{ (void)w; pthread_mutex_lock(&s->m); size_t k = s->n < n ? s->n : n; memcpy(p, s->d, k); memmove(s->d, s->d + k, s->n -= k); pthread_mutex_unlock(&s->m); return k; }
int xStreamBufferReset(StreamBufferHandle_t s) { pthread_mutex_lock(&s->m); s->n = 0; pthread_mutex_unlock(&s->m); return 1; }

/* ---- the pretend host ---- */
struct fake_dev {
    const uint8_t *cfg; usb_speed_t speed; int ch, by, set; double clock;       /* clock: what its 48 kHz really are */
    _Atomic bool gone, open, mute_ctrl; _Atomic int alt, claimed, pending, ctl_pending, halted; _Atomic uint32_t rate;
    _Atomic long packets, frames, silent, gaps, wrong; _Atomic uint32_t last; _Atomic int muted, level, loud, at[9]; _Atomic bool counting; int step, lo;
};
static struct fake_dev *_Atomic s_port;
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;
static usb_host_client_config_t s_cc;
static usb_host_client_event_msg_t s_msg[8]; static int s_nmsg;
static usb_transfer_t *s_q[16]; static int s_nq;
static _Atomic bool s_wake, s_in_cb; static _Atomic int s_allocs; static _Atomic int s_refuse;
static _Atomic unsigned s_slow;                             /* ms before each answer */
static uint8_t *s_cfg; static size_t s_cut;                 /* s_cut: bytes it promises but never sends */
static int s_installs;

esp_err_t usb_host_install(const usb_host_config_t *c) { s_installs++; CHECK(c->fifo_settings_custom.ptx_fifo_lines == 256); return 0; }
esp_err_t usb_host_lib_handle_events(TickType_t t, uint32_t *f) { (void)t; (void)f; pause(); return 0; }
esp_err_t usb_host_client_register(const usb_host_client_config_t *c, usb_host_client_handle_t *h) { s_cc = *c; *h = (void *)1; return 0; }
esp_err_t usb_host_client_unblock(usb_host_client_handle_t h) { (void)h; s_wake = true; return 0; }

/* every sample carries its number, so the speaker can tell what is missing: frame n of channel c is n * 40 + c + 1, below 2^15 */
#define NUM(n, c) ((int16_t)(((n) % 800) * 40 + (uint32_t)(c) + 1))
static void hear(struct fake_dev *d, usb_transfer_t *t)
{
    const uint8_t *p = t->data_buffer; const int fb = d->ch * d->by;
    for (int i = 0; i < t->num_isoc_packets; i++) {
        int n = t->isoc_packet_desc[i].num_bytes; CHECK(n % fb == 0);
        d->packets++; d->frames += n / fb;
        for (int f = 0; f < n / fb; f++) {
            int16_t v[32]; bool any = false;
            for (int c = 0; c < d->ch; c++, p += d->by) { v[c] = (int16_t)(p[d->by - 2] | p[d->by - 1] << 8); any |= v[c] != 0; if (d->by > 2 && d->counting) CHECK(!p[d->by - 3]); }
            if (!d->counting) { d->loud = v[0]; continue; }
            if (!any) { d->silent++; continue; }
            uint32_t k = (uint32_t)(v[0] - 1) / 40;
            if (d->last != UINT32_MAX && k != (d->last + 1) % 800) d->gaps++;
            for (int c = 0; c < d->ch; c++) if (v[c] != NUM(k, c)) d->wrong++;
            d->last = k;
        }
        t->isoc_packet_desc[i].status = USB_TRANSFER_STATUS_COMPLETED; t->isoc_packet_desc[i].actual_num_bytes = n;
    }
    t->status = USB_TRANSFER_STATUS_COMPLETED;
}
static void feed_back(struct fake_dev *d, usb_transfer_t *t)
{
    bool hs = d->speed == USB_SPEED_HIGH;
    uint32_t v = (uint32_t)(d->clock / (hs ? 8000 : 1000) * (hs ? 65536 : 16384) + .5);
    for (int i = 0; i < t->num_isoc_packets; i++) {
        usb_isoc_packet_desc_t *p = &t->isoc_packet_desc[i];
        bool none = random() % 5 == 0;                      /* it needn't have an answer each time */
        uint8_t b[4]; put32(b, v); memcpy(t->data_buffer + i * p->num_bytes, b, (size_t)p->num_bytes);
        p->status = none ? USB_TRANSFER_STATUS_SKIPPED : USB_TRANSFER_STATUS_COMPLETED; p->actual_num_bytes = none ? 0 : p->num_bytes;
    }
    t->status = USB_TRANSFER_STATUS_COMPLETED;
}

esp_err_t usb_host_client_handle_events(usb_host_client_handle_t h, TickType_t w)
{
    (void)h; CHECK(!s_in_cb);
    for (unsigned t = 0;; t++) {
        pthread_mutex_lock(&s_m);
        if (s_nmsg) {
            usb_host_client_event_msg_t m = s_msg[0]; memmove(s_msg, s_msg + 1, sizeof *s_msg * (size_t)--s_nmsg);
            pthread_mutex_unlock(&s_m);
            s_in_cb = true; s_cc.async.client_event_callback(&m, s_cc.async.callback_arg); s_in_cb = false;
            return 0;
        }
        if (s_nq) {
            usb_transfer_t *x = s_q[0]; struct fake_dev *d = x->device_handle; bool ctl = !x->num_isoc_packets;
            if (!(ctl && d->mute_ctrl && !d->gone)) {
                memmove(s_q, s_q + 1, sizeof *s_q * (size_t)--s_nq);
                if (ctl) d->ctl_pending--; else d->pending--;
                pthread_mutex_unlock(&s_m);
                if (d->gone) x->status = USB_TRANSFER_STATUS_NO_DEVICE;
                else if (!ctl) {
                    if (d->halted) x->status = USB_TRANSFER_STATUS_CANCELED;
                    else if (x->bEndpointAddress & 0x80) feed_back(d, x);
                    else { hear(d, x); usleep(1000); }
                }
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
{ static _Alignas(2) uint8_t nm[] = { 10, 3, 'T',0,'e',0,'s',0,'t',0 }; i->speed = d->speed; i->bMaxPacketSize0 = 64; i->str_desc_product = (void *)nm; return 0; }
esp_err_t usb_host_get_device_descriptor(usb_device_handle_t d, const usb_device_desc_t **dd) { static const usb_device_desc_t k = { 0x1234, 0x5678 }; (void)d; *dd = &k; return 0; }
esp_err_t usb_host_get_active_config_descriptor(usb_device_handle_t d, const usb_config_desc_t **c)
{ size_t n = d->cfg[2] | d->cfg[3] << 8; free(s_cfg); s_cfg = malloc(n - s_cut); memcpy(s_cfg, d->cfg, n - s_cut); *c = (void *)s_cfg; return 0; }
esp_err_t usb_host_interface_claim(usb_host_client_handle_t h, usb_device_handle_t d, uint8_t i, uint8_t alt) { (void)h; CHECK(!d->claimed && i == 1 && alt == d->set); d->claimed = alt; return 0; }
esp_err_t usb_host_interface_release(usb_host_client_handle_t h, usb_device_handle_t d, uint8_t i) { (void)h; (void)i; CHECK(d->claimed && !d->pending); d->claimed = 0; d->halted = 0; return 0; }
esp_err_t usb_host_endpoint_halt(usb_device_handle_t d, uint8_t ep) { CHECK((ep & 0x7F) == 2 && d->claimed); d->halted = 1; return 0; }
esp_err_t usb_host_endpoint_flush(usb_device_handle_t d, uint8_t ep) { (void)ep; CHECK(d->halted); return 0; }
esp_err_t usb_host_endpoint_clear(usb_device_handle_t d, uint8_t ep) { (void)ep; d->halted = 0; return 0; }
esp_err_t usb_host_transfer_alloc(size_t n, int p, usb_transfer_t **t)
{
    if (p && s_refuse && !--s_refuse) return 0x101;
    *t = calloc(1, sizeof **t + sizeof(usb_isoc_packet_desc_t) * (size_t)p); (*t)->data_buffer = calloc(1, n); (*t)->data_buffer_size = n; (*t)->num_isoc_packets = p; s_allocs++; return 0;
}
esp_err_t usb_host_transfer_free(usb_transfer_t *t) { if (t) { free(t->data_buffer); free(t); s_allocs--; } return 0; }
static esp_err_t enqueue(usb_transfer_t *t)
{
    if (t->device_handle->gone) return -1;
    pthread_mutex_lock(&s_m); CHECK(s_nq < 16); s_q[s_nq++] = t; if (t->num_isoc_packets) t->device_handle->pending++; else t->device_handle->ctl_pending++; pthread_mutex_unlock(&s_m); return 0;
}
esp_err_t usb_host_transfer_submit(usb_transfer_t *t)
{
    struct fake_dev *d = t->device_handle; int sum = 0, mps = d->cfg == k_old51 ? 588 : d->cfg == k_fs44 ? 276 : d->cfg == k_hs71 ? 256 : 280;
    bool fb = t->bEndpointAddress & 0x80; int every = fb && d->speed == USB_SPEED_HIGH ? 8 : 1;
    CHECK(d->claimed && t->num_isoc_packets * every <= 61);
    for (int i = 0; i < t->num_isoc_packets; i++) { int n = t->isoc_packet_desc[i].num_bytes; sum += n; CHECK(fb ? n == (d->speed == USB_SPEED_HIGH ? 4 : 3) : n <= mps); }
    CHECK(sum == t->num_bytes && (size_t)sum <= t->data_buffer_size);
    if (d->halted) return -1;
    CHECK(d->alt == d->claimed);
    return enqueue(t);
}
esp_err_t usb_host_transfer_submit_control(usb_host_client_handle_t h, usb_transfer_t *t)
{
    (void)h;
    usb_setup_packet_t *p = (void *)t->data_buffer; uint8_t *b = t->data_buffer + 8; struct fake_dev *d = t->device_handle;
    CHECK(!s_in_cb && t->num_bytes == 8 + (p->bmRequestType & 0x80 ? (p->wLength + 63) / 64 * 64 : p->wLength) && (size_t)t->num_bytes <= t->data_buffer_size);
    uint8_t type = p->bmRequestType, req = p->bRequest; uint16_t idx = p->wIndex, val = p->wValue;
    int n = -1; bool v2 = d->speed == USB_SPEED_HIGH;
    if (type == 0x01 && req == 0x0B) { d->alt = val; n = 0; }
    else if (v2 && type == 0xA1 && req == 2 && idx == 9 << 8) { b[0] = 1; b[1] = 0; put32(b + 2, 44100); put32(b + 6, 96000); put32(b + 10, 1); n = 14; }      /* anything in between */
    else if (v2 && type == 0x21 && idx == 9 << 8) { CHECK(!d->alt); d->rate = b[0] | b[1] << 8 | b[2] << 16; n = 4; }
    else if (v2 && type == 0xA1 && idx == 9 << 8) { put32(b, d->rate); n = 4; }
    else if (idx == (v2 ? 7 : 5) << 8 && val >> 8 == 1 && type == 0x21) { d->muted = b[0]; n = 1; }
    else if (idx == (v2 ? 7 : 5) << 8 && val >> 8 == 2) {
        const int16_t lo = (int16_t)(d->lo ? d->lo : -60 * 256), hi = 6 * 256;
        if (type == 0x21) { d->at[val & 0xFF] = (int16_t)(b[0] | b[1] << 8); d->level += 1000000 + (int16_t)(b[0] | b[1] << 8); n = 2; }
        else if (v2) { b[0] = 1; b[1] = 0; memcpy(b + 2, &lo, 2); memcpy(b + 4, &hi, 2); b[6] = (uint8_t)(d->step ? d->step : 1); b[7] = (uint8_t)(d->step >> 8); n = 8; }
        else { const int16_t st = (int16_t)(d->step ? d->step : 1); memcpy(b, req == 0x82 ? &lo : req == 0x83 ? &hi : &st, 2); n = 2; }
    }
    if (s_slow) usleep(s_slow * 1000);
    t->status = n < 0 ? USB_TRANSFER_STATUS_STALL : USB_TRANSFER_STATUS_COMPLETED;
    t->actual_num_bytes = 8 + (n < 0 ? 0 : n);
    return enqueue(t);
}

static td_usb_spk_t s_last; static pthread_mutex_t s_last_m = PTHREAD_MUTEX_INITIALIZER; static _Atomic int s_nev;
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { CHECK(id == TD_EVT_USB_SPK && n == sizeof s_last); pthread_mutex_lock(&s_last_m); s_last = *(const td_usb_spk_t *)d; pthread_mutex_unlock(&s_last_m); s_nev++; return 0; }
static td_usb_spk_t last_ev(void) { pthread_mutex_lock(&s_last_m); const td_usb_spk_t e = s_last; pthread_mutex_unlock(&s_last_m); return e; }
#define s_ev (last_ev())                                    /* the newest event, as another thread left it */
static void msg(usb_host_client_event_msg_t m) { pthread_mutex_lock(&s_m); s_msg[s_nmsg++] = m; pthread_mutex_unlock(&s_m); }
static void plug(struct fake_dev *d, bool speaks)
{
    int n = s_nev; s_port = d; d->last = UINT32_MAX; d->muted = 1;
    msg((usb_host_client_event_msg_t){ .event = USB_HOST_CLIENT_EVENT_NEW_DEV, .new_dev.address = 5 });
    for (int i = 0; speaks ? s_nev == n : !d->open; i++) { CHECK(i < 8000); usleep(1000); }
}
static void unplug(struct fake_dev *d)
{
    pthread_mutex_lock(&s_m); d->gone = true; pthread_mutex_unlock(&s_m); s_port = NULL;
    msg((usb_host_client_event_msg_t){ .event = USB_HOST_CLIENT_EVENT_DEV_GONE, .dev_gone.dev_hdl = d });
    for (int i = 0; d->open; i++) { CHECK(i < 8000); usleep(1000); }
    usleep(5000); CHECK(s_allocs == 1);
}
/* a second of numbered samples in blocks of n */
static uint32_t s_no;
/* how loud it comes out at volume v, in dB: what the device's control does and what is done to the samples */
static double heard(struct fake_dev *d, int v, int ctl)
{
    static int16_t b[480 * 8]; for (int i = 0; i < 480 * 8; i++) b[i] = 20000;
    usb_spk_volume((uint8_t)v); for (int i = 0; i < 60; i++) CHECK(usb_spk_write(b, 480));
    CHECK(d->loud >= 0 && d->loud <= 20000);                            /* the samples are never made louder */
    return d->loud ? 20 * log10(d->loud / 20000.0) + (ctl < 0 ? 0 : d->at[ctl] / 256.0) : -999;
}
static bool say(int ch, int blocks, int n)
{
    int16_t *b = malloc((size_t)(ch * n) * 2); bool ok = true;
    for (int i = 0; i < blocks && ok; i++) { for (int f = 0; f < n; f++, s_no++) for (int c = 0; c < ch; c++) b[f * ch + c] = NUM(s_no, c); ok = usb_spk_write(b, (size_t)n); }
    free(b); return ok;
}

int main(void)
{
    test_descriptors();
    int16_t none[64] = { 0 }; cm_map_t m;
    CHECK(!usb_spk_start() && !usb_spk_selected());                     /* before anything */
    CHECK(usb_spk_init() == 0 && s_installs == 1);
    CHECK(!usb_spk_ready() && !usb_spk_start() && !usb_spk_write(none, 1));
    usb_spk_volume(127);
    usb_spk_select(true); CHECK(usb_spk_selected() && !usb_spk_start());

    static const struct { const uint8_t *cfg; usb_speed_t sp; int ch, by, set; double clock; uint32_t rate; const char *name; } k[] = {
        { k_old51, USB_SPEED_FULL, 6, 2, 2, 48000, 48000, "5.1" }, { k_fs44, USB_SPEED_FULL, 2, 3, 1, 44112, 44100, "stereo" },
        { k_hs71, USB_SPEED_HIGH, 8, 4, 1, 47985, 48000, "7.1" }, { k_hs10, USB_SPEED_HIGH, 10, 4, 1, 48020, 48000, "10 ch" } };
    for (int i = 0; i < 4; i++) {
        struct fake_dev d = { .cfg = k[i].cfg, .speed = k[i].sp, .ch = k[i].ch, .by = k[i].by, .set = k[i].set, .clock = k[i].clock };
        plug(&d, true);
        CHECK(s_ev.state == TD_USB_SPK_READY && s_ev.channels == k[i].ch && !strcmp(s_ev.name, "Test") && usb_spk_ready());
        CHECK(!usb_spk_running() && usb_spk_start() && usb_spk_running() && d.alt == k[i].set);
        char nm[16]; usb_spk_map(&m); cm_name(&m, nm, sizeof nm);
        CHECK(m.n == k[i].ch && !strcmp(nm, k[i].name) && usb_spk_rate() == k[i].rate);
        /* unmuted, and at 0 dB although it could go to +6 */
        CHECK(d.muted == (k[i].cfg == k_fs44) && d.level == (k[i].cfg == k_old51 ? 6 : k[i].cfg == k_fs44 ? 0 : 1) * 1000000);
        d.counting = true;
        CHECK(say(k[i].ch, 200, (int)usb_spk_rate() / 100));
        uint32_t q = usb_spk_queued_us(); CHECK(q > 15000 && q < 145000);
        CHECK(d.gaps == 0 && d.wrong == 0 && d.last != UINT32_MAX);
        /* it got as much as its own clock asked for, not ours */
        long f0 = d.frames, p0 = d.packets; CHECK(say(k[i].ch, 300, (int)usb_spk_rate() / 100));
        double per = (double)(d.frames - f0) / (double)(d.packets - p0) * (k[i].sp == USB_SPEED_HIGH ? 8000 : 1000);
        CHECK(fabs(per / k[i].clock - 1) < (k[i].clock == 48000 ? 1e-9 : 3e-4));
        /* run dry, then again: a gap of silence, nothing repeated */
        usleep(400000); long gaps = d.gaps; CHECK(gaps == 0 && say(k[i].ch, 50, 441)); CHECK(d.gaps == 0 && d.wrong == 0);
        usb_spk_stop(); CHECK(!d.alt && !d.claimed && s_allocs == 1 && !usb_spk_running() && !usb_spk_write(none, 1));
        d.last = UINT32_MAX;
        CHECK(usb_spk_start() && say(k[i].ch, 20, 480) && d.wrong == 0 && d.gaps == 0);
        if (i & 1) { usb_spk_select(false); CHECK(!d.claimed && !usb_spk_start()); usb_spk_select(true); unplug(&d); }
        else {                                                          /* pulled out in the middle of a song */
            unplug(&d); CHECK(s_ev.state == TD_USB_SPK_GONE && !usb_spk_ready() && !usb_spk_running() && usb_spk_selected());
            CHECK(!say(k[i].ch, 100, 480) && !usb_spk_start());
        }
    }
    /* turned down: half the range is 25 dB; silence at 0 */
    struct fake_dev v = { .cfg = k_old51, .speed = USB_SPEED_FULL, .ch = 6, .by = 2, .set = 2, .clock = 48000 };
    plug(&v, true); usb_spk_volume(0); CHECK(usb_spk_start()); v.counting = true; CHECK(say(6, 50, 480) && v.silent > 5000 && v.last == UINT32_MAX);
    v.counting = false; usb_spk_volume(127); usb_spk_stop();
    unplug(&v);
    /* the device's own volume does the most of it: one control, one a channel, none; coarse steps and a short range */
    static const struct { const uint8_t *cfg; int ch, by, set, ctl, step, lo; } q[] = {
        { k_old51, 6, 2, 2, 1, 0, 0 }, { k_old51, 6, 2, 2, 6, 3 * 256, 0 }, { k_hs71, 8, 4, 1, 0, 0, 0 }, { k_hs71, 8, 4, 1, 0, 256, -20 * 256 }, { k_fs44, 2, 3, 1, -1, 0, 0 } };
    for (int i = 0; i < 5; i++) {
        struct fake_dev d = { .cfg = q[i].cfg, .speed = q[i].cfg == k_hs71 ? USB_SPEED_HIGH : USB_SPEED_FULL, .ch = q[i].ch, .by = q[i].by, .set = q[i].set, .clock = 48000, .step = q[i].step, .lo = q[i].lo };
        plug(&d, true); CHECK(s_ev.vid == 0x1234 && s_ev.pid == 0x5678 && usb_spk_start());
        for (int k = 0; k < 6; k++) {
            const int vol = (int[]){ 127, 90, 64, 20, 98, 127 }[k]; const double want = (vol / 127.0 - 1) * 50, is = heard(&d, vol, q[i].ctl);
            if (fabs(is - want) > .15) { fprintf(stderr, "device %d volume %d: %.2f dB, not %.2f\n", i, vol, is, want); exit(1); }
            if (q[i].ctl > 0) for (int c = 1; c <= 6; c++) CHECK(d.at[c] == d.at[1]);
            /* all of it, as long as the range lasts, but for a step */
            if (q[i].ctl >= 0 && !q[i].lo) CHECK(d.loud > (q[i].step ? 14000 : 19900));
        }
        heard(&d, 0, q[i].ctl); CHECK(d.loud == 0);
        usb_spk_stop(); usb_spk_volume(64); CHECK(usb_spk_start()); CHECK(fabs(heard(&d, 64, q[i].ctl) + 24.8) < .15);      /* set while it was off */
        usb_spk_volume(127); unplug(&d);
    }
    v.gone = false; plug(&v, true);
    /* no memory part-way: nothing left behind, and it works the next time */
    for (int i = 1; i <= 4; i++) { s_refuse = i; CHECK(!usb_spk_start() && !v.claimed && s_allocs == 1); }
    s_refuse = 0; CHECK(usb_spk_start());
    v.mute_ctrl = true; usb_spk_stop(); CHECK(!v.claimed); unplug(&v);  /* it no longer answers */

    /* one that answers each question as late as it may: stopping it doesn't take minutes */
    struct fake_dev w = { .cfg = k_hs71, .speed = USB_SPEED_HIGH, .ch = 8, .by = 4, .set = 1, .clock = 48000 };
    plug(&w, true); s_slow = 700; struct timespec a0, a1; clock_gettime(CLOCK_MONOTONIC, &a0); usb_spk_start(); usb_spk_stop(); clock_gettime(CLOCK_MONOTONIC, &a1);
    CHECK(a1.tv_sec - a0.tv_sec < 9 && !w.claimed); s_slow = 0; unplug(&w);

    /* things that aren't for us make no sound and no message */
    int n = s_nev; struct fake_dev dk = { .cfg = k_disk, .speed = USB_SPEED_HIGH }; plug(&dk, false); usleep(20000); CHECK(s_nev == n && !usb_spk_ready()); unplug(&dk);

    /* the player writes while somebody pulls the plug, over and over */
    for (int i = 0; i < 25; i++) {
        struct fake_dev *r = calloc(1, sizeof *r); *r = (struct fake_dev){ .cfg = i & 1 ? k_hs71 : k_old51, .speed = i & 1 ? USB_SPEED_HIGH : USB_SPEED_FULL, .ch = i & 1 ? 8 : 6, .by = i & 1 ? 4 : 2, .set = i & 1 ? 1 : 2, .clock = 48000 };
        plug(r, true); CHECK(usb_spk_start());
        pthread_t t; pthread_create(&t, NULL, (void *(*)(void *))(void *)unplug, r);
        while (say(i & 1 ? 8 : 6, 1, 480)) {}
        usb_spk_start(); pthread_join(t, NULL); usb_spk_stop(); free(r);
    }
    fprintf(stderr, "test_usb_spk OK\n");
    return 0;
}
