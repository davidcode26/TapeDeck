#ifndef TD_NO_USB_SOUND                     /* see the header */
#include "audio/usb_mic.h"
#include "audio/usb_client.h"
#include "audio/usb_pcm.h"
#include "app/app_events.h"
#include "dsp/in_strip.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "usb_mic";

#define URBS     3
#define BUDGET_MS 2000                      /* for the requests of one start, or one change */
#define READ_MS   200                       /* a block that takes longer never comes */
#define QUEUE    (512 * 1024)               /* between the USB task and the reader: 0.1 s at the very most, usually seconds */

/* Everything about the device belongs to usb_task: it can be unplugged, and another plugged in, at any
 * moment. Others ask through s_want and wait on s_done. */
static uc_t s_u;
static usb_transfer_t *s_urb[URBS];
static _Atomic bool s_ready, s_want, s_on;
static int  s_inflight;
static bool s_claimed, s_stopping;
static ua_alt_t *s_alts;                    /* what the device can do; memory taken once and kept */
static int s_nalts;
static ua_alt_t s_alt;                      /* what it is doing, chosen at each start; stays while s_want is set */
static uint32_t s_rate;
static bool s_cooked;                           /* it has a mono or stereo setting; under s_lock */
static struct { bool raw; uint32_t max_rate; } s_req;     /* goes with s_want */
static bool s_hs;

/* The inputs. s_in is shared, under s_lock; what the device's controls can do belongs to usb_task. */
#define UNTOUCHED INT8_MIN
static usb_inputs_t s_in;
static SemaphoreHandle_t s_lock;
static _Atomic int8_t s_ask_gain[USB_INPUTS];   /* dB, or UNTOUCHED */
static _Atomic bool s_gains;                    /* one of them has changed */
static int8_t s_set_gain[USB_INPUTS];
static uc_vol_t s_vol[USB_INPUTS];
static ua_feature_t s_feat;
static uint8_t s_vol_first;                     /* the control of the first input: 1, or 0 if a lone one has only the master */
static ua_alt_t s_ctl;                          /* a setting with the control interface in it */
static in_strip_t s_strip;                      /* gains and meters any time, the rest the reader's */
static uint32_t s_mask;                         /* the picked ones, as usb_task chose the setting by */
static size_t s_frame;                      /* bytes */
static uint32_t s_pps, s_lost;
static SemaphoreHandle_t s_done;
static StreamBufferHandle_t s_queue;

/* the reader's side: between usb_mic_start and usb_mic_stop */
static up_t *s_up;
static uint8_t *s_raw;
static size_t s_block;                      /* raw: bytes on the wire in 10 ms, 0 = not that way */
static bool s_pack;                         /* 24 bits come in 4 bytes: the file does without the empty one */
static size_t s_raw_n, s_cooked_in;         /* the other way: bytes on the wire for one block of s_up's */
static int16_t *s_fifo;
static size_t s_fifo_n;
static bool s_auto = true;
static int  s_level = 5;

/* ---- streaming ---- */
static void isoc_cb(usb_transfer_t *t)
{
    s_inflight--;
    if (s_stopping || s_u.gone || t->status == USB_TRANSFER_STATUS_NO_DEVICE || t->status == USB_TRANSFER_STATUS_CANCELED) return;
    static const uint8_t zero[64];
    for (int i = 0; i < t->num_isoc_packets; i++) {
        const usb_isoc_packet_desc_t *p = &t->isoc_packet_desc[i];
        size_t n = 0;
        if (p->status == USB_TRANSFER_STATUS_COMPLETED) n = (size_t)p->actual_num_bytes / s_frame * s_frame;
        else {
            /* a packet that didn't make it becomes silence, so the recording keeps its time */
            s_lost++;
            size_t z = s_rate / s_pps * s_frame;
            if (xStreamBufferSpacesAvailable(s_queue) < z) continue;
            for (; z; z -= z < sizeof zero ? z : sizeof zero) xStreamBufferSend(s_queue, zero, z < sizeof zero ? z : sizeof zero, 0);
        }
        /* whole packets or nothing: half a frame would swap the channels */
        if (n && xStreamBufferSpacesAvailable(s_queue) >= n) xStreamBufferSend(s_queue, t->data_buffer + i * s_alt.mps, n, 0);
    }
    if (usb_host_transfer_submit(t) == ESP_OK) s_inflight++;
}

