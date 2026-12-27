/* The Mac as a board: LVGL's task, the battery, the touch line, and nothing on the USB port. */
#ifndef TD_ANY_WIDTH
#include <IOKit/ps/IOPowerSources.h>
#include <IOKit/ps/IOPSKeys.h>
#endif
#include "chip.h"
#include "mac.h"
#include "app/app_events.h"
#include "audio/usb_client.h"
#include "audio/usb_mic.h"
#include "audio/usb_spk.h"
#include "board/board.h"
#include "lvgl.h"
#include "ui/ui_text.h"
#include "src/misc/lv_event_private.h"
#include "src/indev/lv_indev_private.h"
#include <math.h>
#include <stdatomic.h>

const char *board_name(void) { return MAC_NAME; }

/* ---- display and touch ---- */
uint32_t        mac_screen[LCD_MOST * 480];
_Atomic bool    mac_lit, mac_led, mac_up;
static uint16_t s_fb[2][LCD_MOST * 480];
static lv_display_t *s_disp;
static SemaphoreHandle_t s_lock;
static _Atomic bool s_light, s_panel = true, s_tick = true, s_touch_off;
static _Atomic uint32_t s_ms;                           /* LVGL's time: stands still in sleep */
static _Atomic int s_x, s_y;
static _Atomic bool s_down, s_tap, s_lost;              /* a tap may be over before LVGL looks; lost: it wasn't meant for the deck */
static struct { void (*f)(void *); void *arg; _Atomic bool on; } s_int;

#define TOUCH_PIN 2
int board_touch_int(void) { return TOUCH_PIN; }
int gpio_get_level(gpio_num_t p) { (void)p; return !s_down; }
void gpio_isr_handler_add(gpio_num_t p, void (*f)(void *), void *arg) { (void)p; s_int.f = f; s_int.arg = arg; }
void gpio_isr_handler_remove(gpio_num_t p) { (void)p; s_int.f = NULL; }
void gpio_intr_enable(gpio_num_t p) { (void)p; s_int.on = true; }
void gpio_intr_disable(gpio_num_t p) { (void)p; s_int.on = false; }
void board_touch_sleep(bool on) { s_touch_off = on; }
void mac_touch(bool down, int x, int y)
{
    if (s_touch_off) return;
    s_x = x < 0 ? 0 : x >= LCD_W ? LCD_W - 1 : x;
    s_y = y < 0 ? 0 : y >= LCD_H ? LCD_H - 1 : y;
    if (down) s_tap = true;
    s_down = down;
    if (down && s_int.on && s_int.f) s_int.f(s_int.arg);
}
void mac_touch_lost(void) { s_lost = true; s_tap = s_down = false; }
static void read_touch(lv_indev_t *i, lv_indev_data_t *d)
{
    d->point.x = s_x;
    d->point.y = s_y;
    const bool tap = atomic_exchange(&s_tap, false), down = s_down;
    if (atomic_exchange(&s_lost, false)) lv_indev_wait_release(i);     /* whatever is under it isn't pressed */
    d->state = down || tap ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
#ifdef TD_ANY_WIDTH
    /* A list that was thrown goes a step with every picture, and those are twice as many here: steps half as long, and THROW in
     * board_display_start(), take it about as far in about the same time as on the deck */
    if (d->state == LV_INDEV_STATE_RELEASED && i->state == LV_INDEV_STATE_PRESSED) {
        lv_point_t *v[] = { &i->pointer.scroll_throw_vect, &i->pointer.scroll_throw_vect_ori };
        for (int k = 0; k < 2; k++) { v[k]->x /= 2; v[k]->y /= 2; }
    }
#endif
}

/* ---- two fingers on the trackpad, or a wheel ----
 * A list is scrolled as it is. The rack of tapes and the case follow a finger by themselves: they get one, and coast by their
 * own rules. All else, like the keys, takes no notice. The window only leaves word here: LVGL's lock is held for as long as the deck sleeps. */
