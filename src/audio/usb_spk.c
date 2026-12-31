#ifndef TD_NO_USB_SOUND                     /* see the header */
#include "audio/usb_spk.h"
#include "audio/usb_client.h"
#include "app/app_events.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include <limits.h>
#include <math.h>
#include <string.h>

static const char *TAG = "usb_spk";

#define URBS     4                          /* of 5 ms (high speed) or 8 ms: on their way to the speaker */
#define URB_MAX  16384
#define BUDGET_MS 2000                      /* for the requests of one start, or one change */
#define QUEUE    (48000 / 10 * CM_MAX * 2)  /* 100 ms of 32 channels at 48 kHz, or 8 at 192 */
#define CHUNK    96                         /* frames converted at a time */

/* As in usb_mic.c everything about the device belongs to spk_task. The player asks through s_want and
 * waits on s_done; samples go through s_queue, and nothing else is shared but the atomics. */
static uc_t s_u;
static usb_transfer_t *s_urb[URBS], *s_fb;
static _Atomic bool s_ready, s_want, s_on, s_selected;
static _Atomic uint8_t s_vol = 90;
static int  s_inflight;
static bool s_claimed, s_stopping, s_hs, s_filled;
static ua_alt_t *s_alts;                    /* taken once */
static ua_alt_t s_alt;                      /* the setting to play with: chosen when it is plugged in */
static ua_feature_t s_feat;
static bool s_has_feat;
static uint32_t s_rate, s_pps;
static size_t s_wire;                       /* bytes of a frame on the wire */
static uint32_t s_nominal, s_acc;           /* frames per packet, 16.16; what is left over from the last one */
static uint32_t s_per_packet;               /* … as the device last asked for */
static size_t s_most;                       /* frames that fit into a packet */
static float s_gain, s_soft;                /* on the samples: where it has got to, where it should be */
static struct {                             /* the device's own volume, in 1/256 dB */
    uint32_t ctl;                           /* the controls to move: bit 0 is all channels at once. 0: it has none */
    int lo, top, step, at;
} s_dev;
static uint8_t s_told;                      /* the volume both were last set for */
static int16_t s_tmp[CHUNK * CM_MAX];
static uint32_t s_dry;                      /* times the queue ran out */
static SemaphoreHandle_t s_done, s_lock;    /* s_lock: start, stop and select, from the player and the controller */
static StreamBufferHandle_t s_queue;

/* the player's side: set at start, before s_on is seen */
static cm_map_t s_map;
static size_t s_cap;                        /* bytes in the queue at most */
static uint32_t s_play_rate, s_wire_us;     /* s_wire_us: how long the transfers hold */

/* ---- streaming ---- */
/* n frames from the queue to the wire: 16 bits become the top ones of as many as the device takes */
static void fill(uint8_t *out, size_t n)
{
    const size_t ch = s_alt.channels, by = s_alt.bytes;
    const float want = s_soft, step = 1.0f / 480;                 /* the volume glides, 10 ms */
    const int32_t half = by < 4 ? 1 << (31 - 8 * by) : 0;
    while (n) {
        size_t k = n < CHUNK ? n : CHUNK, got = 0;
        /* after running dry, wait for 20 ms before going on: one gap instead of many */
        if (!s_filled) s_filled = xStreamBufferBytesAvailable(s_queue) >= s_cap / 5;
        if (s_filled) {
            got = xStreamBufferReceive(s_queue, s_tmp, k * ch * 2, 0) / (ch * 2);
            if (got < k) { s_filled = false; s_dry++; }
        }
        const int16_t *in = s_tmp;
        for (size_t f = 0; f < got; f++) {
            s_gain += (want - s_gain) * step;
            for (size_t c = 0; c < ch; c++, out += by) {
                int32_t v = (int32_t)(*in++ * s_gain * 65536.0f) + half;  /* the volume is never over 1: it fits */
                for (size_t b = 0; b < by; b++) out[b] = (uint8_t)((uint32_t)v >> (32 - 8 * (by - b)));
            }
        }
        memset(out, 0, (k - got) * ch * by);
        out += (k - got) * ch * by;
        n -= k;
    }
}