static void stream_off(void)
{
    s_on = false;
    uc_budget(&s_u, BUDGET_MS);
    if (s_inflight) {
        s_stopping = true;
        usb_host_endpoint_halt(s_u.dev, s_alt.ep);
        usb_host_endpoint_flush(s_u.dev, s_alt.ep);
        while (s_inflight) usb_host_client_handle_events(s_u.client, pdMS_TO_TICKS(10));
        if (!s_u.gone) usb_host_endpoint_clear(s_u.dev, s_alt.ep);
        s_stopping = false;
    }
    for (int i = 0; i < URBS; i++) { usb_host_transfer_free(s_urb[i]); s_urb[i] = NULL; }
    if (s_claimed) {
        usb_host_interface_release(s_u.client, s_u.dev, s_alt.iface);
        s_claimed = false;
        uc_control(&s_u, 0x01, 0x0B, 0, s_alt.iface, NULL, 0);           /* setting 0: no bandwidth used */
    }
}

static bool stream_on(void)
{
    /* about 5 ms (high speed) or 10 ms per transfer; the library's schedule holds 61 (micro)frames */
    int every = 1 << (s_alt.interval - 1), n = (s_hs ? 40 : 10) / every;
    if (n > 16384 / s_alt.mps) n = 16384 / s_alt.mps;
    if (n < 1) n = 1;
    s_pps = (s_hs ? 8000u : 1000u) / (unsigned)every;
    s_lost = 0;
    uc_budget(&s_u, BUDGET_MS);
    if (usb_host_interface_claim(s_u.client, s_u.dev, s_alt.iface, s_alt.alt) != ESP_OK) return false;
    s_claimed = true;
    if (s_alt.ver == 2 && !uc_set_rate(&s_u, &s_alt, s_rate)) goto fail;     /* 2.0: the clock, while nothing runs */
    if (uc_control(&s_u, 0x01, 0x0B, s_alt.alt, s_alt.iface, NULL, 0) < 0) goto fail;
    if (s_alt.ver == 1 && !uc_set_rate(&s_u, &s_alt, s_rate)) goto fail;     /* 1.0: the endpoint, once it exists */
    for (int i = 0; i < URBS; i++) {
        if (usb_host_transfer_alloc((size_t)n * s_alt.mps, n, &s_urb[i]) != ESP_OK) goto fail;
        usb_transfer_t *t = s_urb[i];
        t->device_handle = s_u.dev;
        t->bEndpointAddress = s_alt.ep;
        t->callback = isoc_cb;
        t->num_bytes = n * s_alt.mps;
        for (int k = 0; k < n; k++) t->isoc_packet_desc[k].num_bytes = s_alt.mps;
    }
    for (int i = 0; i < URBS; i++) {
        if (usb_host_transfer_submit(s_urb[i]) != ESP_OK) goto fail;
        s_inflight++;
    }
    s_on = true;
    return true;
fail:
    stream_off();
    return false;
}

static uint32_t all_of(uint8_t n) { return n >= 32 ? UINT32_MAX : (1u << n) - 1; }

/* what was asked for, as this device can do it */
static bool choose(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const uint32_t picked = s_in.picked;
    const bool every = picked == all_of(s_in.channels);
    xSemaphoreGive(s_lock);
    int i;
    uint32_t rate, max = s_req.max_rate;
    if (!s_req.raw) {
        if (every) { if (ua_choose(s_alts, s_nalts, s_hs, &i, &rate) != UA_OK) return false; }
        else if (__builtin_popcount(picked) > 2 || ua_choose_raw(s_alts, s_nalts, s_hs, 48000, &i, &rate) != UA_OK) return false;
    }
    /* nothing at or under the limit: then as slow as it goes */
    else while (ua_choose_raw(s_alts, s_nalts, s_hs, max, &i, &rate) != UA_OK) if ((max *= 2) > 384000) return false;
    s_alt = s_alts[i];
    s_rate = rate;
    s_mask = picked;
    s_frame = (size_t)s_alt.channels * s_alt.bytes;
    ESP_LOGI(TAG, "%u channel(s), %u bit, %lu Hz", s_alt.channels, s_alt.bits, (unsigned long)rate);
    return true;
}

