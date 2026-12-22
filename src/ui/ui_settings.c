#include "ui/ui_settings.h"
#include "ui/ui_text.h"
#include "ui/ui_history.h"
#include "ui/ui_wifi.h"
#include "ui/ui_server.h"
#include "server/server.h"
#include "ui/ui_devices.h"
#include "net/net_wifi.h"
#include "app/clock.h"
#include "app/app_state.h"
#include <stdio.h>
#include <string.h>

#define C_FACE   lv_color_hex(0x1A191D)
#define C_BAR    lv_color_hex(0x242328)
#define C_ROW    lv_color_hex(0x141317)
#define C_LINE   lv_color_hex(0x34333A)
#define C_TEXT   lv_color_hex(0xE9E4DA)
#define C_MUTED  lv_color_hex(0xA8A4AE)
#define C_AMBER  lv_color_hex(0xFFB547)
#define C_AMBER3 lv_color_hex(0xB98535)
#define C_DYMO   lv_color_hex(0x15151A)

#define C_NOTE     lv_color_hex(0xF7F1E1)      /* a paper note, as in the history */
#define C_NOTE_INK lv_color_hex(0x2B2A33)

typedef struct {
    const char  *group;                 /* non-NULL: a Dymo-tape header above this row */
    const char  *name;
    td_setting_t which;
    int          n;                     /* number of choices */
    const char  *names[6];
    int32_t      values[6];
} item_t;

#define ERASE ((td_setting_t)0xFF)      /* no setting: asks, then erases */

/* choices in display order; the value sent is values[i] */
static const item_t k_items[] = {
    { "RECORDING", "Record from", TD_SET_REC_SOURCE, 4, { "Phone (Bluetooth)", "Microphones", "USB microphone", "Bluetooth headset" },
      { REC_SRC_PHONE, REC_SRC_MIC, REC_SRC_USB, REC_SRC_BT } },
    { NULL, "Microphone level", TD_SET_MIC_AUTO, 2, { "Set by hand", "Automatic" }, { 0, 1 } },
    { NULL, "Noise reduction (speech)", TD_SET_MIC_VOICE, 2, { "Off (48 kHz stereo)", "On (16 kHz mono)" }, { 0, 1 } },
    { NULL, "Microphones record to", TD_SET_MIC_WAV, 3, { "Opus", "FLAC (no loss)", "WAV" }, { MIC_TO_OPUS, MIC_TO_FLAC, MIC_TO_WAV } },
    { NULL, "USB microphone to FLAC or WAV, up to", TD_SET_USB_KHZ, 3, { "48 kHz", "96 kHz", "192 kHz" }, { 48, 96, 192 } },
    { NULL, "Microphones start the tape", TD_SET_PREREC, 2, { "When I press PLAY", "5 s before PLAY" }, { 0, 5 } },
    { NULL, "Type (phone)", TD_SET_REC_MODE, 2, { "I · DIRECT (.m4a)", "II · OPUS" }, { REC_MODE_LOSSLESS, REC_MODE_OPUS } },
    { NULL, "Opus bitrate", TD_SET_OPUS_KBPS, 5, { "96 kbps", "128 kbps", "160 kbps", "192 kbps", "256 kbps" }, { 96, 128, 160, 192, 256 } },
    { NULL, "Split on track change", TD_SET_AUTO_SPLIT, 2, { "Off", "On" }, { 0, 1 } },
    { NULL, "Shortest song kept", TD_SET_MIN_TRACK_S, 4, { "10 s", "20 s", "30 s", "60 s" }, { 10, 20, 30, 60 } },
    { NULL, "Keep partial songs", TD_SET_KEEP_PARTIAL, 2, { "Off", "On" }, { 0, 1 } },
    { "PLAYBACK", "Shuffle", TD_SET_SHUFFLE, 2, { "Off", "On" }, { 0, 1 } },
    { NULL, "Repeat", TD_SET_REPEAT, 3, { "Off", "All", "One" }, { 0, 1, 2 } },
    { NULL, "Resume where I left off", TD_SET_RESUME, 2, { "Off", "On" }, { 0, 1 } },
    { NULL, "Reconnect last speaker", TD_SET_AUTO_RECONNECT, 2, { "Off", "On" }, { 0, 1 } },
    { "KARAOKE", "Voice", TD_SET_SING_LEVEL, 4, { "Soft", "Normal", "Loud", "Very loud" }, { 35, 50, 70, 100 } },
    { NULL, "Echo on the voice", TD_SET_SING_ECHO, 2, { "Off", "On" }, { 0, 1 } },
    { "DISPLAY", "Tape counter", TD_SET_COUNTER_TIME, 2, { "Mechanical 000", "Time m:ss" }, { 0, 1 } },
    { NULL, "Blank screen after", TD_SET_SCREEN_OFF_MIN, 5, { "Never", "1 min", "2 min", "5 min", "10 min" }, { 0, 1, 2, 5, 10 } },
    { NULL, "On battery, asleep: touch wakes for", TD_SET_TOUCH_WAKE_MIN, 4, { "BOOT button only", "10 min, then BOOT", "1 hour, then BOOT", "Always" }, { 0, 10, 60, 255 } },
    { "SOUND", "Deck sounds", TD_SET_SOUNDS, 3, { "Off", "Low", "High" }, { 0, 1, 2 } },
    { NULL, "REC lamp on the board LED", TD_SET_LED_MIRROR, 2, { "Off", "On" }, { 0, 1 } },
    { "BLUETOOTH", "Phones and speakers", TD_SET_DEVICES, 0, { 0 }, { 0 } },
    { "WI-FI", "Wi-Fi", TD_SET_WIFI, 0, { 0 }, { 0 } },
    { NULL, "Music server", TD_SET_SERVER, 0, { 0 }, { 0 } },
    { "HISTORY", "Write down what I listen to", TD_SET_HISTORY, 2, { "Off", "On" }, { 0, 1 } },
    { NULL, "Clock", TD_SET_CLOCK, 0, { 0 }, { 0 } },
    { NULL, "Erase all history", ERASE, 0, { 0 }, { 0 } },
};
#define N_ITEMS (sizeof k_items / sizeof k_items[0])