static struct { pthread_mutex_t m; bool begin, up; int x, y; float dx, dy, coast; } s_two = { .m = PTHREAD_MUTEX_INITIALIZER };
void mac_scroll(mac_two_t what, int x, int y, float dx, float dy)
{
    if (!mac_lit) return;
    pthread_mutex_lock(&s_two.m);
    if (what == TWO_DOWN || what == TWO_WHEEL) { s_two.begin = true; s_two.up = false; s_two.x = x; s_two.y = y; }
    s_two.dx += dx;
    s_two.dy += dy;
    if (what == TWO_COAST) s_two.coast += fabsf(dx) + fabsf(dy);
    if (what == TWO_UP || what == TWO_WHEEL) s_two.up = true;
    pthread_mutex_unlock(&s_two.m);
}
static bool follows_a_finger(lv_obj_t *o)
{
    if (lv_obj_get_width(o) < 300 || lv_obj_get_height(o) < 300) return false;      /* sliders, letters, the equalizer's curve */
    for (uint32_t i = 0; i < lv_obj_get_event_count(o); i++) {
        const uint32_t f = lv_obj_get_event_dsc(o, i)->filter;
        if (f == LV_EVENT_ALL || f == LV_EVENT_PRESSING) return true;
    }
    return false;
}
static lv_obj_t *under(int x, int y, bool *swiped)
{
    lv_point_t p = { x, y };
    lv_obj_t *o = lv_indev_search_obj(lv_layer_top(), &p);
    if (!o) { p = (lv_point_t){ x, y }; o = lv_indev_search_obj(lv_screen_active(), &p); }
    for (; o; o = lv_obj_get_parent(o)) {
        if ((*swiped = follows_a_finger(o))) return o;
        if (lv_obj_is_scrollable(o) && lv_obj_get_scroll_top(o) + lv_obj_get_scroll_bottom(o) + lv_obj_get_scroll_left(o) + lv_obj_get_scroll_right(o) > 0) return o;
    }
    return NULL;
}
static lv_obj_t *s_on;                                  /* what the two fingers are on; only LVGL's task */
static void on_gone(lv_event_t *e) { (void)e; s_on = NULL; }
static void two_fingers(void)                           /* LVGL's task, before each of its turns */
{
    static bool swiped, let_go;
    static float x, y;                                  /* moved, and not yet scrolled */
    static int x0, y0;
    static enum { NONE, WAITS, PRESSED, MOVES } finger;
    static uint32_t at;
    pthread_mutex_lock(&s_two.m);
    const bool begin = s_two.begin, up = s_two.up, coast = s_two.coast > 0;
    const float dx = s_two.dx, dy = s_two.dy;
    if (begin) { x0 = s_two.x; y0 = s_two.y; }
    s_two.begin = s_two.up = false;
    s_two.dx = s_two.dy = s_two.coast = 0;
    pthread_mutex_unlock(&s_two.m);

    if (begin) {
        if (finger > WAITS) s_down = false;
        if (s_on) lv_obj_remove_event_cb(s_on, on_gone);
        s_on = under(x0, y0, &swiped);
        if (s_on) lv_obj_add_event_cb(s_on, on_gone, LV_EVENT_DELETE, NULL);
        finger = s_on && swiped ? WAITS : NONE;
        let_go = false;
        x = y = 0;
    }
    if (!s_on) { if (finger > WAITS) s_down = false; finger = NONE; return; }
    if (dx != 0 || dy != 0) lv_display_trigger_activity(s_disp);
    if (!swiped) {
        x += dx;
        y += dy;
        const lv_dir_t d = lv_obj_get_scroll_dir(s_on);
        const int ix = d & LV_DIR_HOR ? (int)x : 0, iy = d & LV_DIR_VER ? (int)y : 0;
        x -= (float)(int)x;
        y -= (float)(int)y;
        lv_obj_scroll_by_bounded(s_on, ix, iy, LV_ANIM_OFF);
        return;
    }
    if (finger == NONE) return;
    if (!coast) { x += dx; y += dy; }
    let_go |= up;
    /* It touches only when it is sure to be no tap, and LVGL has to see it (every 33 ms) where it starts and where it ends */
    const uint32_t t = (uint32_t)(esp_timer_get_time() / 1000);
    if (finger == WAITS) {
        if (fabsf(x) < 24 && fabsf(y) < 24) { if (let_go) finger = NONE; return; }
        s_x = x0; s_y = y0; s_down = true;
        finger = PRESSED;
        at = t;
    } else if (t - at >= 45) {
        if (finger == MOVES && let_go) { s_down = false; finger = NONE; return; }
        const int tx = x0 + (int)x, ty = y0 + (int)y;
        s_x = tx < 0 ? 0 : tx >= LCD_W ? LCD_W - 1 : tx;
        s_y = ty < 0 ? 0 : ty >= LCD_H ? LCD_H - 1 : ty;
        if (finger == PRESSED || let_go) at = t;
        finger = MOVES;
    }
}