/* ---- the inputs ---- */
static void inputs_open(const uint8_t *cfg, size_t len, const ua_alt_t *a, const char *name)
{
    const usb_device_desc_t *dd;
    usb_inputs_t in = { .channels = a->channels, .picked = all_of(a->channels), .linked = a->channels == 4 };
    snprintf(in.name, sizeof in.name, "%s", name);
    if (usb_host_get_device_descriptor(s_u.dev, &dd) == ESP_OK) { in.vid = dd->idVendor; in.pid = dd->idProduct; }
    s_ctl = *a;
    bool feat = ua_feature_in(cfg, len, a->ver, a->ac_iface, a->terminal, &s_feat);
    s_vol_first = feat && a->channels == 1 && !(s_feat.volume & 2) ? 0 : 1;
    for (int c = 0; c < USB_INPUTS; c++) {
        s_ask_gain[c] = s_set_gain[c] = UNTOUCHED;
        s_strip.gain[c] = IS_UNITY;
        int16_t v;
        /* the one for all together would move the others too */
        if (!feat || c >= in.channels || c + s_vol_first > 31 || !(s_feat.volume >> (c + s_vol_first) & 1)) continue;
        if (!uc_volume_range(&s_u, a, s_feat.unit, c + s_vol_first, &s_vol[c]) || !uc_volume_get(&s_u, a, s_feat.unit, c + s_vol_first, &v)) continue;
        in.own |= 1u << c;
        int db = (v + (v < 0 ? -128 : 128)) / 256;
        in.gain[c] = (int8_t)(db < USB_GAIN_MIN ? USB_GAIN_MIN : db > USB_GAIN_MAX ? USB_GAIN_MAX : db);
    }
    s_gains = false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_in = in;
    xSemaphoreGive(s_lock);
}

/* as much as the device's own control will do, which is before its converter; the deck does the rest */
static void gains_apply(void)
{
    uc_budget(&s_u, BUDGET_MS);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint32_t own = s_in.own;
    const int n = s_in.channels;
    const bool linked = s_in.linked;
    xSemaphoreGive(s_lock);
    /* linked, all controls must move by the same steps, or none does */
    bool alike = own == all_of((uint8_t)n);
    for (int c = 1; c < n && alike; c++) alike = !memcmp(&s_vol[c], &s_vol[0], sizeof s_vol[0]);
    for (int c = 0; c < n; c++) {
        const int8_t db = s_ask_gain[c];
        const int8_t key = linked ? (int8_t)(db + 71) : db;             /* the split between device and deck may differ */
        if (db == UNTOUCHED || key == s_set_gain[c]) continue;
        int want = db * 256, hw = 0;
        if (own >> c & 1) {
            const uc_vol_t *v = &s_vol[c];
            const int at = linked && !alike ? 0 : want;
            hw = at < v->lo ? v->lo : at > v->hi ? v->hi : v->lo + (at - v->lo) / v->step * v->step;
            if (!uc_volume_set(&s_u, &s_ctl, s_feat.unit, c + s_vol_first, (int16_t)hw)) {
                if (s_u.gone) return;
                ESP_LOGW(TAG, "input %d: its control doesn't answer", c + 1);
                own &= ~(1u << c);
                hw = 0;
                xSemaphoreTake(s_lock, portMAX_DELAY);
                s_in.own = own;
                xSemaphoreGive(s_lock);
                if (linked) { memset(s_set_gain, UNTOUCHED, sizeof s_set_gain); s_gains = true; return; }      /* then once more, without */
            }
        }
        s_strip.gain[c] = is_gain((want - hw) * 100 / 256);
        s_set_gain[c] = key;
    }
}