/* each packet as long as the device's clock wants it: 44.1 kHz is nine of 44 frames and one of 45 */
static void load(usb_transfer_t *t)
{
    size_t total = 0;
    for (int i = 0; i < t->num_isoc_packets; i++) {
        s_acc += s_per_packet;
        size_t n = s_acc >> 16;
        s_acc &= 0xFFFF;
        if (n > s_most) n = s_most;
        t->isoc_packet_desc[i].num_bytes = (int)(n * s_wire);
        total += n;
    }
    t->num_bytes = (int)(total * s_wire);
    fill(t->data_buffer, total);
}

static bool ended(const usb_transfer_t *t)
{
    s_inflight--;
    return s_stopping || s_u.gone || t->status == USB_TRANSFER_STATUS_NO_DEVICE || t->status == USB_TRANSFER_STATUS_CANCELED;
}

static void out_cb(usb_transfer_t *t)
{
    if (ended(t)) return;
    load(t);
    if (usb_host_transfer_submit(t) == ESP_OK) s_inflight++;
}

static void fb_cb(usb_transfer_t *t)
{
    if (ended(t)) return;
    const uint32_t every = 1u << (s_alt.interval - 1), nominal = s_nominal / every;
    for (int i = 0; i < t->num_isoc_packets; i++) {
        const usb_isoc_packet_desc_t *p = &t->isoc_packet_desc[i];
        uint32_t v = p->status == USB_TRANSFER_STATUS_COMPLETED ? ua_feedback(t->data_buffer + i * s_alt.fb_mps, (size_t)p->actual_num_bytes, nominal) : 0;
        if (v) s_per_packet = v * every;
    }
    if (usb_host_transfer_submit(t) == ESP_OK) s_inflight++;
}

static void quiet(uint8_t ep, bool halt)
{
    if (!ep) return;
    if (!halt) { usb_host_endpoint_clear(s_u.dev, ep); return; }
    usb_host_endpoint_halt(s_u.dev, ep);
    usb_host_endpoint_flush(s_u.dev, ep);
}

static void stream_off(void)
{
    s_on = false;
    uc_budget(&s_u, BUDGET_MS);
    if (s_inflight) {
        s_stopping = true;
        quiet(s_alt.ep, true);
        quiet(s_fb ? s_alt.fb_ep : 0, true);
        while (s_inflight) usb_host_client_handle_events(s_u.client, pdMS_TO_TICKS(10));
        if (!s_u.gone) { quiet(s_alt.ep, false); quiet(s_fb ? s_alt.fb_ep : 0, false); }
        s_stopping = false;
    }
    for (int i = 0; i < URBS; i++) { usb_host_transfer_free(s_urb[i]); s_urb[i] = NULL; }
    usb_host_transfer_free(s_fb);
    s_fb = NULL;
    if (s_claimed) {
        usb_host_interface_release(s_u.client, s_u.dev, s_alt.iface);
        s_claimed = false;
        uc_control(&s_u, 0x01, 0x0B, 0, s_alt.iface, NULL, 0);           /* setting 0: no bandwidth used */
    }
}

/* Everything on the device to 0 dB (nothing is made louder than it is) and unmuted: some start muted. Then
 * set_volume() moves the control for all channels, or else the ones of each channel together. */
static void open_up(void)
{
    s_dev.ctl = 0;
    if (!s_has_feat) return;
    const uint16_t idx = (uint16_t)(s_feat.unit << 8 | s_alt.ac_iface);
    const uint32_t each = s_alt.channels < 31 ? (2u << s_alt.channels) - 2 : 0;
    uint32_t good = 0;
    int lo = INT_MIN, top = INT_MAX, step = 1;                          /* what they can all do */
    for (int c = 0; c <= s_alt.channels && c < 32; c++) {
        uint8_t zero = 0;
        uc_vol_t v;
        if ((s_feat.volume >> c & 1) && uc_volume_range(&s_u, &s_alt, s_feat.unit, c, &v)) {
            const int up = v.hi > 0 && v.lo <= 0 ? 0 : v.hi;
            if (uc_volume_set(&s_u, &s_alt, s_feat.unit, c, (int16_t)up) && !(good & 1)) {
                good |= 1u << c;
                if (v.lo > lo) lo = v.lo;
                if (up < top) top = up;
                if (v.step > step) step = v.step;
            }
        }
        if (s_feat.mute >> c & 1) uc_control(&s_u, 0x21, 1, (uint16_t)(0x0100 | c), idx, &zero, 1);
    }
    if (good & 1) s_dev.ctl = 1;
    else if (each && good == each) s_dev.ctl = each;                    /* some only: they would drift apart */
    if (lo >= top) s_dev.ctl = 0;
    s_dev.lo = lo; s_dev.top = s_dev.at = top; s_dev.step = step;
}