static struct {
    lv_obj_t *scr, *list;
    lv_obj_t *val[N_ITEMS];
    lv_obj_t *storage, *about;
    lv_obj_t *ask;                      /* "Erase all history?" */
} s;

static int32_t current(td_setting_t w)
{
    const deck_settings_t *c = app_settings();
    switch (w) {
    case TD_SET_REC_MODE:       return c->rec_mode;
    case TD_SET_OPUS_KBPS:      return c->opus_bitrate_kbps;
    case TD_SET_AUTO_SPLIT:     return c->auto_split_tracks;
    case TD_SET_MIN_TRACK_S:    return c->min_track_seconds;
    case TD_SET_KEEP_PARTIAL:   return c->keep_partial_tracks;
    case TD_SET_SHUFFLE:        return c->shuffle;
    case TD_SET_REPEAT:         return c->repeat;
    case TD_SET_RESUME:         return c->resume;
    case TD_SET_AUTO_RECONNECT: return c->auto_reconnect;
    case TD_SET_COUNTER_TIME:   return c->counter_time;
    case TD_SET_SCREEN_OFF_MIN: return c->screen_off_min;
    case TD_SET_TOUCH_WAKE_MIN: return c->touch_wake_min;
    case TD_SET_SOUNDS:         return c->sounds;
    case TD_SET_LED_MIRROR:     return c->led_mirror;
    case TD_SET_HISTORY:        return c->history;
    case TD_SET_REC_SOURCE:     return c->rec_source;
    case TD_SET_MIC_VOICE:      return c->mic_voice;
    case TD_SET_MIC_AUTO:       return c->mic_auto;
    case TD_SET_MIC_LEVEL:      return c->mic_level;
    case TD_SET_MIC_WAV:        return c->mic_to;
    case TD_SET_USB_KHZ:        return c->usb_khz;
    case TD_SET_PREREC:         return c->prerec_s;
    case TD_SET_SING_LEVEL:     return c->sing_level;
    case TD_SET_SING_ECHO:      return c->sing_echo;
    default:                    break;
    }
    return 0;
}

static int index_of(const item_t *it)
{
    int32_t v = current(it->which);
    for (int i = 0; i < it->n; i++) if (it->values[i] == v) return i;
    return -1;
}

static void on_item(lv_event_t *e)
{
    const item_t *it = lv_event_get_user_data(e);
    if (it->which == TD_SET_CLOCK) { ui_clock_open(s.scr); return; }
    if (it->which == TD_SET_DEVICES) { ui_devices_open(s.scr); return; }
    if (it->which == TD_SET_WIFI) { ui_wifi_open(s.scr, false); return; }
    if (it->which == TD_SET_SERVER) { ui_server_open(s.scr); return; }
    if (it->which == ERASE) { lv_obj_set_hidden(s.ask, false); return; }
    int i = index_of(it);
    td_setting_change_t c = { it->which, it->values[(i + 1) % it->n] };
    td_post(TD_EVT_UI_SETTING, &c, sizeof c);
}