void usb_mic_inputs(usb_inputs_t *in)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *in = s_in;
    xSemaphoreGive(s_lock);
}

uint32_t usb_mic_picked(void) { usb_inputs_t in; usb_mic_inputs(&in); return in.picked; }

void usb_mic_pick(uint32_t mask)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    mask &= all_of(s_in.channels);
    if (mask) s_in.picked = mask;
    xSemaphoreGive(s_lock);
}

void usb_mic_input_gain(int ch, int db)
{
    if (db < USB_GAIN_MIN) db = USB_GAIN_MIN;
    if (db > USB_GAIN_MAX) db = USB_GAIN_MAX;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int c = 0; c < s_in.channels; c++) if (s_in.linked || c == ch) { s_in.gain[c] = (int8_t)db; s_ask_gain[c] = (int8_t)db; }
    xSemaphoreGive(s_lock);
    s_gains = true;
    usb_host_client_unblock(s_u.client);
}

void usb_mic_link(bool on)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_in.linked = on;
    for (int c = 0; on && c < s_in.channels; c++) s_ask_gain[c] = s_in.gain[c] = s_in.gain[0];
    xSemaphoreGive(s_lock);
    s_gains = true;
    usb_host_client_unblock(s_u.client);
}

uint16_t usb_mic_peak(int ch, bool *clipped) { return is_take(&s_strip, ch, clipped); }

/* ---- plugging in and out ---- */
static void device_open(uint8_t addr)
{
    if (usb_host_device_open(s_u.client, addr, &s_u.dev) != ESP_OK) { s_u.dev = NULL; return; }
    td_usb_mic_t ev = { .state = TD_USB_MIC_UNSUPPORTED };
    usb_device_info_t info;
    const usb_config_desc_t *cfg;
    ua_alt_t *alt = s_alts;
    if (usb_host_device_info(s_u.dev, &info) != ESP_OK || !(cfg = uc_config(&s_u))) goto no;
    uc_budget(&s_u, BUDGET_MS);
    uc_name(&s_u, ev.name, sizeof ev.name, "USB microphone");
    s_hs = info.speed == USB_SPEED_HIGH;
    const uint8_t *raw = (const uint8_t *)cfg;
    int n = ua_parse(raw, cfg->wTotalLength, alt, UC_ALTS);
    if (!n) {
        if (ua_parse_out(raw, cfg->wTotalLength, alt, 1)) return;       /* usb_spk.c has something to say about it */
        ev.state = TD_USB_NOT_A_MIC;
        goto no;
    }
    uc_ask_ranges(&s_u, cfg, alt, n);
    int best = 0;
    uint32_t rate;
    bool cooked = ua_choose(alt, n, s_hs, &best, &rate) == UA_OK;
    if (!cooked && ua_choose_raw(alt, n, s_hs, UINT32_MAX, &best, &rate) != UA_OK) goto no;
    s_nalts = n;
    int most = best;
    ua_choose_raw(alt, n, s_hs, UINT32_MAX, &most, &rate);          /* the setting with every input */
    inputs_open(raw, cfg->wTotalLength, &alt[most], ev.name);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_cooked = cooked;
    xSemaphoreGive(s_lock);
    ev.state = TD_USB_MIC_READY;
    ev.channels = alt[best].channels;
    ESP_LOGI(TAG, "%s: USB Audio %d.0, %s speed", ev.name, alt[best].ver, s_hs ? "high" : "full");
    for (int i = 0; i < n; i++) ESP_LOGI(TAG, "  setting %u: %u channel(s), %u bit in %u bytes, %u rates to %lu Hz", alt[i].alt, alt[i].channels,
                                         alt[i].bits, alt[i].bytes, alt[i].nrates, (unsigned long)(alt[i].nrates ? alt[i].rates[alt[i].nrates - 1] : alt[i].rate_max));
    s_ready = true;
    td_post(TD_EVT_USB_MIC, &ev, sizeof ev);
    return;
no:
    ESP_LOGW(TAG, "USB device not usable: %s", ev.name);
    td_post(TD_EVT_USB_MIC, &ev, sizeof ev);
    /* kept open: closing is what lets the library forget it, and that has to wait for the unplug */
}

