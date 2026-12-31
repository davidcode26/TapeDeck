#ifndef TD_NO_DECK                          /* a board without the deck screen: see the header */
#include "ui/ui_inputs.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "audio/mic.h"
#include "audio/usb_mic.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define STRIPS  8
#define TOP     134                              /* where the first is */
#define STEP    ((UI_UP_H - TOP - 2) / STRIPS)   /* from one to the next */
#define METER_W 246
#define FADER_W 240
#define FLOOR   (-60.0f)                         /* dBFS where a meter begins */
#define HOLD_MS 1500                             /* how long the red lamp stays on */

static struct {
    lv_obj_t *scr, *name, *what, *link, *link_l, *all, *all_l, *page, *page_l, *rate, *rate_l;
    struct { lv_obj_t *box, *rec, *rec_l, *fill, *lamp, *fader, *db_l, *own; float db; uint32_t red; } s[STRIPS];
    lv_timer_t *timer;
    usb_inputs_t in;
    int first;                                   /* the input on the first strip */
} v;

static bool writing(void)
{
    deck_state_t st = app_state_get();
    return st == DECK_RECORDING || st == DECK_REC_PAUSED;
}

static void send(int what, int ch, int32_t value, bool done)
{
    td_input_change_t c = { .what = what, .ch = (uint8_t)ch, .value = value, .done = done };
    td_post(TD_EVT_UI_INPUT, &c, sizeof c);
}

static uint32_t every(void) { return v.in.channels >= 32 ? UINT32_MAX : (1u << v.in.channels) - 1; }

static void on_back(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_DECK, NULL, 0); }
static void on_link(lv_event_t *e) { (void)e; send(TD_INPUT_LINK, 0, !v.in.linked, true); }
static void on_all(lv_event_t *e)  { (void)e; send(TD_INPUT_PICK, 0, (int32_t)every(), true); }
/* the highest rate allowed; which of those it has is up to the device */
static void on_rate(lv_event_t *e)
{
    (void)e;
    const uint8_t k = app_settings()->usb_khz;
    td_setting_change_t c = { TD_SET_USB_KHZ, k < 96 ? 96 : k < 192 ? 192 : 48 };
    td_post(TD_EVT_UI_SETTING, &c, sizeof c);
}
static void on_page(lv_event_t *e)
{
    (void)e;
    v.first = v.first + STRIPS < v.in.channels ? v.first + STRIPS : 0;
    for (int i = 0; i < STRIPS; i++) { v.s[i].db = FLOOR; v.s[i].red = 0; }
    ui_inputs_refresh();
}
static void on_rec(lv_event_t *e)
{
    uint32_t m = v.in.picked ^ 1u << (v.first + (int)(intptr_t)lv_event_get_user_data(e));
    if (m) send(TD_INPUT_PICK, 0, (int32_t)m, true);                 /* the last one stays */
}
static void on_zero(lv_event_t *e) { send(TD_INPUT_GAIN, v.first + (int)(intptr_t)lv_event_get_user_data(e), 0, true); }
static void on_fader(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e), c = v.first + i;
    const int32_t db = lv_slider_get_value(v.s[i].fader);
    const bool done = lv_event_get_code(e) == LV_EVENT_RELEASED;
    if (done || db != v.in.gain[c]) send(TD_INPUT_GAIN, c, db, done);
}

static void on_timer(lv_timer_t *t)
{
    (void)t;
    if (lv_screen_active() != v.scr) return;
    for (int i = 0; i < STRIPS && v.first + i < v.in.channels; i++) {
        bool clip;
        const uint16_t pk = usb_mic_peak(v.first + i, &clip);
        float db = pk ? 20.0f * log10f(pk / 32767.0f) : FLOOR;
        if (db < v.s[i].db - 1.5f) db = v.s[i].db - 1.5f;           /* up at once, down 30 dB a second */
        if (db < FLOOR) db = FLOOR;
        v.s[i].db = db;
        const int w = (int)((db - FLOOR) / -FLOOR * METER_W);
        if (lv_obj_get_width(v.s[i].fill) != w) lv_obj_set_width(v.s[i].fill, w);
        if (clip) v.s[i].red = lv_tick_get() | 1;
        else if (v.s[i].red && lv_tick_elaps(v.s[i].red) > HOLD_MS) v.s[i].red = 0;
        lv_obj_set_style_bg_color(v.s[i].lamp, v.s[i].red ? C_RED : lv_color_hex(0x3A1512), 0);
    }
}