/* 50 dB of range, as the board's codec. The device goes to the step at or above it, the samples do the rest. */
static void set_volume(void)
{
    const uint8_t v = s_told = s_vol;
    const int down = (127 - v) * 50 * 256 / 127;
    int rest = -down;
    if (s_dev.ctl) {
        const int want = s_dev.top - down;
        int at = want <= s_dev.lo ? s_dev.lo : s_dev.lo + (want - s_dev.lo + s_dev.step - 1) / s_dev.step * s_dev.step;
        if (at > s_dev.top) at = s_dev.top;
        for (int c = 0; at != s_dev.at && c <= s_alt.channels && c < 32; c++)
            if ((s_dev.ctl >> c & 1) && !uc_volume_set(&s_u, &s_alt, s_feat.unit, c, (int16_t)at)) ESP_LOGW(TAG, "it didn't take the volume");
        s_dev.at = at;
        rest = want - at;
    }
    s_soft = v ? powf(10, (float)rest / 256 / 20) : 0;
}

static bool stream_on(void)
{
    const int every = 1 << (s_alt.interval - 1);
    s_pps = (s_hs ? 8000u : 1000u) / (unsigned)every;
    s_nominal = (uint32_t)(((uint64_t)s_rate << 16) / s_pps);
    s_per_packet = s_nominal;
    s_acc = s_dry = 0;
    s_filled = false;
    s_most = s_alt.mps / s_wire;
    if (s_most > s_rate / s_pps + 2) s_most = s_rate / s_pps + 2;
    uc_budget(&s_u, BUDGET_MS);
    int n = (s_hs ? 40 : 8) / every;
    if (n > (int)(URB_MAX / (s_most * s_wire))) n = (int)(URB_MAX / (s_most * s_wire));
    if (n < 1) n = 1;
    if (usb_host_interface_claim(s_u.client, s_u.dev, s_alt.iface, s_alt.alt) != ESP_OK) return false;
    s_claimed = true;
    if (s_alt.ver == 2 && !uc_set_rate(&s_u, &s_alt, s_rate)) goto fail;     /* 2.0: the clock, while nothing runs */
    if (uc_control(&s_u, 0x01, 0x0B, s_alt.alt, s_alt.iface, NULL, 0) < 0) goto fail;
    if (s_alt.ver == 1 && !uc_set_rate(&s_u, &s_alt, s_rate)) goto fail;     /* 1.0: the endpoint, once it exists */
    open_up();
    set_volume();
    s_gain = s_soft;
    for (int i = 0; i < URBS; i++) {
        if (usb_host_transfer_alloc((size_t)n * s_most * s_wire, n, &s_urb[i]) != ESP_OK) goto fail;
        s_urb[i]->device_handle = s_u.dev;
        s_urb[i]->bEndpointAddress = s_alt.ep;
        s_urb[i]->callback = out_cb;
    }
    if (s_alt.async && s_alt.fb_ep && s_alt.fb_interval <= 6 && s_alt.fb_mps >= 3 && s_alt.fb_mps <= 64) {
        int k = 32 >> (s_alt.fb_interval - 1);
        if (k > 8) k = 8;
        if (usb_host_transfer_alloc((size_t)k * s_alt.fb_mps, k, &s_fb) != ESP_OK) goto fail;
        s_fb->device_handle = s_u.dev;
        s_fb->bEndpointAddress = s_alt.fb_ep;
        s_fb->callback = fb_cb;
        s_fb->num_bytes = k * s_alt.fb_mps;
        for (int i = 0; i < k; i++) s_fb->isoc_packet_desc[i].num_bytes = s_alt.fb_mps;
        if (usb_host_transfer_submit(s_fb) != ESP_OK) goto fail;
        s_inflight++;
    }
    s_wire_us = (uint32_t)((URBS * 2 - 1) * n) * 500000 / s_pps;           /* the one going out is half gone */
    for (int i = 0; i < URBS; i++) {
        load(s_urb[i]);
        if (usb_host_transfer_submit(s_urb[i]) != ESP_OK) goto fail;
        s_inflight++;
    }
    s_on = true;
    return true;
fail:
    ESP_LOGE(TAG, "it didn't start");
    stream_off();
    return false;
}

