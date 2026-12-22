#include "audio/usb_mic.h"
#include "audio/usb_audio.h"
#include "audio/usb_pcm.h"
#include "app/app_events.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "usb/usb_host.h"
#include <string.h>

static const char *TAG = "usb_mic";

#define URBS     3
#define CTRL_MAX 256
#define QUEUE    (512 * 1024)               /* between the USB task and the reader: 0.1 s at the very most, usually seconds */
#define ALTS     24

/* Everything about the device belongs to usb_task: it can be unplugged, and another plugged in, at any
 * moment. Others ask through s_want and wait on s_done. */
static usb_host_client_handle_t s_client;
static usb_device_handle_t s_dev;
static usb_transfer_t *s_ctrl, *s_urb[URBS];
static _Atomic bool s_ctrl_done = true;
static _Atomic uint8_t s_new_addr;
static _Atomic bool s_gone, s_ready, s_want, s_on;
static int  s_inflight;
static bool s_claimed, s_stopping;
static ua_alt_t *s_alts;                    /* what the device can do; memory taken once and kept */
static int s_nalts;
static ua_alt_t s_alt;                      /* what it is doing, chosen at each start; stays while s_want is set */
static uint32_t s_rate;
static _Atomic bool s_raw_only;
static struct { bool raw; uint32_t max_rate; } s_req;     /* goes with s_want */
static bool s_hs;
static size_t s_frame;                      /* bytes */
static uint32_t s_pps, s_lost;
static SemaphoreHandle_t s_done;
static StreamBufferHandle_t s_queue;

/* the reader's side: between usb_mic_start and usb_mic_stop */
static up_t *s_up;
static uint8_t *s_raw;
static size_t s_block;                      /* raw: bytes on the wire in 10 ms, 0 = not that way */
static bool s_pack;                         /* 24 bits come in 4 bytes: the file does without the empty one */
static size_t s_raw_n;
static int16_t *s_fifo;
static size_t s_fifo_n;
static bool s_auto = true;
static int  s_level = 5;

/* ---- control requests: only from usb_task's own loop, never from a callback ---- */
static void ctrl_cb(usb_transfer_t *t) { (void)t; s_ctrl_done = true; }

/* bytes answered, or -1 */
static int control(uint8_t type, uint8_t req, uint16_t value, uint16_t index, void *data, uint16_t len)
{
    if (len > CTRL_MAX || s_gone || !s_ctrl_done) return -1;      /* !done: one the device never answered */
    usb_setup_packet_t *p = (usb_setup_packet_t *)s_ctrl->data_buffer;
    *p = (usb_setup_packet_t){ .bmRequestType = type, .bRequest = req, .wValue = value, .wIndex = index, .wLength = len };
    bool in = type & 0x80;
    if (!in && len) memcpy(s_ctrl->data_buffer + sizeof *p, data, len);
    s_ctrl->num_bytes = (int)sizeof *p + len;
    s_ctrl->device_handle = s_dev;
    s_ctrl->bEndpointAddress = 0;
    s_ctrl->callback = ctrl_cb;
    s_ctrl_done = false;
    if (usb_host_transfer_submit_control(s_client, s_ctrl) != ESP_OK) { s_ctrl_done = true; return -1; }
    const TickType_t t0 = xTaskGetTickCount();
    while (!s_ctrl_done) {
        usb_host_client_handle_events(s_client, pdMS_TO_TICKS(10));
        /* the library can't cancel a control request: leave it, unplugging ends it */
        if (!s_ctrl_done && xTaskGetTickCount() - t0 > pdMS_TO_TICKS(1000)) { ESP_LOGE(TAG, "no answer to request %02x %02x", type, req); return -1; }
    }
    if (s_ctrl->status != USB_TRANSFER_STATUS_COMPLETED) return -1;
    int n = s_ctrl->actual_num_bytes - (int)sizeof *p;
    if (n < 0) n = 0;
    if (n > len) n = len;
    if (in) memcpy(data, s_ctrl->data_buffer + sizeof *p, (size_t)n);
    return n;
}