static void on_keep(lv_event_t *e)    { (void)e; lv_obj_set_hidden(s.ask, true); }
static void on_erase(lv_event_t *e)   { on_keep(e); td_post(TD_EVT_UI_CLEAR_HISTORY, NULL, 0); }
static void on_back(lv_event_t *e)    { (void)e; td_post(TD_EVT_UI_DECK, NULL, 0); }
static void on_bench(lv_event_t *e)   { (void)e; td_post(TD_EVT_UI_WORKBENCH, NULL, 0); }
static void on_rebuild(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_REBUILD_LIBRARY, NULL, 0); }

void ui_settings_refresh(void)
{
    if (!s.scr) return;
    for (size_t k = 0; k < N_ITEMS; k++) {
        int i = index_of(&k_items[k]);
        char b[40], server[22];
        if (k_items[k].which == TD_SET_CLOCK) clock_text(b, sizeof b);
        else if (k_items[k].which == TD_SET_WIFI) snprintf(b, sizeof b, "%s " LV_SYMBOL_RIGHT, net_on() ? "On, when needed" : "Off");
        else if (k_items[k].which == TD_SET_SERVER) snprintf(b, sizeof b, "%s " LV_SYMBOL_RIGHT, !sv_server(server, sizeof server, NULL) ? "Stream or copy from it" : sv_connected() ? "Connected" : "Not connected");
        else if (k_items[k].which == TD_SET_DEVICES) snprintf(b, sizeof b, "Known to the deck " LV_SYMBOL_RIGHT);
        else if (k_items[k].which == ERASE) snprintf(b, sizeof b, "Every page " LV_SYMBOL_RIGHT);
        else if (i >= 0) snprintf(b, sizeof b, "%s", k_items[k].names[i]);
        else snprintf(b, sizeof b, "%ld", (long)current(k_items[k].which));
        ui_label(s.val[k], b);
    }
}

void ui_settings_set_info(const char *storage, const char *about)
{
    if (!s.scr) return;
    if (storage) ui_label(s.storage, storage);
    if (about) ui_label(s.about, about);
}

static lv_obj_t *txt(lv_obj_t *p, int x, int y, int w, const lv_font_t *f, lv_color_t c, const char *t)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_pos(l, x, y);
    if (w) { lv_obj_set_width(l, w); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP); }
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    ui_label(l, t);
    return l;
}

