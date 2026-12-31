#include "audio/usb_client.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "usb";

#define CTRL_MAX 256
#define CUR   1
#define RANGE 2
#define CLOCK_IDX(a, id) ((uint16_t)((id) << 8 | (a)->ac_iface))

#define OUT_MPS 1024                            /* more than full speed has: 7.1 in 16 bit fits */
/* The controller's buffer, 896 lines of 4 bytes, shared out between what comes in, what goes out at once and what goes out in time */
#ifdef TAPEDECK_BOARD_COREBOARD1
#define RX_LINES   512
#define NPTX_LINES 128                          /* the card is a memory stick there (board/usb_stick.c), and one sends 512 bytes at a time */
#else
#define RX_LINES   576
#define NPTX_LINES 64
#endif

static bool s_installed, s_running;
static uint16_t s_out_mps = OUT_MPS;

esp_err_t uc_install(void)
{
    if (s_installed) return ESP_OK;
    /* The controller's buffer is shared out once. The library's own split leaves 512 bytes for a packet
     * to a speaker: too little for 5.1 at full speed. This one takes the largest packets both ways. */
    usb_host_config_t hc = { .fifo_settings_custom = { .rx_fifo_lines = RX_LINES, .nptx_fifo_lines = NPTX_LINES, .ptx_fifo_lines = OUT_MPS / 4 } };
    esp_err_t e = usb_host_install(&hc);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "buffer split refused (%d): using the library's", (int)e);
        hc = (usb_host_config_t){ 0 };
        e = usb_host_install(&hc);
        s_out_mps = 512;
    }
    if (e != ESP_OK) ESP_LOGE(TAG, "USB host: %d", (int)e);
    s_installed = e == ESP_OK;
    return e;
}

uint16_t uc_out_mps(void) { return s_out_mps; }

bool uc_plugged(void)
{
    usb_host_lib_info_t i;
    return s_installed && usb_host_lib_info(&i) == ESP_OK && i.num_devices > 0;
}

static void client_cb(const usb_host_client_event_msg_t *m, void *arg)
{
    uc_t *u = arg;
    if (m->event == USB_HOST_CLIENT_EVENT_NEW_DEV) u->new_addr = m->new_dev.address;
    if (m->event == USB_HOST_CLIENT_EVENT_DEV_GONE && m->dev_gone.dev_hdl == u->dev) u->gone = true;
}

esp_err_t uc_register(uc_t *u)
{
    const usb_host_client_config_t cc = { .is_synchronous = false, .max_num_event_msg = 8, .async = { .client_event_callback = client_cb, .callback_arg = u } };
    u->ctrl_done = true;
    esp_err_t e = usb_host_client_register(&cc, &u->client);
    return e != ESP_OK ? e : usb_host_transfer_alloc(sizeof(usb_setup_packet_t) + CTRL_MAX, 0, &u->ctrl);
}

static void lib_task(void *arg)
{
    (void)arg;
    for (;;) { uint32_t f; usb_host_lib_handle_events(portMAX_DELAY, &f); }
}