#define CLOCK_IDX(a, id) ((uint16_t)((id) << 8 | (a)->ac_iface))
#define CUR   1
#define RANGE 2

static bool set_rate(const ua_alt_t *a, uint32_t rate)
{
    uint8_t v[4] = { (uint8_t)rate, (uint8_t)(rate >> 8), (uint8_t)(rate >> 16), (uint8_t)(rate >> 24) }, r[4] = { 0 };
    if (a->ver == 1) {
        if (!a->rate_ctl) return true;      /* it has only the one */
        control(0x22, CUR, 0x0100, a->ep, v, 3);
        if (control(0xA2, 0x81, 0x0100, a->ep, r, 3) != 3) return true;      /* many can't say */
    } else {
        control(0x21, CUR, 0x0100, CLOCK_IDX(a, a->clock), v, 4);
        if (control(0xA1, CUR, 0x0100, CLOCK_IDX(a, a->clock), r, 4) != 4) return true;
    }
    uint32_t got = r[0] | r[1] << 8 | r[2] << 16 | (uint32_t)r[3] << 24;
    if (got != rate) ESP_LOGE(TAG, "asked for %lu Hz, it runs at %lu", (unsigned long)rate, (unsigned long)got);
    return got == rate;
}

/* ---- streaming ---- */
static void isoc_cb(usb_transfer_t *t)
{
    s_inflight--;
    if (s_stopping || s_gone || t->status == USB_TRANSFER_STATUS_NO_DEVICE || t->status == USB_TRANSFER_STATUS_CANCELED) return;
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
    if (s_inflight) {
        s_stopping = true;
        usb_host_endpoint_halt(s_dev, s_alt.ep);
        usb_host_endpoint_flush(s_dev, s_alt.ep);
        while (s_inflight) usb_host_client_handle_events(s_client, pdMS_TO_TICKS(10));
        if (!s_gone) usb_host_endpoint_clear(s_dev, s_alt.ep);
        s_stopping = false;
    }
    for (int i = 0; i < URBS; i++) { usb_host_transfer_free(s_urb[i]); s_urb[i] = NULL; }
    if (s_claimed) {
        usb_host_interface_release(s_client, s_dev, s_alt.iface);
        s_claimed = false;
        control(0x01, 0x0B, 0, s_alt.iface, NULL, 0);           /* setting 0: no bandwidth used */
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
    if (usb_host_interface_claim(s_client, s_dev, s_alt.iface, s_alt.alt) != ESP_OK) return false;
    s_claimed = true;
    if (s_alt.ver == 2 && !set_rate(&s_alt, s_rate)) goto fail;     /* 2.0: the clock, while nothing runs */
    if (control(0x01, 0x0B, s_alt.alt, s_alt.iface, NULL, 0) < 0) goto fail;
    if (s_alt.ver == 1 && !set_rate(&s_alt, s_rate)) goto fail;     /* 1.0: the endpoint, once it exists */
    for (int i = 0; i < URBS; i++) {
        if (usb_host_transfer_alloc((size_t)n * s_alt.mps, n, &s_urb[i]) != ESP_OK) goto fail;
        usb_transfer_t *t = s_urb[i];
        t->device_handle = s_dev;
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

/* what was asked for, as this device can do it */
static bool choose(void)
{
    int i;
    uint32_t rate, max = s_req.max_rate;
    if (!s_req.raw) { if (ua_choose(s_alts, s_nalts, s_hs, &i, &rate) != UA_OK) return false; }
    /* nothing at or under the limit: then as slow as it goes */
    else while (ua_choose_raw(s_alts, s_nalts, s_hs, max, &i, &rate) != UA_OK) if ((max *= 2) > 384000) return false;
    s_alt = s_alts[i];
    s_rate = rate;
    s_frame = (size_t)s_alt.channels * s_alt.bytes;
    ESP_LOGI(TAG, "%u channel(s), %u bit, %lu Hz", s_alt.channels, s_alt.bits, (unsigned long)rate);
    return true;
}

/* ---- plugging in and out ---- */
static void name_of(const usb_str_desc_t *d, char *out, size_t n)
{
    size_t k = 0;
    for (int i = 0; d && i < (d->bLength - 2) / 2 && k + 1 < n; i++) out[k++] = d->wData[i] >= 32 && d->wData[i] < 127 ? (char)d->wData[i] : '?';
    out[k] = 0;
    if (!k) snprintf(out, n, "USB microphone");
}

static void device_open(uint8_t addr)
{
    if (usb_host_device_open(s_client, addr, &s_dev) != ESP_OK) { s_dev = NULL; return; }
    td_usb_mic_t ev = { .state = TD_USB_MIC_UNSUPPORTED };
    usb_device_info_t info;
    const usb_config_desc_t *cfg;
    ua_alt_t *alt = s_alts;
    if (usb_host_device_info(s_dev, &info) != ESP_OK || usb_host_get_active_config_descriptor(s_dev, &cfg) != ESP_OK) goto no;
    name_of(info.str_desc_product, ev.name, sizeof ev.name);
    s_hs = info.speed == USB_SPEED_HIGH;
    const uint8_t *raw = (const uint8_t *)cfg;
    int n = ua_parse(raw, cfg->wTotalLength, alt, ALTS);
    if (!n) { ev.state = TD_USB_NOT_A_MIC; goto no; }
    uint8_t asked = 0, buf[2 + 12 * 20];
    int got = 0;
    for (int i = 0; i < n; i++) {
        ua_alt_t *a = &alt[i];
        if (a->ver != 2) continue;
        uint8_t pin;
        if (a->selector && control(0xA1, CUR, 0x0100, CLOCK_IDX(a, a->selector), &pin, 1) == 1) {
            uint8_t c = ua_selector_pin(raw, cfg->wTotalLength, a->ac_iface, a->selector, pin);
            if (c) a->clock = c;
        }
        if (!a->clock) continue;
        if (a->clock != asked) { got = control(0xA1, RANGE, 0x0100, CLOCK_IDX(a, a->clock), buf, sizeof buf); asked = a->clock; }
        if (got > 0) ua_add_ranges(a, buf, (size_t)got);
    }
    int best = 0;
    uint32_t rate;
    bool cooked = ua_choose(alt, n, s_hs, &best, &rate) == UA_OK;
    if (!cooked && ua_choose_raw(alt, n, s_hs, UINT32_MAX, &best, &rate) != UA_OK) goto no;
    s_nalts = n;
    s_raw_only = !cooked;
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
    while (!s_ctrl_done) usb_host_client_handle_events(s_client, pdMS_TO_TICKS(10));
    usb_host_device_close(s_client, s_dev);
    s_dev = NULL;
    s_gone = false;
    if (s_ready) {
        s_ready = false;
        td_usb_mic_t ev = { .state = TD_USB_MIC_GONE };
        td_post(TD_EVT_USB_MIC, &ev, sizeof ev);
    }
}

static void client_cb(const usb_host_client_event_msg_t *m, void *arg)
{
    (void)arg;
    if (m->event == USB_HOST_CLIENT_EVENT_NEW_DEV) s_new_addr = m->new_dev.address;
    if (m->event == USB_HOST_CLIENT_EVENT_DEV_GONE && m->dev_gone.dev_hdl == s_dev) s_gone = true;
}

static void lib_task(void *arg)
{
    (void)arg;
    for (;;) { uint32_t f; usb_host_lib_handle_events(portMAX_DELAY, &f); }
}

static void usb_task(void *arg)
{
    (void)arg;
    bool was = false;                       /* what s_want was when last acted on */
    for (;;) {
        /* while streaming, look in now and then for a stream that died */
        usb_host_client_handle_events(s_client, s_on ? pdMS_TO_TICKS(200) : portMAX_DELAY);
        if (s_gone) device_close();
        if (s_new_addr && !s_dev) { uint8_t a = s_new_addr; s_new_addr = 0; device_open(a); }
        bool want = s_want;
        if (want != was) {
            was = want;
            if (want) { if (s_ready && choose()) { xStreamBufferReset(s_queue); stream_on(); } }      /* nobody reads yet */
            else if (s_claimed) stream_off();
            xSemaphoreGive(s_done);
        } else if (s_on && !s_inflight && !s_gone) {
            ESP_LOGW(TAG, "the stream stopped: starting it again");
            stream_off();
            stream_on();
        }
    }
}

esp_err_t usb_mic_init(void)
{
    const usb_host_config_t hc = { .intr_flags = 0 };
    esp_err_t e = usb_host_install(&hc);
    if (e != ESP_OK) { ESP_LOGE(TAG, "USB host: %d", (int)e); return e; }
    const usb_host_client_config_t cc = { .is_synchronous = false, .max_num_event_msg = 8, .async = { .client_event_callback = client_cb } };
    if ((e = usb_host_client_register(&cc, &s_client)) != ESP_OK) return e;
    if ((e = usb_host_transfer_alloc(sizeof(usb_setup_packet_t) + CTRL_MAX, 0, &s_ctrl)) != ESP_OK) return e;
    s_queue = xStreamBufferCreateWithCaps(QUEUE, 1, MALLOC_CAP_SPIRAM);
    s_done = xSemaphoreCreateBinary();
    s_alts = heap_caps_malloc(ALTS * sizeof *s_alts, MALLOC_CAP_SPIRAM);
    if (!s_queue || !s_done || !s_alts) return ESP_ERR_NO_MEM;
    if (xTaskCreatePinnedToCore(lib_task, "usb_lib", 4096, NULL, 10, NULL, 0) != pdPASS
        || xTaskCreatePinnedToCore(usb_task, "usb_mic", 5120, NULL, 17, NULL, 0) != pdPASS) return ESP_ERR_NO_MEM;
    return ESP_OK;
}

bool usb_mic_ready(void) { return s_ready; }
bool usb_mic_raw_only(void) { return s_ready && s_raw_only; }

/* usb_task always answers: control requests give up after a second each */
static void ask(bool want)
{
    s_want = want;
    usb_host_client_unblock(s_client);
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
            *fmt = (wav_fmt_t){ .rate = s_rate, .channels = s_alt.channels, .bits = (uint8_t)(s_pack ? 24 : s_alt.bytes * 8) };
            s_raw_n = 0;
            s_block = block;
            return ESP_OK;
        }
    }
    ask(false);
    return ESP_FAIL;
}

esp_err_t usb_mic_read_raw(void *out)
{
    if (!s_block) return ESP_ERR_INVALID_STATE;
    while (s_raw_n < s_block) {
        size_t n = xStreamBufferReceive(s_queue, s_raw + s_raw_n, s_block - s_raw_n, pdMS_TO_TICKS(100));
        if (!n) return ESP_FAIL;
        s_raw_n += n;
    }
    s_raw_n = 0;
    if (!s_pack) { memcpy(out, s_raw, s_block); return ESP_OK; }
    uint8_t *d = out;
    for (size_t i = 0; i < s_block; i += 4, d += 3) memcpy(d, s_raw + i + 1, 3);      /* the empty byte is the lowest */
    return ESP_OK;
}

esp_err_t usb_mic_start(void)
{
    if (!s_ready || s_want) return ESP_ERR_INVALID_STATE;
    s_req.raw = false;
    ask(true);
    s_up = s_on ? up_create(s_alt.channels, s_alt.bytes, s_rate) : NULL;
    s_raw = s_up ? heap_caps_malloc(up_in_bytes(s_up), MALLOC_CAP_SPIRAM) : NULL;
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
    const size_t need = up_in_bytes(s_up);
    while (s_fifo_n < frames) {
        size_t n = xStreamBufferReceive(s_queue, s_raw + s_raw_n, need - s_raw_n, pdMS_TO_TICKS(100));
        if (!n) return ESP_FAIL;
        s_raw_n += n;
        if (s_raw_n < need) continue;
        s_raw_n = 0;
        s_fifo_n += up_process(s_up, s_raw, s_fifo + 2 * s_fifo_n, clipped);
    }
    memcpy(out, s_fifo, frames * 4);
    s_fifo_n -= frames;
    memmove(s_fifo, s_fifo + 2 * frames, s_fifo_n * 4);
    return ESP_OK;
}