static void device_close(void)
{
    stream_off();
    uc_close(&s_u);
    if (s_ready) {
        s_ready = false;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_in = (usb_inputs_t){ 0 };
        xSemaphoreGive(s_lock);
        td_usb_mic_t ev = { .state = TD_USB_MIC_GONE };
        td_post(TD_EVT_USB_MIC, &ev, sizeof ev);
    }
}

static void usb_task(void *arg)
{
    (void)arg;
    bool was = false;                       /* what s_want was when last acted on */
    for (;;) {
        /* while streaming, look in now and then for a stream that died */
        const bool now = s_gains || s_want != was;                  /* asked while a control request was waited for */
        usb_host_client_handle_events(s_u.client, now ? 0 : s_on ? pdMS_TO_TICKS(200) : portMAX_DELAY);
        if (s_u.gone) device_close();
        if (s_u.new_addr && !s_u.dev) { uint8_t a = s_u.new_addr; s_u.new_addr = 0; device_open(a); }
        if (atomic_exchange(&s_gains, false) && s_ready) gains_apply();
        bool want = s_want;
        if (want != was) {
            was = want;
            if (want) { if (s_ready && choose()) { xStreamBufferReset(s_queue); stream_on(); } }      /* nobody reads yet */
            else if (s_claimed) stream_off();
            xSemaphoreGive(s_done);
        } else if (s_on && !s_inflight && !s_u.gone) {
            ESP_LOGW(TAG, "the stream stopped: starting it again");
            stream_off();
            stream_on();
        }
    }
}