/* embossed label-maker tape: white caps on black, slightly tilted */
static void dymo(lv_obj_t *p, int y, const char *t)
{
    lv_obj_t *tape = lv_obj_create(p);
    lv_obj_remove_style_all(tape);
    lv_obj_set_pos(tape, 8, y);
    lv_obj_set_size(tape, LV_SIZE_CONTENT, 26);
    lv_obj_set_style_bg_color(tape, C_DYMO, 0);
    lv_obj_set_style_bg_opa(tape, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(tape, 12, 0);
    lv_obj_set_style_radius(tape, 2, 0);
    lv_obj_set_style_border_width(tape, 1, 0);
    lv_obj_set_style_border_color(tape, lv_color_hex(0x2A2A31), 0);
    lv_obj_set_style_transform_rotation(tape, -8, 0);         /* 0.8°, stuck on by hand */
    lv_obj_t *l = txt(tape, 0, 0, 0, &lv_font_montserrat_14, lv_color_hex(0xF4F4F4), t);
    lv_obj_set_style_text_letter_space(l, 3, 0);
    lv_obj_center(l);
}

static void answer(lv_obj_t *note, int x, lv_color_t c, const char *t, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_button_create(note);
    lv_obj_set_pos(b, x, 134);
    lv_obj_set_size(b, 178, 46);
    lv_obj_set_style_bg_color(b, c, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_center(txt(b, 0, 0, 0, &lv_font_montserrat_20, C_NOTE, t));
}

static void build_ask(void)
{
    s.ask = lv_obj_create(s.scr);
    lv_obj_remove_style_all(s.ask);
    lv_obj_set_size(s.ask, 800, 480);
    lv_obj_set_style_bg_color(s.ask, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s.ask, LV_OPA_60, 0);
    lv_obj_set_clickable(s.ask, true);
    lv_obj_t *note = lv_obj_create(s.ask);
    lv_obj_remove_style_all(note);
    lv_obj_set_pos(note, 190, 140);
    lv_obj_set_size(note, 420, 200);
    lv_obj_set_style_bg_color(note, C_NOTE, 0);
    lv_obj_set_style_bg_opa(note, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(note, 4, 0);
    lv_obj_set_scrollable(note, false);
    lv_obj_set_style_text_align(txt(note, 20, 24, 380, &lv_font_montserrat_28, C_NOTE_INK, "Erase all history?"), LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(txt(note, 20, 72, 380, &lv_font_montserrat_14, lv_color_hex(0x5E5747),
                                    "Every page, for every year. This can't be undone.\nYour songs and tapes stay."), LV_TEXT_ALIGN_CENTER, 0);
    answer(note, 24, C_NOTE_INK, "KEEP IT", on_keep);
    answer(note, 218, lv_color_hex(0xB3231D), "ERASE", on_erase);
    lv_obj_set_hidden(s.ask, true);
}

lv_obj_t *ui_settings_create(void)
{
    s.scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s.scr, C_FACE, 0);
    lv_obj_set_scrollable(s.scr, false);

    lv_obj_t *bar = lv_obj_create(s.scr);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, 800, 48);
    lv_obj_set_style_bg_color(bar, C_BAR, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_t *back = lv_button_create(bar);
    lv_obj_set_pos(back, 8, 8);
    lv_obj_set_size(back, 108, 32);
    lv_obj_set_style_bg_color(back, C_FACE, 0);
    lv_obj_set_style_border_width(back, 1, 0);
    lv_obj_set_style_border_color(back, C_AMBER3, 0);
    lv_obj_set_style_shadow_width(back, 0, 0);
    lv_obj_add_event_cb(back, on_back, LV_EVENT_CLICKED, NULL);
    lv_obj_center(txt(back, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_LEFT "  DECK"));
    txt(bar, 132, 12, 0, &lv_font_montserrat_20, C_TEXT, "SETTINGS");

    lv_obj_t *wb = lv_button_create(bar);
    lv_obj_set_pos(wb, 540, 8);
    lv_obj_set_size(wb, 160, 32);
    lv_obj_set_style_bg_color(wb, C_FACE, 0);
    lv_obj_set_style_border_width(wb, 1, 0);
    lv_obj_set_style_border_color(wb, C_AMBER3, 0);
    lv_obj_set_style_shadow_width(wb, 0, 0);
    lv_obj_add_event_cb(wb, on_bench, LV_EVENT_CLICKED, NULL);
    lv_obj_center(txt(wb, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_EDIT "  WORKBENCH"));

    s.list = lv_obj_create(s.scr);
    lv_obj_remove_style_all(s.list);
    lv_obj_set_pos(s.list, 0, 48);
    lv_obj_set_size(s.list, 800, 432);
    lv_obj_set_scroll_dir(s.list, LV_DIR_VER);

    int y = 10;
    for (size_t k = 0; k < N_ITEMS; k++) {
        const item_t *it = &k_items[k];
        if (it->group) { if (k) y += 10; dymo(s.list, y, it->group); y += 36; }
        lv_obj_t *row = lv_obj_create(s.list);
        lv_obj_remove_style_all(row);
        lv_obj_set_pos(row, 8, y);
        lv_obj_set_size(row, 784, 52);
        lv_obj_set_style_bg_color(row, C_ROW, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x2A2830), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_clickable(row, true);
        lv_obj_set_scrollable(row, false);
        lv_obj_add_event_cb(row, on_item, LV_EVENT_CLICKED, (void *)it);
        txt(row, 16, 15, 0, &lv_font_montserrat_20, C_TEXT, it->name);
        s.val[k] = txt(row, 420, 15, 0, &lv_font_montserrat_20, C_AMBER, "");
        lv_obj_set_width(s.val[k], 340);
        lv_obj_set_style_text_align(s.val[k], LV_TEXT_ALIGN_RIGHT, 0);
        y += 58;
    }

    y += 10; dymo(s.list, y, "STORAGE"); y += 36;
    s.storage = txt(s.list, 24, y, 520, &lv_font_montserrat_14, C_MUTED, "");
    lv_obj_t *rb = lv_button_create(s.list);
    lv_obj_set_pos(rb, 560, y - 4);
    lv_obj_set_size(rb, 224, 40);
    lv_obj_set_style_bg_color(rb, C_FACE, 0);
    lv_obj_set_style_border_width(rb, 1, 0);
    lv_obj_set_style_border_color(rb, C_AMBER3, 0);
    lv_obj_set_style_shadow_width(rb, 0, 0);
    lv_obj_add_event_cb(rb, on_rebuild, LV_EVENT_CLICKED, NULL);
    lv_obj_center(txt(rb, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_REFRESH "  REBUILD LIBRARY"));
    y += 64;
    dymo(s.list, y, "ABOUT"); y += 36;
    s.about = txt(s.list, 24, y, 760, &lv_font_montserrat_14, C_MUTED, "");
    y += 90;
    lv_obj_t *pad = lv_obj_create(s.list);          /* scroll room below the last line */
    lv_obj_remove_style_all(pad);
    lv_obj_set_pos(pad, 0, y);
    lv_obj_set_size(pad, 1, 1);

    build_ask();
    ui_settings_refresh();
    return s.scr;
}