/* ---- the Mac's keyboard ----
 * It types where the deck's own keyboard would. With none on the screen the keys do nothing. */
static struct { pthread_mutex_t m; uint32_t c[256]; unsigned in, out; } s_keys = { .m = PTHREAD_MUTEX_INITIALIZER };
void mac_key(uint32_t c)
{
    if (!mac_lit) return;
    pthread_mutex_lock(&s_keys.m);
    if (s_keys.in - s_keys.out < 256) s_keys.c[s_keys.in++ % 256] = c;
    pthread_mutex_unlock(&s_keys.m);
}
static lv_obj_t *find_keys(lv_obj_t *o)                 /* the one on top */
{
    if (lv_obj_is_hidden(o)) return NULL;
    if (lv_obj_check_type(o, &lv_keyboard_class)) return o;
    for (int32_t i = (int32_t)lv_obj_get_child_count(o) - 1; i >= 0; i--) {
        lv_obj_t *k = find_keys(lv_obj_get_child(o, i));
        if (k) return k;
    }
    return NULL;
}
static lv_obj_t *keys_now(void) { lv_obj_t *k = find_keys(lv_layer_top()); return k ? k : find_keys(lv_screen_active()); }
#ifdef TD_ANY_WIDTH
static void own_keys(void)                              /* the phone's own keyboard is up as long as there is something to type into */
{
    static int was;
    lv_obj_t *k = keys_now(), *t = k ? lv_keyboard_get_textarea(k) : NULL;
    const int want = !t ? 0 : OWN_KEYS | (lv_textarea_get_password_mode(t) ? OWN_SECRET : 0) | (lv_keyboard_get_mode(k) == LV_KEYBOARD_MODE_TEXT_UPPER ? OWN_CAPITAL : 0);
    if (want != was) ios_keys(was = want);
}
#endif
static void beyond(lv_obj_t *t, uint32_t c)             /* the deck's letters are plain ones: what has an accent loses it, but not in a password */
{
    char u[5] = { 0 }, plain[12];
    if (c < 0x800) { u[0] = (char)(0xC0 | c >> 6); u[1] = (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { u[0] = (char)(0xE0 | c >> 12); u[1] = (char)(0x80 | (c >> 6 & 63)); u[2] = (char)(0x80 | (c & 63)); }
    else { u[0] = (char)(0xF0 | c >> 18); u[1] = (char)(0x80 | (c >> 12 & 63)); u[2] = (char)(0x80 | (c >> 6 & 63)); u[3] = (char)(0x80 | (c & 63)); }
    ui_text(plain, sizeof plain, u);
    if (lv_textarea_get_password_mode(t)) lv_textarea_add_text(t, u);
    else if (*plain && strcmp(plain, "?")) lv_textarea_add_text(t, plain);        /* "?": it has no letter for that, such as a little picture */
}
static void typed(void)                                 /* LVGL's task, before each of its turns */
{
    for (;;) {
        pthread_mutex_lock(&s_keys.m);
        const bool any = s_keys.in != s_keys.out;
        const uint32_t c = any ? s_keys.c[s_keys.out++ % 256] : 0;
        pthread_mutex_unlock(&s_keys.m);
        if (!any) return;
        lv_obj_t *k = keys_now();
        lv_obj_t *t = k ? lv_keyboard_get_textarea(k) : NULL;
        if (!t) continue;
        lv_display_trigger_activity(s_disp);
        if (c >= ' ' && c < 127) lv_textarea_add_char(t, c);
        else if (c >= 0xA0) beyond(t, c);
        else if (c == KEY_BACK) lv_textarea_delete_char(t);
        else if (c == KEY_DEL) lv_textarea_delete_char_forward(t);
        else if (c == KEY_LEFT) lv_textarea_cursor_left(t);
        else if (c == KEY_RIGHT) lv_textarea_cursor_right(t);
        else if (c == KEY_TAB) {                        /* a tap on the next field, if there is one */
            lv_obj_t *p = lv_obj_get_parent(t);
            const int32_t n = (int32_t)lv_obj_get_child_count(p), at = lv_obj_get_index(t);
            for (int32_t i = 1; i < n; i++) {
                lv_obj_t *o = lv_obj_get_child(p, (at + i) % n);
                if (lv_obj_check_type(o, &lv_textarea_class) && !lv_obj_is_hidden(o)) { lv_obj_send_event(o, LV_EVENT_CLICKED, NULL); break; }
            }
        } else if (c == KEY_ENTER || c == KEY_ESC) {
            lv_obj_send_event(k, c == KEY_ENTER ? LV_EVENT_READY : LV_EVENT_CANCEL, NULL);
            if (c == KEY_ENTER && lv_obj_is_valid(t)) lv_obj_send_event(t, LV_EVENT_READY, NULL);     /* as the deck's own does */
            return;                                     /* the page may be gone by the next turn, not yet in this one */
        }
    }
}

static void lit(void) { mac_lit = s_light && s_panel; mac_redraw(); }
void board_backlight(bool on) { s_light = on; lit(); }
void board_panel(bool on)
{
    if (s_panel == on) return;
    s_panel = on;
    lv_display_enable_invalidation(s_disp, on);
    if (on) lv_obj_invalidate(lv_display_get_screen_active(s_disp));
    lit();
}
void board_display_tick(bool on) { s_tick = on; }

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    (void)a;
    if (lv_display_flush_is_last(d)) {
        const uint16_t *p = (const uint16_t *)(const void *)px;
        const int w = lv_display_get_horizontal_resolution(d), h = lv_display_get_vertical_resolution(d);
        for (int i = 0; i < w * h; i++) {
            const uint32_t v = p[i], r = v >> 11, g = v >> 5 & 63, b = v & 31;
            mac_screen[i] = 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
        }
        if (mac_up != (w < h)) { mac_up = w < h; mac_turned(); }
        mac_redraw();
    }
    lv_display_flush_ready(d);
}
void board_display_turn(bool up)
{
    lv_display_set_resolution(s_disp, up ? UI_UP_W : UI_W, up ? UI_UP_H : 480);
    lv_display_set_buffers(s_disp, s_fb[0], s_fb[1], (uint32_t)((up ? UI_UP_W * UI_UP_H : UI_W * 480) * 2), LV_DISPLAY_RENDER_MODE_FULL);
}
static uint32_t now(void)
{
    static uint32_t last;                               /* only with the lock */
    const uint32_t t = (uint32_t)(esp_timer_get_time() / 1000);
    if (s_tick) s_ms += t - last;
    last = t;
    return s_ms;
}
bool board_display_lock(uint32_t ms) { return xSemaphoreTakeRecursive(s_lock, ms ? ms : portMAX_DELAY); }
void board_display_unlock(void) { xSemaphoreGiveRecursive(s_lock); }
#ifdef TD_ANY_WIDTH
#define THROW 4                                         /* % a list slows down with every picture; LVGL's own 10 is for 30 a second */
static SemaphoreHandle_t s_frame;
void mac_frame(void) { if (s_frame) xSemaphoreGive(s_frame); }
#endif
static void lvgl_task(void *arg)
{
    (void)arg;
    for (;;) {
        board_display_lock(0);
        two_fingers();
        typed();
#ifdef TD_ANY_WIDTH
        static int turns;
        if (++turns % 5 == 0) own_keys();
#endif
        const uint32_t ms = s_tick ? lv_timer_handler() : 100;
        board_display_unlock();
#ifdef TD_ANY_WIDTH
        if (s_panel && s_tick) { xSemaphoreTake(s_frame, pdMS_TO_TICKS(30)); continue; }      /* in the background no pictures are asked for */
#endif
        vTaskDelay(ms < 2 ? 2 : ms > 10 ? (s_panel ? 10 : 30) : ms);     /* the mouse is asked as often */
    }
}
esp_err_t board_display_start(void)
{
    s_lock = xSemaphoreCreateRecursiveMutex();
    lv_init();
    lv_tick_set_cb(now);
    s_disp = lv_display_create(UI_W, 480);
    lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(s_disp, s_fb[0], s_fb[1], (uint32_t)(UI_W * 480 * 2), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(s_disp, flush);
    lv_indev_t *i = lv_indev_create();
    lv_indev_set_type(i, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(i, read_touch);
#ifdef TD_ANY_WIDTH
    lv_indev_set_scroll_throw(i, THROW);
    s_frame = xSemaphoreCreateBinary();
#endif
    return xTaskCreatePinnedToCore(lvgl_task, "lvgl", 0, NULL, 4, NULL, 0) ? ESP_OK : ESP_FAIL;
}

/* ---- buttons, lamp, clock ---- */
void board_amp_off(void) {}
void board_buttons_init(void) {}
bool board_has_volume_keys(void) { return false; }
void mac_boot_button(bool held) { td_key(held ? TD_KEY_STOP : TD_KEY_TOGGLE, held); }
esp_err_t board_rec_led_init(void) { return ESP_OK; }
void board_rec_led_set(bool on) { mac_led = on; mac_redraw(); }
bool board_rtc_write(const struct tm *t) { (void)t; return true; }
bool board_rtc_read(struct tm *out)                     /* the Mac's local time. The deck itself knows no zones: main.m */
{
    extern long mac_zone;                               /* until the deck has one of its own */
    const time_t t = (time_t)(clock_gettime_nsec_np(CLOCK_REALTIME) / 1000000000) + mac_deck_zone(mac_zone);
    return gmtime_r(&t, out) != NULL;
}

#ifndef TD_ANY_WIDTH                                    /* the phone has a real one: ios/main.m */
/* ---- battery ----
 * The Mac's own, for the sign in the corner. To the deck it is plugged in, as on the phone: macOS decides when the Mac sleeps. */
static bool real_battery(board_battery_t *o)
{
    bool found = false;
    CFTypeRef all = IOPSCopyPowerSourcesInfo();
    CFArrayRef list = all ? IOPSCopyPowerSourcesList(all) : NULL;
    for (CFIndex i = 0; list && i < CFArrayGetCount(list) && !found; i++) {
        CFDictionaryRef d = IOPSGetPowerSourceDescription(all, CFArrayGetValueAtIndex(list, i));
        CFStringRef type = d ? CFDictionaryGetValue(d, CFSTR(kIOPSTypeKey)) : NULL;
        CFNumberRef now = d ? CFDictionaryGetValue(d, CFSTR(kIOPSCurrentCapacityKey)) : NULL, full = d ? CFDictionaryGetValue(d, CFSTR(kIOPSMaxCapacityKey)) : NULL;
        int n = 0, m = 0;
        if (!type || !CFEqual(type, CFSTR(kIOPSInternalBatteryType)) || !now || !full || !CFNumberGetValue(now, kCFNumberIntType, &n) || !CFNumberGetValue(full, kCFNumberIntType, &m) || m <= 0) continue;
        const int percent = (n * 100 + m / 2) / m;
        *o = (board_battery_t){ .percent = (uint8_t)(percent < 0 ? 0 : percent > 100 ? 100 : percent), .charging = CFDictionaryGetValue(d, CFSTR(kIOPSIsChargingKey)) == kCFBooleanTrue };
        found = true;
    }
    if (list) CFRelease(list);
    if (all) CFRelease(all);
    return found;
}

/* A pretended one for scripts, to see the deck go to sleep: 2000 mAh; it takes 300 mA, dark 90 */
#define FULL 2000
static pthread_mutex_t s_batt_m = PTHREAD_MUTEX_INITIALIZER;
static struct { bool there, plugged; double mah, used; int64_t at; } s_batt = { true, true, FULL * .8, 0, 0 };
static double batt_ma(void) { return !s_batt.plugged ? (mac_lit ? 300 : 90) : s_batt.mah < FULL ? -500 : 0; }
static void batt_now(void)
{
    const int64_t t = esp_timer_get_time();
    const double d = batt_ma() * (double)(t - s_batt.at) / 3.6e9;
    s_batt.at = t;
    s_batt.used += d;
    s_batt.mah = s_batt.mah - d > FULL ? FULL : s_batt.mah < d ? 0 : s_batt.mah - d;
}
void mac_battery(int percent, bool plugged)
{
    pthread_mutex_lock(&s_batt_m);
    batt_now();
    s_batt.there = percent >= 0;
    s_batt.plugged = plugged;
    if (percent >= 0) s_batt.mah = FULL * percent / 100.0;
    pthread_mutex_unlock(&s_batt_m);
}
static bool battery_get(int *percent, bool *plugged)
{
    pthread_mutex_lock(&s_batt_m);
    batt_now();
    *percent = (int)(s_batt.mah * 100 / FULL + .5);
    *plugged = s_batt.plugged;
    const bool there = s_batt.there;
    pthread_mutex_unlock(&s_batt_m);
    return there;
}
bool board_battery_read(board_battery_t *o)
{
    int percent;
    bool plugged;
    if (!mac_scripted) return real_battery(o);
    if (!battery_get(&percent, &plugged)) return false;
    pthread_mutex_lock(&s_batt_m);
    *o = (board_battery_t){ .percent = (uint8_t)percent, .charging = plugged && percent < 100, .on_battery = !plugged, .mv = 3400 + percent * 8, .ma = (int)batt_ma(), .left_mah = (int)s_batt.mah, .count = -(int)s_batt.used };
    pthread_mutex_unlock(&s_batt_m);
    return true;
}

#endif

/* ---- USB: nothing is plugged in ---- */
esp_err_t uc_run(void) { mac_ready = true; return ESP_OK; }      /* called when the rest has started */
bool      uc_plugged(void) { return false; }
esp_err_t usb_mic_init(void) { return ESP_OK; }
bool      usb_mic_ready(void) { return false; }
esp_err_t usb_mic_start(void) { return ESP_ERR_NOT_FOUND; }
bool      usb_mic_raw_only(void) { return false; }
esp_err_t usb_mic_start_raw(uint32_t max, wav_fmt_t *f) { (void)max; (void)f; return ESP_ERR_NOT_FOUND; }
esp_err_t usb_mic_read_raw(void *out) { (void)out; return ESP_ERR_NOT_FOUND; }
void      usb_mic_stop(void) {}
esp_err_t usb_mic_read(int16_t *o, size_t n, bool *c) { (void)o; (void)n; (void)c; return ESP_ERR_NOT_FOUND; }
void      usb_mic_inputs(usb_inputs_t *in) { memset(in, 0, sizeof *in); }
void      usb_mic_input_gain(int ch, int db) { (void)ch; (void)db; }
void      usb_mic_link(bool on) { (void)on; }
void      usb_mic_pick(uint32_t m) { (void)m; }
uint32_t  usb_mic_picked(void) { return 0; }
uint16_t  usb_mic_peak(int ch, bool *c) { (void)ch; *c = false; return 0; }
void      usb_mic_set_level(bool a, int l) { (void)a; (void)l; }
esp_err_t usb_spk_init(void) { return ESP_OK; }
bool      usb_spk_ready(void) { return false; }
static _Atomic bool s_usb;
void      usb_spk_select(bool on) { s_usb = on; }
bool      usb_spk_selected(void) { return s_usb; }
bool      usb_spk_start(void) { return false; }
void      usb_spk_stop(void) {}
bool      usb_spk_running(void) { return false; }
uint32_t  usb_spk_rate(void) { return 48000; }
void      usb_spk_map(cm_map_t *m) { cm_default(m, 2); }
bool      usb_spk_write(const int16_t *p, size_t n) { (void)p; (void)n; return false; }
uint32_t  usb_spk_queued_us(void) { return 0; }
void      usb_spk_volume(uint8_t v) { (void)v; }