esp_err_t usb_mic_init(void)
{
    esp_err_t e = uc_install();
    if (e != ESP_OK || (e = uc_register(&s_u)) != ESP_OK) return e;
    s_queue = xStreamBufferCreateWithCaps(QUEUE, 1, MALLOC_CAP_SPIRAM);
    s_done = xSemaphoreCreateBinary();
    s_alts = heap_caps_malloc(UC_ALTS * sizeof *s_alts, MALLOC_CAP_SPIRAM);
    s_lock = xSemaphoreCreateMutex();
    if (!s_queue || !s_done || !s_alts || !s_lock) return ESP_ERR_NO_MEM;
    if (xTaskCreatePinnedToCoreWithCaps(usb_task, "usb_mic", 5120, NULL, 17, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) return ESP_ERR_NO_MEM;
    return ESP_OK;
}

bool usb_mic_ready(void) { return s_ready; }
bool usb_mic_raw_only(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool r = s_in.picked == all_of(s_in.channels) ? !s_cooked : __builtin_popcount(s_in.picked) > 2;
    xSemaphoreGive(s_lock);
    return r;
}

/* usb_task always answers, after 3 s at worst: uc_budget */
static void ask(bool want)
{
    s_want = want;
    usb_host_client_unblock(s_u.client);
    xSemaphoreTake(s_done, portMAX_DELAY);
}

void usb_mic_set_level(bool automatic, int level)
{
    s_auto = automatic;
    s_level = level;
    if (s_up) up_set_level(s_up, automatic, level);
}


esp_err_t usb_mic_start_raw(uint32_t max_rate, wav_fmt_t *fmt)
{
    if (!s_ready || s_want) return ESP_ERR_INVALID_STATE;
    s_req.raw = true;
    s_req.max_rate = max_rate;
    ask(true);
    if (s_on) {
        size_t block = s_rate / 100 * s_frame;
        s_raw = heap_caps_malloc(block, MALLOC_CAP_SPIRAM);
        if (s_raw) {
            s_pack = s_alt.bytes == 4 && s_alt.bits <= 24;
            is_begin(&s_strip, s_alt.channels, s_alt.bytes, s_mask);
            *fmt = (wav_fmt_t){ .rate = s_rate, .channels = s_strip.n, .bits = (uint8_t)(s_pack ? 24 : s_alt.bytes * 8) };
            s_raw_n = 0;
            s_block = block;
            return ESP_OK;
        }
    }
    ask(false);
    return ESP_FAIL;
}

/* up to n bytes, 0: nothing for 100 ms, or not enough of it since t0: a device mustn't hold up the reader by dripping */
static size_t more(uint8_t *to, size_t n, TickType_t t0)
{
    if (xTaskGetTickCount() - t0 > pdMS_TO_TICKS(READ_MS)) return 0;
    return xStreamBufferReceive(s_queue, to, n, pdMS_TO_TICKS(100));
}

esp_err_t usb_mic_read_raw(void *out)
{
    if (!s_block) return ESP_ERR_INVALID_STATE;
    const TickType_t t0 = xTaskGetTickCount();
    while (s_raw_n < s_block) {
        size_t n = more(s_raw + s_raw_n, s_block - s_raw_n, t0);
        if (!n) return ESP_FAIL;
        s_raw_n += n;
    }
    s_raw_n = 0;
    const size_t got = is_run(&s_strip, s_raw, s_block / s_frame);
    if (!s_pack) { memcpy(out, s_raw, got); return ESP_OK; }
    uint8_t *d = out;
    for (size_t i = 0; i < got; i += 4, d += 3) memcpy(d, s_raw + i + 1, 3);      /* the empty byte is the lowest */
    return ESP_OK;
}

esp_err_t usb_mic_start(void)
{
    if (!s_ready || s_want) return ESP_ERR_INVALID_STATE;
    s_req.raw = false;
    ask(true);
    const bool on = s_on;                   /* it can stop at any moment */
    if (on) is_begin(&s_strip, s_alt.channels, s_alt.bytes, s_mask);
    s_up = on ? up_create(s_strip.n, s_alt.bytes, s_rate) : NULL;
    s_cooked_in = s_up ? up_in_bytes(s_up) / (s_strip.n * s_alt.bytes) * s_frame : 0;
    s_raw = s_up ? heap_caps_malloc(s_cooked_in, MALLOC_CAP_SPIRAM) : NULL;
    s_fifo = heap_caps_malloc(2 * UP_MAX_OUT * 2 * sizeof *s_fifo, MALLOC_CAP_SPIRAM);
    s_raw_n = s_fifo_n = 0;
    if (s_raw && s_fifo) {
        up_set_level(s_up, s_auto, s_level);
        return ESP_OK;
    }
    ask(false);
    up_destroy(s_up);
    s_up = NULL;
    heap_caps_free(s_raw);
    heap_caps_free(s_fifo);
    s_raw = NULL;
    s_fifo = NULL;
    return ESP_FAIL;
}

void usb_mic_stop(void)
{
    if (!s_up && !s_block) return;
    ask(false);
    if (s_lost) ESP_LOGW(TAG, "%lu packets were lost", (unsigned long)s_lost);
    up_t *u = s_up;
    s_up = NULL;
    s_block = 0;
    up_destroy(u);
    heap_caps_free(s_raw);
    heap_caps_free(s_fifo);
    s_raw = NULL;
    s_fifo = NULL;
}

esp_err_t usb_mic_read(int16_t *out, size_t frames, bool *clipped)
{
    if (!s_up || frames > UP_MAX_OUT) return ESP_ERR_INVALID_STATE;
    const size_t need = s_cooked_in;
    const TickType_t t0 = xTaskGetTickCount();
    while (s_fifo_n < frames) {
        size_t n = more(s_raw + s_raw_n, need - s_raw_n, t0);
        if (!n) return ESP_FAIL;
        s_raw_n += n;
        if (s_raw_n < need) continue;
        s_raw_n = 0;
        is_run(&s_strip, s_raw, need / s_frame);
        s_fifo_n += up_process(s_up, s_raw, s_fifo + 2 * s_fifo_n, clipped);
    }
    memcpy(out, s_fifo, frames * 4);
    s_fifo_n -= frames;
    memmove(s_fifo, s_fifo + 2 * frames, s_fifo_n * 4);
    return ESP_OK;
}
#endif