void ui_inputs_refresh(void)
{
    char b[80];
    if (lv_screen_active() != v.scr && lv_display_get_screen_loading(NULL) != v.scr) return;
    usb_mic_inputs(&v.in);
    if (v.first >= v.in.channels) v.first = 0;
    const bool busy = writing();
    const int n = __builtin_popcount(v.in.picked);
    const bool raw = app_mic_raw();
    const uint32_t rate = raw ? mic_raw_format().rate : 0;
    ui_label(v.name, v.in.channels ? v.in.name : "Nothing plugged in");
    const char *to = app_mic_file();
    if (busy) snprintf(b, sizeof b, "Recording %d of %d to %s: only gains can change", n, v.in.channels, to);
    else if (raw) snprintf(b, sizeof b, "%d of %d to %s, up to %u kHz", n, v.in.channels, to, app_settings()->usb_khz ? app_settings()->usb_khz : 48);
    else snprintf(b, sizeof b, "%d of %d to %s in %s", n, v.in.channels, to, n == 2 ? "stereo" : "mono");
    ui_label(v.what, b);
    up_lit(v.link, v.link_l, v.in.linked);
    snprintf(b, sizeof b, rate % 1000 ? "%.1f kHz" : "%.0f kHz", (double)rate / 1000);      /* what it runs at */
    ui_label(v.rate_l, b);
    lv_obj_set_hidden(v.rate, !rate);
    lv_obj_set_state(v.rate, LV_STATE_DISABLED, busy);
    lv_obj_set_clickable(v.rate, !busy);
    lv_obj_set_hidden(v.link, v.in.channels < 2);
    lv_obj_set_hidden(v.all, v.in.channels < 2);
    lv_obj_set_state(v.all, LV_STATE_DISABLED, busy || v.in.picked == every());
    lv_obj_set_hidden(v.page, v.in.channels <= STRIPS);
    const int last = v.first + STRIPS < v.in.channels ? v.first + STRIPS : v.in.channels;
    snprintf(b, sizeof b, "%d-%d  " LV_SYMBOL_RIGHT, v.first + 1, last);
    ui_label(v.page_l, b);
    for (int i = 0; i < STRIPS; i++) {
        const int c = v.first + i;
        lv_obj_set_hidden(v.s[i].box, c >= v.in.channels);
        if (c >= v.in.channels) continue;
        const bool on = v.in.picked >> c & 1;
        snprintf(b, sizeof b, on ? "%d  REC" : "%d", c + 1);
        ui_label(v.s[i].rec_l, b);
        up_lit(v.s[i].rec, v.s[i].rec_l, on);
        lv_obj_set_state(v.s[i].rec, LV_STATE_DISABLED, busy && !on);
        lv_obj_set_clickable(v.s[i].rec, !busy);
        lv_obj_set_style_bg_color(v.s[i].fill, on ? C_AMBER : lv_color_hex(0x5F5B66), 0);
        if (!lv_obj_has_state(v.s[i].fader, LV_STATE_PRESSED)) lv_slider_set_value(v.s[i].fader, v.in.gain[c], LV_ANIM_OFF);
        snprintf(b, sizeof b, "%+d dB", v.in.gain[c]);
        ui_label(v.s[i].db_l, v.in.gain[c] ? b : "0 dB");
        ui_label(v.s[i].own, v.in.own >> c & 1 ? "on device" : "in deck");
    }
}

void ui_inputs_open(void)
{
    v.first = 0;
    for (int i = 0; i < STRIPS; i++) { v.s[i].db = FLOOR; v.s[i].red = 0; }
}

void ui_inputs_pause(bool dark) { if (dark) lv_timer_pause(v.timer); else lv_timer_resume(v.timer); }

lv_obj_t *ui_inputs_create(void)
{
    v.scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(v.scr, C_FACE, 0);
    lv_obj_set_scrollable(v.scr, false);
    lv_obj_t *bar = up_box(v.scr, 0, 0, UI_UP_W, 48, C_BAR, 0);
    { lv_obj_t *l; up_tape_icon(up_button(bar, 8, 8, 108, 32, "DECK", &l, on_back, NULL), l); }
    up_text(bar, 132, 12, 0, &lv_font_montserrat_20, C_TEXT, "INPUTS");
    v.name = up_text(bar, 226, 15, 210, &lv_font_montserrat_14, C_MUTED, "");
    v.what = up_text(v.scr, 16, 60, 448, &lv_font_montserrat_14, C_AMBER, "");
    v.rate = up_button(v.scr, 8, 86, 110, 38, "", &v.rate_l, on_rate, NULL);
    v.page = up_button(v.scr, 126, 86, 110, 38, "", &v.page_l, on_page, NULL);
    v.all = up_button(v.scr, 244, 86, 110, 38, "REC ALL", &v.all_l, on_all, NULL);
    v.link = up_button(v.scr, 362, 86, 110, 38, "LINK", &v.link_l, on_link, NULL);
    for (int i = 0; i < STRIPS; i++) {                      /* a row each: REC, the meter over its fader, the gain */
        void *a = (void *)(intptr_t)i;
        lv_obj_t *p = v.s[i].box = up_box(v.scr, 8, TOP + i * STEP, 464, STEP - 6, C_ROW, 6);
        const int y = (STEP - 6 - 76) / 2;
        v.s[i].rec = up_button(p, 8, y + 14, 80, 48, "", &v.s[i].rec_l, on_rec, a);
        lv_obj_t *m = up_box(p, 104, y + 12, METER_W, 14, lv_color_hex(0x0B0A0C), 2);
        v.s[i].fill = up_box(m, 0, 0, 0, 14, C_AMBER, 0);
        v.s[i].lamp = up_box(p, 104 + METER_W + 4, y + 12, 10, 14, lv_color_hex(0x3A1512), 2);
        for (int db = -12; db > -60; db -= 12) up_box(p, 104 + METER_W + db * METER_W / 60, y + 27, 1, 4, C_LINE, 0);
        /* the fader, with a notch at 0 dB */
        up_box(p, 112 + FADER_W * -USB_GAIN_MIN / (USB_GAIN_MAX - USB_GAIN_MIN), y + 36, 2, 34, C_AMBER3, 0);
        lv_obj_t *f = v.s[i].fader = up_fader(p, 114, y + 50, FADER_W, USB_GAIN_MIN, USB_GAIN_MAX, on_fader, a);
        lv_obj_add_event_cb(f, on_fader, LV_EVENT_RELEASED, a);
        up_button(p, 380, y + 10, 76, 36, "", &v.s[i].db_l, on_zero, a);
        v.s[i].own = up_text(p, 376, y + 52, 84, &lv_font_montserrat_14, C_MUTED, "");
        lv_obj_set_style_text_align(v.s[i].own, LV_TEXT_ALIGN_CENTER, 0);
    }
    v.timer = lv_timer_create(on_timer, 50, NULL);
    return v.scr;
}
#endif