esp_err_t uc_run(void)
{
    if (s_running || !s_installed) return ESP_OK;
    s_running = xTaskCreatePinnedToCoreWithCaps(lib_task, "usb_lib", 4096, NULL, 10, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
    return s_running ? ESP_OK : ESP_ERR_NO_MEM;
}

const usb_config_desc_t *uc_config(uc_t *u)
{
    const usb_config_desc_t *cfg;
    if (usb_host_get_active_config_descriptor(u->dev, &cfg) != ESP_OK) return NULL;
    /* the library keeps as much as the device sent at last, but believes the length it gave */
    const uint8_t *p = (const uint8_t *)cfg;
    const size_t got = heap_caps_get_allocated_size((void *)cfg);
    if (got < 9 || cfg->wTotalLength < 9 || cfg->wTotalLength > got) { ESP_LOGE(TAG, "the device's description is cut off"); return NULL; }
    for (size_t i = 0, n = cfg->wTotalLength; n - i >= 2 && p[i] >= 2; i += p[i]) {
        const bool cut = p[i] > n - i || (p[i + 1] == 4 && p[i] < 9) || (p[i + 1] == 5 && p[i] < 7);
        if (cut && (p[i + 1] == 4 || p[i + 1] == 5)) { ESP_LOGE(TAG, "an interface or endpoint is cut off"); return NULL; }
        if (cut) break;
    }
    return cfg;
}

/* ---- control requests ---- */
static void ctrl_cb(usb_transfer_t *t) { ((uc_t *)t->context)->ctrl_done = true; }

void uc_budget(uc_t *u, uint32_t ms) { u->since = xTaskGetTickCount(); u->allow = pdMS_TO_TICKS(ms); }

int uc_control(uc_t *u, uint8_t type, uint8_t req, uint16_t value, uint16_t index, void *data, uint16_t len)
{
    if (len > CTRL_MAX || u->gone || !u->ctrl_done) return -1;      /* !done: one the device never answered */
    if (u->allow && xTaskGetTickCount() - u->since > u->allow) return -1;
    if (!u->mps0) {
        usb_device_info_t info;
        u->mps0 = usb_host_device_info(u->dev, &info) == ESP_OK && info.bMaxPacketSize0 ? info.bMaxPacketSize0 : 64;
    }
    usb_transfer_t *t = u->ctrl;
    usb_setup_packet_t *p = (usb_setup_packet_t *)t->data_buffer;
    *p = (usb_setup_packet_t){ .bmRequestType = type, .bRequest = req, .wValue = value, .wIndex = index, .wLength = len };
    bool in = type & 0x80;
    if (!in && len) memcpy(t->data_buffer + sizeof *p, data, len);
    /* what comes in needs room for whole packets, whatever was asked for: the controller counts in them */
    const int room = in ? (int)((len + u->mps0 - 1) / u->mps0 * u->mps0) : len;
    if (room > CTRL_MAX) return -1;
    t->num_bytes = (int)sizeof *p + room;
    t->device_handle = u->dev;
    t->bEndpointAddress = 0;
    t->callback = ctrl_cb;
    t->context = u;
    u->ctrl_done = false;
    if (usb_host_transfer_submit_control(u->client, t) != ESP_OK) { u->ctrl_done = true; return -1; }
    const TickType_t t0 = xTaskGetTickCount();
    while (!u->ctrl_done) {
        usb_host_client_handle_events(u->client, pdMS_TO_TICKS(10));
        /* the library can't cancel a control request: leave it, unplugging ends it */
        if (!u->ctrl_done && xTaskGetTickCount() - t0 > pdMS_TO_TICKS(1000)) { ESP_LOGE(TAG, "no answer to request %02x %02x", type, req); return -1; }
    }
    if (t->status != USB_TRANSFER_STATUS_COMPLETED) return -1;
    int n = t->actual_num_bytes - (int)sizeof *p;
    if (n < 0) n = 0;
    if (n > len) n = len;
    if (in) memcpy(data, t->data_buffer + sizeof *p, (size_t)n);
    return n;
}

bool uc_set_rate(uc_t *u, const ua_alt_t *a, uint32_t rate)
{
    uint8_t v[4] = { (uint8_t)rate, (uint8_t)(rate >> 8), (uint8_t)(rate >> 16), (uint8_t)(rate >> 24) }, r[4] = { 0 };
    if (a->ver == 1) {
        if (!a->rate_ctl) return true;      /* it has only the one */
        uc_control(u, 0x22, CUR, 0x0100, a->ep, v, 3);
        if (uc_control(u, 0xA2, 0x81, 0x0100, a->ep, r, 3) != 3) return true;      /* many can't say */
    } else {
        uc_control(u, 0x21, CUR, 0x0100, CLOCK_IDX(a, a->clock), v, 4);
        if (uc_control(u, 0xA1, CUR, 0x0100, CLOCK_IDX(a, a->clock), r, 4) != 4) return true;
    }
    uint32_t got = r[0] | r[1] << 8 | r[2] << 16 | (uint32_t)r[3] << 24;
    if (got != rate) ESP_LOGE(TAG, "asked for %lu Hz, it runs at %lu", (unsigned long)rate, (unsigned long)got);
    return got == rate;
}

void uc_ask_ranges(uc_t *u, const usb_config_desc_t *cfg, ua_alt_t *alt, int n)
{
    uint8_t asked = 0, buf[2 + 12 * 20];
    int got = 0;
    for (int i = 0; i < n; i++) {
        ua_alt_t *a = &alt[i];
        if (a->ver != 2) continue;
        uint8_t pin;
        if (a->selector && uc_control(u, 0xA1, CUR, 0x0100, CLOCK_IDX(a, a->selector), &pin, 1) == 1) {
            uint8_t c = ua_selector_pin((const uint8_t *)cfg, cfg->wTotalLength, a->ac_iface, a->selector, pin);
            if (c) a->clock = c;
        }
        if (!a->clock) continue;
        if (a->clock != asked) { got = uc_control(u, 0xA1, RANGE, 0x0100, CLOCK_IDX(a, a->clock), buf, sizeof buf); asked = a->clock; }
        if (got > 0) ua_add_ranges(a, buf, (size_t)got);
    }
}

#define VOLUME(ch) ((uint16_t)(0x0200 | (ch)))
static int16_t s16(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }

bool uc_volume_range(uc_t *u, const ua_alt_t *a, uint8_t unit, int ch, uc_vol_t *v)
{
    uint8_t r[8] = { 0 };
    const uint16_t idx = CLOCK_IDX(a, unit);
    if (a->ver == 2) {                          /* how many ranges, then low, high, step of the first */
        if (uc_control(u, 0xA1, RANGE, VOLUME(ch), idx, r, 8) < 6) return false;
    } else {
        if (uc_control(u, 0xA1, 0x82, VOLUME(ch), idx, r + 2, 2) != 2 || uc_control(u, 0xA1, 0x83, VOLUME(ch), idx, r + 4, 2) != 2) return false;
        if (uc_control(u, 0xA1, 0x84, VOLUME(ch), idx, r + 6, 2) != 2) r[6] = r[7] = 0;
    }
    *v = (uc_vol_t){ s16(r + 2), s16(r + 4), s16(r + 6) };
    if (v->step < 1) v->step = 1;
    return v->lo <= v->hi;
}

bool uc_volume_get(uc_t *u, const ua_alt_t *a, uint8_t unit, int ch, int16_t *v)
{
    uint8_t r[2];
    if (uc_control(u, 0xA1, a->ver == 2 ? CUR : 0x81, VOLUME(ch), CLOCK_IDX(a, unit), r, 2) != 2) return false;
    *v = s16(r);
    return true;
}

bool uc_volume_set(uc_t *u, const ua_alt_t *a, uint8_t unit, int ch, int16_t v)
{
    uint8_t b[2] = { (uint8_t)v, (uint8_t)((uint16_t)v >> 8) };
    return uc_control(u, 0x21, CUR, VOLUME(ch), CLOCK_IDX(a, unit), b, 2) >= 0;
}

void uc_name(uc_t *u, char *out, size_t n, const char *fallback)
{
    usb_device_info_t info;
    const usb_str_desc_t *d = usb_host_device_info(u->dev, &info) == ESP_OK ? info.str_desc_product : NULL;
    size_t k = 0;
    for (int i = 0; d && i < (d->bLength - 2) / 2 && k + 1 < n; i++) out[k++] = d->wData[i] >= 32 && d->wData[i] < 127 ? (char)d->wData[i] : '?';
    out[k] = 0;
    if (!k) snprintf(out, n, "%s", fallback);
}

void uc_close(uc_t *u)
{
    while (!u->ctrl_done) usb_host_client_handle_events(u->client, pdMS_TO_TICKS(10));
    const esp_err_t e = usb_host_device_close(u->client, u->dev);
    if (e != ESP_OK) ESP_LOGE(TAG, "the library keeps the device: %d", (int)e);
    u->dev = NULL;
    u->mps0 = 0;
    u->gone = false;
}