/* ---- plugging in and out ---- */
static void device_open(uint8_t addr)
{
    if (usb_host_device_open(s_u.client, addr, &s_u.dev) != ESP_OK) { s_u.dev = NULL; return; }
    usb_device_info_t info;
    const usb_config_desc_t *cfg;
    if (usb_host_device_info(s_u.dev, &info) != ESP_OK || !(cfg = uc_config(&s_u))) return;
    uc_budget(&s_u, BUDGET_MS);
    const uint8_t *raw = (const uint8_t *)cfg;
    s_hs = info.speed == USB_SPEED_HIGH;
    int n = ua_parse_out(raw, cfg->wTotalLength, s_alts, UC_ALTS), best;
    if (!n) return;                         /* a microphone, or usb_mic.c says that it's neither */
    td_usb_spk_t ev = { .state = TD_USB_SPK_UNSUPPORTED };
    uc_name(&s_u, ev.name, sizeof ev.name, "USB speaker");
    uc_ask_ranges(&s_u, cfg, s_alts, n);
    for (int i = 0; i < n; i++) ESP_LOGI(TAG, "  setting %u: %u channel(s) (%lx), %u bit, %u bytes a packet, %s", s_alts[i].alt, s_alts[i].channels, (unsigned long)s_alts[i].mask,
                                         s_alts[i].bits, s_alts[i].mps, !s_alts[i].async ? "our clock" : s_alts[i].fb_ep ? "its clock" : "its clock, unsaid");
    if (ua_choose_out(s_alts, n, s_hs, uc_out_mps(), &best, &s_rate) == UA_OK) {
        s_alt = s_alts[best];
        s_wire = (size_t)s_alt.channels * s_alt.bytes;
        s_has_feat = ua_feature(raw, cfg->wTotalLength, s_alt.ver, s_alt.ac_iface, s_alt.terminal, &s_feat);

        ev.state = TD_USB_SPK_READY;
        ev.channels = s_alt.channels;
        const usb_device_desc_t *dd;
        if (usb_host_get_device_descriptor(s_u.dev, &dd) == ESP_OK) { ev.vid = dd->idVendor; ev.pid = dd->idProduct; }
        ESP_LOGI(TAG, "%s: USB Audio %u.0, %s speed, %u channel(s), %u bit, %lu Hz", ev.name, s_alt.ver, s_hs ? "high" : "full", s_alt.channels, s_alt.bits, (unsigned long)s_rate);
        s_ready = true;
    }
    td_post(TD_EVT_USB_SPK, &ev, sizeof ev);
}

static void device_close(void)
{
    stream_off();
    uc_close(&s_u);
    if (!s_ready) return;
    s_ready = false;
    td_usb_spk_t ev = { .state = TD_USB_SPK_GONE };
    td_post(TD_EVT_USB_SPK, &ev, sizeof ev);
}

