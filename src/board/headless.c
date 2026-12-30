/* See headless.h */
#ifdef TD_HEADLESS
#include "board/headless.h"
#include "app/app_events.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

static const char *TAG = "headless";

#define W     800
#define H     480
#define BYTES (W * H * 2)

static lv_display_t *s_disp;
static lv_indev_t   *s_finger;
static uint8_t      *s_px, *s_copy;             /* what LVGL draws into, and the picture that is being sent */
static volatile int16_t s_x, s_y;
static volatile bool    s_down;

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) { (void)a; (void)px; lv_display_flush_ready(d); }
static void redraw(lv_event_t *e) { (void)e; lvgl_port_task_wake(LVGL_PORT_EVENT_DISPLAY, NULL); }
static void finger(lv_indev_t *i, lv_indev_data_t *d)
{
    (void)i;
    d->point.x = s_x;
    d->point.y = s_y;
    d->state = s_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

void headless_turn(bool upright)
{
    if (!s_disp || upright == (lv_display_get_horizontal_resolution(s_disp) == H)) return;
    lv_display_set_resolution(s_disp, upright ? H : W, upright ? W : H);
    lv_display_set_buffers(s_disp, s_px, NULL, BYTES, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_obj_invalidate(lv_display_get_screen_active(s_disp));
}

/* ---- the finger ---- */
static void touch(int x, int y, bool down)
{
    s_x = (int16_t)x;
    s_y = (int16_t)y;
    s_down = down;
    lvgl_port_task_wake(LVGL_PORT_EVENT_TOUCH, s_finger);
}
static void wait_ms(int ms) { vTaskDelay(pdMS_TO_TICKS(ms < 1 ? 1 : ms)); }
static void swipe(int x1, int y1, int x2, int y2, int ms)
{
    const int steps = ms / 16 < 2 ? 2 : ms / 16;
    touch(x1, y1, true);
    for (int i = 1; i <= steps; i++) { wait_ms(16); touch(x1 + (x2 - x1) * i / steps, y1 + (y2 - y1) * i / steps, true); }
    wait_ms(40);                                /* at rest before it lifts: a swipe, not a throw */
    touch(x2, y2, false);
}

/* ---- the picture ---- */
#define RAW 765                                 /* bytes a line, a multiple of 3: 1020 letters */
static struct { uint8_t raw[RAW]; int n; uint32_t bytes, crc; } s_out;

static void line_out(void)
{
    static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static char text[4 + RAW / 3 * 4 + 2];
    char *o = text;
    if (!s_out.n) return;
    memcpy(o, "TD:", 3); o += 3;
    for (int i = 0; i < s_out.n; i += 3) {
        const int left = s_out.n - i;
        const uint32_t v = (uint32_t)s_out.raw[i] << 16 | (uint32_t)(left > 1 ? s_out.raw[i + 1] : 0) << 8 | (left > 2 ? s_out.raw[i + 2] : 0);
        *o++ = abc[v >> 18]; *o++ = abc[v >> 12 & 63]; *o++ = left > 1 ? abc[v >> 6 & 63] : '='; *o++ = left > 2 ? abc[v & 63] : '=';
    }
    *o++ = '\n'; *o = 0;
    fputs(text, stdout);                        /* one call: a line of the log can't get into it */
    s_out.crc = esp_rom_crc32_le(s_out.crc, s_out.raw, (uint32_t)s_out.n);
    s_out.bytes += (uint32_t)s_out.n;
    s_out.n = 0;
}
static void run_out(int n, uint16_t px)
{
    if (s_out.n == RAW) line_out();
    s_out.raw[s_out.n++] = (uint8_t)(n - 1);
    s_out.raw[s_out.n++] = (uint8_t)px;
    s_out.raw[s_out.n++] = (uint8_t)(px >> 8);
}
static void shot(void)
{
    if (!s_copy && !(s_copy = heap_caps_malloc(BYTES, MALLOC_CAP_SPIRAM))) { printf("TD ERR no memory for the picture\n"); return; }
    lvgl_port_lock(0);
    const int w = lv_display_get_horizontal_resolution(s_disp), h = lv_display_get_vertical_resolution(s_disp);
    lv_refr_now(s_disp);                        /* what is due is drawn first */
    memcpy(s_copy, s_px, BYTES);
    lvgl_port_unlock();
    printf("TD SHOT %d %d\n", w, h);
    s_out.n = 0; s_out.bytes = 0; s_out.crc = 0;
    const uint16_t *p = (const uint16_t *)(const void *)s_copy;
    int n = 1;
    for (int i = 1; i < W * H; i++) {
        if (p[i] == p[i - 1] && n < 256) { n++; continue; }
        run_out(n, p[i - 1]);
        n = 1;
    }
    run_out(n, p[W * H - 1]);
    line_out();
    printf("TD END %u %08x\n", (unsigned)s_out.bytes, (unsigned)s_out.crc);
    fflush(stdout);
}

/* ---- the console ---- */
static bool key(const char *name, bool held)
{
    static const struct { const char *name; td_key_t key; } k[] = {
        { "rec", TD_KEY_REC }, { "play", TD_KEY_PLAY }, { "stop", TD_KEY_STOP }, { "pause", TD_KEY_PAUSE }, { "split", TD_KEY_SPLIT },
        { "rew", TD_KEY_REW }, { "ff", TD_KEY_FF }, { "vol+", TD_KEY_VOL_UP }, { "vol-", TD_KEY_VOL_DOWN }, { "mode", TD_KEY_MODE }, { "toggle", TD_KEY_TOGGLE },
    };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) if (!strcasecmp(name, k[i].name)) { td_key(k[i].key, held); return true; }
    return false;
}

static void line_in(char *l)
{
    int a, b, c, d, ms;
    char name[16], how[8];
    if (!strcmp(l, "size")) {
        lvgl_port_lock(0);
        const int w = lv_display_get_horizontal_resolution(s_disp), h = lv_display_get_vertical_resolution(s_disp);
        lvgl_port_unlock();
        printf("TD SIZE %d %d\n", w, h);
        return;
    }
    if (!strcmp(l, "shot")) { shot(); return; }
    if (!strcmp(l, "up")) touch(s_x, s_y, false);
    else if (sscanf(l, "down %d %d", &a, &b) == 2 || sscanf(l, "move %d %d", &a, &b) == 2) touch(a, b, true);
    else if ((ms = 300, sscanf(l, "swipe %d %d %d %d %d", &a, &b, &c, &d, &ms)) >= 4) swipe(a, b, c, d, ms > 10000 ? 10000 : ms);
    else if ((ms = 80, sscanf(l, "tap %d %d %d", &a, &b, &ms)) >= 2) { touch(a, b, true); wait_ms(ms > 10000 ? 10000 : ms); touch(a, b, false); }
    else if ((how[0] = 0, sscanf(l, "key %15s %7s", name, how)) >= 1 && key(name, !strcmp(how, "long"))) { }
    else { printf("TD ERR what is \"%s\"? size, tap, down, move, up, swipe, key, shot\n", l); return; }
    printf("TD OK %s\n", l);
}

static void console(void *arg)
{
    static char l[96];
    size_t n = 0;
    (void)arg;
    for (;;) {
        char ch;
        if (usb_serial_jtag_read_bytes(&ch, 1, portMAX_DELAY) != 1) continue;
        if (ch == '\r' || ch == '\n') { l[n] = 0; if (n) line_in(l); n = 0; fflush(stdout); }
        else if (n + 1 < sizeof l) l[n++] = ch;
    }
}

esp_err_t headless_start(void)
{
    lvgl_port_cfg_t port = ESP_LVGL_PORT_INIT_CONFIG();
    port.task_stack = 12288;                    /* the library and history screens read files */
    esp_err_t e = lvgl_port_init(&port);
    if (e != ESP_OK) return e;
    if (!(s_px = heap_caps_aligned_calloc(128, 1, BYTES, MALLOC_CAP_SPIRAM))) return ESP_ERR_NO_MEM;

    lvgl_port_lock(0);
    if ((s_disp = lv_display_create(W, H))) {
        lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_RGB565);
        lv_display_set_buffers(s_disp, s_px, NULL, BYTES, LV_DISPLAY_RENDER_MODE_DIRECT);     /* one picture that is always whole */
        lv_display_set_flush_cb(s_disp, flush);
        lv_display_add_event_cb(s_disp, redraw, LV_EVENT_INVALIDATE_AREA, NULL);
        lv_display_add_event_cb(s_disp, redraw, LV_EVENT_REFR_REQUEST, NULL);
        if ((s_finger = lv_indev_create())) {
            lv_indev_set_type(s_finger, LV_INDEV_TYPE_POINTER);
            lv_indev_set_read_cb(s_finger, finger);
            lv_indev_set_display(s_finger, s_disp);
        }
    }
    lvgl_port_unlock();
    if (!s_disp || !s_finger) return ESP_FAIL;

    /* the console's own driver: what is written waits for room instead of being dropped, and what comes in is read here */
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t cfg = { .tx_buffer_size = 4096, .rx_buffer_size = 256 };
        if ((e = usb_serial_jtag_driver_install(&cfg)) != ESP_OK) { ESP_LOGE(TAG, "console: %s", esp_err_to_name(e)); return ESP_OK; }      /* the deck runs all the same */
    }
    usb_serial_jtag_vfs_use_driver();
    if (xTaskCreatePinnedToCore(console, "headless", 6144, NULL, 4, NULL, 0) != pdPASS) ESP_LOGE(TAG, "no task for the console");
    ESP_LOGI(TAG, "no display: %dx%d in memory; touches and pictures through this console (tools/headless/deck.py)", W, H);
    return ESP_OK;
}
#endif