static void spk_task(void *arg)
{
    (void)arg;
    bool was = false;
    for (;;) {
        usb_host_client_handle_events(s_u.client, s_on ? pdMS_TO_TICKS(200) : portMAX_DELAY);
        if (s_u.gone) device_close();
        if (s_u.new_addr && !s_u.dev) { uint8_t a = s_u.new_addr; s_u.new_addr = 0; device_open(a); }
        bool want = s_want;
        if (want != was) {
            was = want;
            if (want) {
                if (s_ready) {              /* nobody writes yet */
                    cm_from_mask(&s_map, s_alt.channels, s_alt.mask);
                    s_play_rate = s_rate;
                    s_cap = s_rate / 10 * s_alt.channels * 2;
                    if (s_cap > QUEUE) s_cap = QUEUE / (s_alt.channels * 2u) * (s_alt.channels * 2u);
                    xStreamBufferReset(s_queue);
                    stream_on();
                }
            } else {
                stream_off();
                if (s_dry > 1) ESP_LOGW(TAG, "the queue ran dry %lu times", (unsigned long)s_dry);
            }
            xSemaphoreGive(s_done);
        } else if (s_on && !s_inflight && !s_u.gone) {
            ESP_LOGW(TAG, "the stream stopped");
            stream_off();                   /* the player starts it again */
        } else if (s_on && s_vol != s_told) { uc_budget(&s_u, BUDGET_MS); set_volume(); }
    }
}

esp_err_t usb_spk_init(void)
{
    esp_err_t e = uc_install();
    if (e != ESP_OK || (e = uc_register(&s_u)) != ESP_OK) return e;
    s_queue = xStreamBufferCreateWithCaps(QUEUE, 1, MALLOC_CAP_SPIRAM);
    s_done = xSemaphoreCreateBinary();
    s_lock = xSemaphoreCreateMutex();
    s_alts = heap_caps_malloc(UC_ALTS * sizeof *s_alts, MALLOC_CAP_SPIRAM);
    if (!s_queue || !s_done || !s_lock || !s_alts) return ESP_ERR_NO_MEM;
    return xTaskCreatePinnedToCoreWithCaps(spk_task, "usb_spk", 5120, NULL, 17, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

/* ---- for the player and the controller ---- */
bool     usb_spk_ready(void) { return s_ready; }

bool     usb_spk_selected(void) { return s_selected; }
bool     usb_spk_running(void) { return s_on; }
uint32_t usb_spk_rate(void) { return s_play_rate; }
void     usb_spk_map(cm_map_t *m) { *m = s_map; }
void     usb_spk_volume(uint8_t v)
{
    s_vol = v > 127 ? 127 : v;
    if (s_on) usb_host_client_unblock(s_u.client);
}

/* spk_task always answers, after 3 s at worst: uc_budget */
static void ask(bool want)
{
    s_want = want;
    usb_host_client_unblock(s_u.client);
    xSemaphoreTake(s_done, portMAX_DELAY);
}

bool usb_spk_start(void)
{
    if (!s_lock) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_selected && !s_on) {
        if (s_want) ask(false);             /* it was unplugged in the middle, or stopped */
        if (s_ready) ask(true);
    }
    bool ok = s_on;
    xSemaphoreGive(s_lock);
    return ok;
}

void usb_spk_stop(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_want) ask(false);
    xSemaphoreGive(s_lock);
}

void usb_spk_select(bool on)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_selected = on;
    if (!on && s_want) ask(false);
    xSemaphoreGive(s_lock);
}

bool usb_spk_write(const int16_t *pcm, size_t frames)
{
    if (!s_on) return false;
    const uint8_t *p = (const uint8_t *)pcm;
    const size_t fb = (size_t)s_map.n * 2;
    const TickType_t t0 = xTaskGetTickCount();
    for (size_t n = frames * fb; n;) {
        if (!s_on) return false;
        size_t in = xStreamBufferBytesAvailable(s_queue), k = in < s_cap ? (s_cap - in) / fb * fb : 0;      /* whole frames */
        if (k > n) k = n;
        if (!k) {
            if (xTaskGetTickCount() - t0 > pdMS_TO_TICKS(1000)) return false;
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        k = xStreamBufferSend(s_queue, p, k, 0);
        p += k;
        n -= k;
    }
    return true;
}

uint32_t usb_spk_queued_us(void)
{
    if (!s_on || !s_map.n) return 0;
    /* in the queue, and in the transfers after it */
    return (uint32_t)((uint64_t)xStreamBufferBytesAvailable(s_queue) * 1000000 / (s_map.n * 2u) / s_play_rate) + s_wire_us;
}
#endif
