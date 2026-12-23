#include "ui/ui.h"
#include "ui/ui_text.h"
#include "ui/ui_cassette.h"
#include "ui/ui_case.h"
#include "ui/ui_browse.h"
#include "ui/ui_settings.h"
#include "ui/ui_wifi.h"
#include "ui/ui_server.h"
#include "ui/ui_devices.h"
#include "ui/ui_radio.h"
#include "radio/radio.h"
#include "ui/ui_history.h"
#include "ui/ui_lyrics.h"
#include "ui/ui_name.h"
#include "ui/ui_next.h"
#include "ui/ui_workbench.h"
#include "ui/ui_inputs.h"
#include "ui/ui_parts.h"
#include "play/play_queue.h"
#include "play/player.h"
#include "lib/library.h"
#include "audio/mic.h"
#include "audio/usb_mic.h"
#include "audio/vu.h"
#include "app/rec_lamp.h"
#include "rec/recorder.h"
#include "board/board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ui";

#define C_BAY     lv_color_hex(0x0E0D10)
#define C_AMBER2  lv_color_hex(0xE8A23C)
#define C_RED_OFF lv_color_hex(0x4A2422)
#define C_KEY_DN  lv_color_hex(0xA29EAA)

enum { VU_SEGS = 47, VU_RED = 40, VU_STEP = 16 };        /* the meter: a long one, right across the deck */
enum { K_REC, K_PLAY, K_REW, K_FF, K_STOP, K_PAUSE, K_SPLIT, K_VOL_DN, K_VOL_UP, K_MON_DN, K_MON_UP, K_COUNT };

static struct {
    lv_obj_t *scr_deck, *scr_browse, *scr_settings, *scr_history, *scr_bench, *scr_inputs, *scr_case, *scr_boot, *blank, *cassette, *status, *src_btn, *src_l, *lamp, *lamp_text, *counter;
    lv_obj_t *batt, *batt_pct, *batt_fill, *batt_bolt;
    bool      batt_shown, on_battery;
    lv_timer_t *vu_timer;
    lv_obj_t *vfd_big, *vfd_codec, *vfd_time, *vfd_msg, *name_btn;
    lv_obj_t *keys[K_COUNT];
    lv_obj_t *mon_row, *mon_btn, *mon_l, *mon_dn, *mon_up;           /* the same place while a phone is recorded */
    lv_obj_t *pair_row, *pair_btn, *pair_l;                          /* likewise, until one is there */
    bool      pairing;
    monitor_t mon;
    lv_obj_t *lvl_row, *lvl_btn, *lvl_mode, *lvl_fader, *lvl_text, *lvl_in, *lvl_in_l, *mon_ic, *mon_ic_l;   /* microphone level, above the meter */
    lv_obj_t *play_row, *words_btn, *words_l, *sing_btn, *sing_l;    /* the same place while playing */
    lv_obj_t *words;
    lv_obj_t *radio_row, *stations_btn;  /* the way to the radio: with nothing on, and while it plays */
    bool      radio, taping, tape_waits; /* a station is on; and is recorded; and that is paused */
    uint16_t  fm;
    char      notice[96];
    lv_obj_t *find_btn, *find_l;        /* on words without times */
    ui_find_t find;
    bool      words_on;                 /* wanted; shown when the song has some */
    sing_t    sing;
    lv_obj_t *vu, *vu_seg[VU_SEGS];
    float     vu_db;                    /* meter ballistics state, dBFS */
    int8_t    vu_lit, wind;             /* player_winding() */
    deck_state_t state;
    td_track_meta_t meta;
    td_codec_info_t codec;
    char source[64];
    /* play side */
    char speaker[64];
    bool speaker_connected;
    lv_obj_t *levels;                       /* a button there while a microphone is the source */
    lv_obj_t *spk_btn, *spk_l, *spk_v;      /* where to; tap for another */
    char     headset[64];          /* the one with a microphone; "": none */
    char     spk_last[64];         /* the Bluetooth one PLAY will call */
    uint32_t peek_until;
    unsigned radio_kbps;                    /* as the directory has it; 0: it doesn't say */
    bool     peek;
    char route[48];
    uint32_t play_pos, queue_pos, queue_len;
    td_play_state_t play_state;
    uint32_t counter_zero;          /* tap the counter to zero it, like the real button */
    uint32_t flash_until;
    uint32_t name_id;                    /* what the pencil beside "SAVED" is for */
    bool blink;
    bool has_art;
    stripes_t stripes;                   /* of that cover */
} u;

/* ---- helpers ------------------------------------------------------------------ */
static lv_obj_t *panel(lv_obj_t *p, int x, int y, int w, int h, lv_color_t bg, int r)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, r, 0);
    lv_obj_set_scrollable(o, false);
    return o;
}

static lv_obj_t *label(lv_obj_t *p, int x, int y, int w, const lv_font_t *f, lv_color_t c, const char *s)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_pos(l, x, y);
    if (w > 0) { lv_obj_set_size(l, w, lv_font_get_line_height(f)); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS); }
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    ui_label(l, s);
    return l;
}

static const char *fmt_ms(char *b, size_t n, uint32_t ms)
{
    uint32_t s = ms / 1000;
    if (s >= 3600) snprintf(b, n, "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
    else snprintf(b, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
    return b;
}

static bool mic_source(void) { return app_settings()->rec_source != REC_SRC_PHONE; }
/* microphones by where they are: the type box, the cassette, and three ways to say it */
typedef struct { const char *type, *tape, *vfd, *hint; } src_text_t;
static const src_text_t *src_text(void)
{
    static const src_text_t t[] = {
        [REC_SRC_MIC] = { "MIC", "Microphones", "Stereo mics", "REC  record with the microphones\nPLAY  play to a speaker" },
        [REC_SRC_USB] = { "USB MIC", "USB microphone", "USB mic", "REC  record with the USB mic\nPLAY  play to a speaker" },
        [REC_SRC_BT]  = { "BT MIC", "Bluetooth headset", "BT mic", "REC  record with the headset\nPLAY  play to a speaker" },
    };
    uint8_t s = app_settings()->rec_source;
    return &t[s >= REC_SRC_MIC && s <= REC_SRC_BT ? s : REC_SRC_MIC];
}
static unsigned mic_kbps(void)
{
    unsigned k = app_settings()->opus_bitrate_kbps;
    return app_mic_voice() && k > 32 ? 32 : k;             /* as recorder.c */
}

/* what a WAV file will hold: known exactly once the microphone is live */
static wav_fmt_t wav_format(void)
{
    if (app_mic_raw()) return mic_raw_format();
    return app_mic_voice() ? (wav_fmt_t){ 16000, 1, 16, false } : (wav_fmt_t){ 48000, 2, 16, false };
}

/* a phone that sends no AAC */
static bool phone_to_opus(void) { return u.codec.sample_rate && u.codec.codec == TD_CODEC_SBC; }

static bool is_rec_role(void) { return u.state == DECK_REC_STANDBY || u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED; }

/* What goes on the card a second, as things are set now. Opus is given its bitrate for all channels together.
 * A phone's AAC is kept as it comes: 256 until one has said. */
static uint32_t rec_kbps(void)
{
    if (!mic_source()) return phone_to_opus() ? app_settings()->opus_bitrate_kbps : u.codec.codec == TD_CODEC_AAC && u.codec.bitrate_kbps ? u.codec.bitrate_kbps : 256;
    if (!app_mic_wav()) return mic_kbps();
    wav_fmt_t f = wav_format();
    if (app_mic_raw() && !(f.rate && is_rec_role())) {      /* it says exactly once it runs; until then: as allowed, its picked inputs */
        usb_inputs_t in;
        usb_mic_inputs(&in);
        const int n = in.channels ? __builtin_popcount(in.picked) : 0;
        f = (wav_fmt_t){ (app_settings()->usb_khz ? app_settings()->usb_khz : 48) * 1000u, (uint8_t)(n ? n : 2), 24, false };
    }
    const uint32_t kbps = f.rate / 1000 * f.channels * f.bits;
    return app_mic_file()[0] == 'F' ? kbps * 6 / 10 : kbps;             /* what FLAC usually comes to */
}
static void tape_left(char *b, size_t n, uint32_t kbps)
{
    uint64_t total, free_bytes;
    if (!board_sd_space(&total, &free_bytes)) { snprintf(b, n, "no card"); return; }
    const unsigned long min = (unsigned long)(free_bytes * 8 / 1000 / kbps / 60);
    snprintf(b, n, min < 60 ? "%lu min of blank tape" : "%lu h of blank tape", min < 60 ? min : min / 60);
}

bool ui_phone_to_opus(void) { return phone_to_opus(); }
void ui_tape_left(char *b, size_t n)
{
    char left[32];
    tape_left(left, sizeof left, rec_kbps());
    if (app_mic_wav()) snprintf(b, n, "%s", left);
    else snprintf(b, n, "%u kbps · %s", (unsigned)rec_kbps(), left);
}

/* ---- keys ------------------------------------------------------------------------ */
static void key_cb(lv_event_t *e)
{
    td_key((td_key_t)(intptr_t)lv_event_get_user_data(e), false);
}

/* REW and F.FWD: a short press skips as it is let go; held, they wind until then */
static void wind_cb(lv_event_t *e)
{
    static bool held;
    const td_key_t k = (td_key_t)(intptr_t)lv_event_get_user_data(e);
    switch (lv_event_get_code(e)) {
    case LV_EVENT_SHORT_CLICKED: td_key(k, false); break;
    case LV_EVENT_LONG_PRESSED:  held = true; td_wind(k == TD_KEY_REW ? -1 : 1); break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:    if (held) { held = false; td_wind(0); } break;
    default: break;
    }
}

#define KEY_H 44
#define KEY_Y 426
/* The keys spring back, as on a deck with full logic: what it is doing is told by the light in a key. sym NULL: the red dot.
 * text NULL: a transport key; everybody knows those symbols */
static lv_obj_t *key(lv_obj_t *p, int x, int w, const char *sym, const char *text, td_key_t k)
{
    lv_obj_t *b = lv_button_create(p);
    lv_obj_set_pos(b, x, KEY_Y);
    lv_obj_set_size(b, w, KEY_H);
    lv_obj_set_ext_click_area(b, 8);                     /* thin, as they were, but not for the finger */
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_bg_color(b, C_KEY, 0);
    lv_obj_set_style_bg_grad_color(b, lv_color_hex(0xB9B5C0), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_border_side(b, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0x6E6A75), 0);
    lv_obj_set_style_border_width(b, 4, 0);
    lv_obj_set_style_bg_color(b, C_KEY_DN, LV_STATE_PRESSED);
    lv_obj_set_style_translate_y(b, 3, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(b, 1, LV_STATE_PRESSED);
    if (k == TD_KEY_REW || k == TD_KEY_FF) lv_obj_add_event_cb(b, wind_cb, LV_EVENT_ALL, (void *)(intptr_t)k);
    else lv_obj_add_event_cb(b, key_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    const bool narrow = w < 60;                          /* the word below the symbol, else beside it */
    lv_obj_t *s = sym ? label(b, 0, 0, 0, narrow ? &lv_font_montserrat_14 : &lv_font_montserrat_20, C_FACE, sym)
                      : panel(b, 0, 0, 18, 18, lv_color_hex(0xE5322B), LV_RADIUS_CIRCLE);
    lv_obj_set_clickable(s, false);                      /* the dot would keep the tap */
    lv_obj_align(s, LV_ALIGN_CENTER, text && !narrow ? -26 : 0, !text ? 5 : narrow ? -8 : 0);
    if (text) lv_obj_align(label(b, 0, 0, 0, &lv_font_montserrat_14, C_FACE, text), LV_ALIGN_CENTER, narrow ? 0 : 14, narrow ? 8 : 0);
    return b;
}

/* ---- the lights in the keys ---- */
static const struct { uint8_t key; uint32_t on, off; } k_light[] = {
    { K_REC, 0xFF3B30, 0x5A2A28 }, { K_PLAY, 0x3DDC6A, 0x24492F }, { K_PAUSE, 0xFFB547, 0x57431F }, { K_REW, 0xFFB547, 0x57431F }, { K_FF, 0xFFB547, 0x57431F },
};
enum { LIGHTS = sizeof k_light / sizeof *k_light, SKIP_MS = 200 };
static lv_obj_t *s_light[LIGHTS];

static void build_lights(void)
{
    for (int i = 0; i < LIGHTS; i++) {
        s_light[i] = panel(u.keys[k_light[i].key], 0, 0, 28, 5, lv_color_hex(k_light[i].off), 2);
        lv_obj_set_clickable(s_light[i], false);
        lv_obj_align(s_light[i], LV_ALIGN_TOP_MID, 0, 5);
        lv_obj_set_style_shadow_color(s_light[i], lv_color_hex(k_light[i].on), 0);
    }
}

static void set_light(int k, bool on)
{
    for (int i = 0; i < LIGHTS; i++) if (k_light[i].key == k) {
        lv_obj_set_style_bg_color(s_light[i], lv_color_hex(on ? k_light[i].on : k_light[i].off), 0);
        lv_obj_set_style_shadow_width(s_light[i], on ? 10 : 0, 0);
    }
}

static bool is_play_role(void) { return u.state == DECK_SPEAKER_PICK || u.state == DECK_PLAYING || u.state == DECK_PAUSED; }
/* not while a file is being written */
static bool source_fixed(void) { return u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED || u.taping; }
static bool radio_on(void) { return u.radio && (u.state == DECK_PLAYING || u.state == DECK_PAUSED); }

static bool recording_lit(void)
{
    return u.state == DECK_RECORDING || (u.taping && (!u.tape_waits || u.blink)) ||
           ((u.state == DECK_REC_STANDBY || u.state == DECK_REC_PAUSED) && u.blink);
}

/* REC and PLAY blink while they wait: for the music, or for the speaker or the station. Microphones begin paused */
static void lights(void)
{
    const bool waits = u.state == DECK_PAUSED && u.play_state == TD_PLAY_WAITING;
    set_light(K_REC, recording_lit());
    set_light(K_PLAY, u.state == DECK_RECORDING || u.state == DECK_PLAYING || (waits && u.blink));
    set_light(K_PAUSE, u.state == DECK_REC_PAUSED || (u.state == DECK_REC_STANDBY && mic_source()) || (u.state == DECK_PAUSED && !waits) || (u.taping && u.tape_waits));
}

/* three times as fast is all: beyond that the spokes seem to go the other way */
static void reels(void)
{
    const bool on = u.state == DECK_RECORDING || (u.state == DECK_PLAYING && (!u.radio || (u.taping && !u.tape_waits)));
    ui_cassette_set_spinning(u.cassette, on && u.wind ? 3 * u.wind : on);
}

/* the message line when nothing passes by */
static void msg_rest(void)
{
    char saved[48];
    snprintf(saved, sizeof saved, "%u SONGS SAVED ON THIS TAPE", (unsigned)recorder_saved_count());
    ui_label(u.vfd_msg, u.notice[0] ? u.notice : recorder_saved_count() ? saved : "");
}

#define SCREEN_OFF_MS 60000
#define PEEK_MS       10000                  /* on a dark screen, each new song is shown for this long */

static _Atomic bool s_dark;                /* the power task asks */

static void set_blank(bool on)
{
    if (on) board_backlight(false);
    lv_obj_set_hidden(u.blank, !on);
    if (on) lv_obj_move_foreground(u.blank);
    /* nobody is looking: no meters */
    if (on) lv_timer_pause(u.vu_timer); else lv_timer_resume(u.vu_timer);
    ui_inputs_pause(on);
    board_panel(!on);
    s_dark = on;
    if (on) return;
    lv_refr_now(NULL);                  /* the old picture is still in memory */
    board_backlight(true);
}

bool ui_is_dark(void) { return s_dark; }

/* A new song: whoever looks up sees what it is. Not a touch: the minute isn't counted again. */
static void peek(const char *title, const char *artist)
{
    if (!title[0] || (!strcmp(title, u.meta.title) && !strcmp(artist, u.meta.artist))) return;
    u.peek_until = lv_tick_get() + PEEK_MS;
    u.peek = true;                          /* once the new title is on the label */
}
static void peek_now(void)
{
    if (u.peek && !lv_obj_is_hidden(u.blank)) set_blank(false);
    u.peek = false;
}

/* ---- battery ---------------------------------------------------------------------------
 * Sits on the top layer, at the right end of the bar that every screen has, so one widget
 * serves every screen. Hidden when no battery is connected. */
#define BATT_X 714
#define BATT_FILL_W 22
static void build_battery(void)
{
    u.batt = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(u.batt);
    lv_obj_set_pos(u.batt, BATT_X, 14);
    lv_obj_set_size(u.batt, 74, 20);
    lv_obj_set_clickable(u.batt, false);
    lv_obj_set_scrollable(u.batt, false);
    u.batt_pct = label(u.batt, 0, 2, 42, &lv_font_montserrat_14, C_AMBER, "");
    lv_obj_set_style_text_align(u.batt_pct, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_t *body = panel(u.batt, 45, 3, BATT_FILL_W + 4, 14, C_BAR, 3);
    lv_obj_set_style_border_width(body, 1, 0);
    lv_obj_set_style_border_color(body, C_TEXT, 0);
    lv_obj_set_clickable(body, false);
    panel(u.batt, 45 + BATT_FILL_W + 4, 7, 2, 6, C_TEXT, 0);
    u.batt_fill = panel(body, 1, 1, BATT_FILL_W, 10, C_AMBER, 1);
    u.batt_bolt = label(body, 0, 0, 0, &lv_font_montserrat_14, C_TEXT, LV_SYMBOL_CHARGE);
    lv_obj_center(u.batt_bolt);
    lv_obj_set_hidden(u.batt, true);
}

static void refresh_battery(void)
{
    static uint32_t read_at;
    uint32_t now = lv_tick_get();
    if (!u.batt || (read_at && now - read_at < 5000)) return;
    read_at = now ? now : 1;
    board_battery_t v;
    bool shown = board_battery_read(&v);
    u.on_battery = shown && v.on_battery;
    if (shown) {
        char b[8];
        snprintf(b, sizeof b, "%u%%", (unsigned)v.percent);
        ui_label(u.batt_pct, b);
        bool low = v.percent <= 15 && !v.charging;
        lv_obj_set_style_text_color(u.batt_pct, low ? C_RED : C_AMBER, 0);
        lv_obj_set_style_bg_color(u.batt_fill, low ? C_RED : v.charging ? C_AMBER3 : C_AMBER, 0);
        int w = (v.percent * BATT_FILL_W + 50) / 100;
        lv_obj_set_width(u.batt_fill, w < 1 ? 1 : w);
        lv_obj_set_hidden(u.batt_bolt, !v.charging);
    }
    if (shown == u.batt_shown) return;
    /* make room for it on the deck's status line */
    u.batt_shown = shown;
    lv_obj_set_hidden(u.batt, !shown || ui_case_is_open());
    lv_obj_set_x(u.status, shown ? 480 : 500);
    lv_obj_set_width(u.status, shown ? 226 : 284);
}

/* ---- the cover, and the case of the tape --------------------------------------------- */
static bool case_fits(void) { return (u.state == DECK_PLAYING || u.state == DECK_PAUSED) && !u.radio; }

static void refresh_stripes(void)
{
    /* in the colours of the cover while a tape plays; a tape being recorded, the radio and songs without one have the deck's own */
    ui_cassette_set_stripes(u.cassette, u.has_art && case_fits() ? &u.stripes : NULL);
}

static void set_art(artwork_t *a)               /* takes ownership */
{
    u.has_art = a != NULL;
    if (a) u.stripes = a->stripes;
    ui_cassette_set_art(u.cassette, a ? a->small : NULL, a ? a->sw : 0, a ? a->sh : 0);
    ui_case_set_art(a);
    refresh_stripes();
}

static void case_away(void)
{
    if (!ui_case_is_open()) return;
    lv_screen_load_anim(u.scr_deck, LV_SCREEN_LOAD_ANIM_MOVE_BOTTOM, 200, 0, false);
}

static bool case_song(int step)
{
    if (step > 0) { td_key(TD_KEY_FF, false); return true; }
    /* REW goes to the start of this song first; a hand that takes the case away wants the one before */
    for (uint32_t at = queue_pos(); at--;) {
        const uint32_t id = queue_id(at);
        if (library_has(id)) { player_jump(at, id); return true; }
    }
    td_key(TD_KEY_REW, false);
    return false;
}

static void case_volume(int step) { td_key(step > 0 ? TD_KEY_VOL_UP : TD_KEY_VOL_DOWN, false); }
static void case_pause(void)      { td_key(TD_KEY_PAUSE, false); }

static void refresh_case(void)
{
    const bool open = ui_case_is_open(), hide = open || !u.batt_shown;      /* the battery would lie on the picture */
    if (u.batt && lv_obj_is_hidden(u.batt) != hide) lv_obj_set_hidden(u.batt, hide);
    if (!open) return;
    const uint8_t repeat = app_settings()->repeat;
    queue_view_t v;
    queue_view(repeat, &v);
    const case_now_t n = {
        .pos_ms = u.play_pos, .duration_ms = u.meta.duration_ms,
        .turning = u.state == DECK_PLAYING, .paused = u.state == DECK_PAUSED && u.play_state != TD_PLAY_WAITING,
        .next = v.next != QUEUE_NONE ? library_text(v.next, LIB_TITLE) : NULL,
        .say = u.flash_until || u.notice[0] ? lv_label_get_text(u.vfd_msg) : NULL,
        .can_next = queue_next(repeat, true) != QUEUE_NONE,
    };
    ui_case_now(&n);
}

static void photo_cb(lv_event_t *e)
{
    (void)e;
    if (!case_fits() || !ui_case_ready() || !ui_case_open()) return;
    lv_screen_load_anim(u.scr_case, LV_SCREEN_LOAD_ANIM_MOVE_TOP, 200, 0, false);
    refresh_case();
}

/* ---- refresh ------------------------------------------------------------------------ */
static void refresh_status(void)
{
    char left[32], b[160];
    refresh_battery();
    tape_left(left, sizeof left, !radio_on() ? rec_kbps() : u.radio_kbps ? u.radio_kbps : 128);     /* there REC tapes the station */
    ui_cassette_set_left(u.cassette, left);
    const deck_settings_t *cfg = app_settings();
    const bool direct = !phone_to_opus();
    char mode[48];
    /* how it is connected goes as a symbol, as in the list; the deck's own microphones have none */
    const char *by = cfg->rec_source == REC_SRC_USB ? LV_SYMBOL_USB "  " : cfg->rec_source == REC_SRC_MIC ? "" : LV_SYMBOL_BLUETOOTH "  ";
    if (app_mic_wav()) snprintf(mode, sizeof mode, "%sMIC · %s  " LV_SYMBOL_DOWN, by, app_mic_file());
    else if (mic_source()) snprintf(mode, sizeof mode, "%sMIC · OPUS %u  " LV_SYMBOL_DOWN, by, mic_kbps());
    else if (direct) snprintf(mode, sizeof mode, "%sBLUETOOTH · M4A  " LV_SYMBOL_DOWN, by);
    else snprintf(mode, sizeof mode, "%sBLUETOOTH OPUS " LV_SYMBOL_DOWN, by);
    ui_label(u.src_l, mode);
    ui_cassette_set_type(u.cassette, radio_on() ? "RADIO" : mic_source() ? src_text()->type : direct ? "TYPE I" : "TYPE II");
    lv_obj_set_style_opa(u.src_btn, source_fixed() ? LV_OPA_60 : LV_OPA_COVER, 0);
    const bool levels = mic_source() && (u.state == DECK_STOPPED || is_rec_role());
    const int x = levels ? 572 : 480, w = (u.batt_shown ? 706 : 784) - x;
    lv_obj_set_hidden(u.levels, !levels);
    lv_obj_set_x(u.spk_btn, x);
    lv_obj_set_width(u.spk_btn, w);
    lv_obj_set_width(u.spk_l, w - 44);
    lv_obj_set_hidden(u.spk_btn, is_rec_role());
    lv_obj_set_hidden(u.status, !is_rec_role());
    if (u.state == DECK_STOPPED) {
        const bool usb = cfg->output == OUT_USB, here = cfg->output == OUT_BOARD;
        snprintf(b, sizeof b, "%s%s", usb ? LV_SYMBOL_USB "  " : here ? "" : LV_SYMBOL_BLUETOOTH "  ",
                 usb ? "USB speaker" : here ? "This device" : u.spk_last[0] ? u.spk_last : "PICK A SPEAKER");
        ui_label(u.spk_l, b);
        return;
    }
    if (is_play_role()) {
        const bool usb = cfg->output == OUT_USB, here = cfg->output == OUT_BOARD;
        snprintf(b, sizeof b, "%s%s%s", usb ? LV_SYMBOL_USB "  " : here ? "" : LV_SYMBOL_BLUETOOTH "  ",
                 here ? "This device" : u.speaker[0] ? u.speaker : "PICK A SPEAKER", here || u.speaker_connected || !u.speaker[0] ? "" : usb ? ": unplugged" : "…");
        ui_label(u.spk_l, b);
        return;
    }
    if (mic_source())
        b[0] = 0;
    else
        snprintf(b, sizeof b, "BT %s",
                 u.source[0] ? u.source : u.state != DECK_REC_STANDBY ? "IDLE" : !u.pairing ? "WAITING" : u.batt_shown ? "VISIBLE" : "VISIBLE AS \"TAPE DECK\"");
    ui_label(u.status, b);
}

static void refresh_label(void)
{
    bool rec = u.state == DECK_REC_STANDBY || u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED;
    char title[TD_META_STR + 8], sub[2 * TD_META_STR + 8], foot[24];
    if (radio_on()) {
        const bool song = u.meta.title[0];
        snprintf(title, sizeof title, "%s", song ? u.meta.title : u.meta.album);
        snprintf(sub, sizeof sub, "%s%s%s", song ? u.meta.artist : "", song && u.meta.artist[0] ? " · " : "", song ? u.meta.album : "Internet radio");
    } else if (u.meta.title[0]) {
        snprintf(title, sizeof title, "%s", u.meta.title);
        snprintf(sub, sizeof sub, "%s%s%s", u.meta.artist, u.meta.album[0] ? " · " : "", u.meta.album);
    } else if (is_play_role()) {
        snprintf(title, sizeof title, "Side B");
        snprintf(sub, sizeof sub, "Tap the cassette to pick a song");
    } else if (rec) {
        snprintf(title, sizeof title, "Tape %02u", (unsigned)recorder_tape_no());
        snprintf(sub, sizeof sub, "%s", mic_source() ? src_text()->tape : u.state == DECK_REC_STANDBY ? "waiting for music…" : "");
    } else {
        snprintf(title, sizeof title, "Side A");
        snprintf(sub, sizeof sub, "Press REC to record");
    }
    if (radio_on() && u.taping) snprintf(foot, sizeof foot, "TAPE %02u", (unsigned)recorder_tape_no());
    else if (radio_on() && u.fm) snprintf(foot, sizeof foot, "%u.%u FM", u.fm / 10, u.fm % 10);
    else if (radio_on()) foot[0] = 0;
    else if (is_play_role() && u.queue_len) snprintf(foot, sizeof foot, "%u / %u", (unsigned)u.queue_pos + 1, (unsigned)u.queue_len);
    else if (u.meta.track_no && u.meta.track_total) snprintf(foot, sizeof foot, "%u / %u", u.meta.track_no, u.meta.track_total);
    else snprintf(foot, sizeof foot, "TAPE %02u", (unsigned)recorder_tape_no());
    ui_cassette_set_label(u.cassette, title, sub);
    ui_cassette_set_footer(u.cassette, foot);
    refresh_stripes();
    if (!case_fits()) { case_away(); return; }
    const case_label_t l = { .title = title, .artist = u.meta.artist, .album = u.meta.album, .track = foot };
    ui_case_set_label(&l);
}

static void refresh_codec(void)
{
    char b[64];
    if (is_play_role()) {
        ui_label(u.vfd_codec, u.route[0] ? u.route : (u.speaker_connected ? "" : "PLAY TO A SPEAKER"));
        return;
    }
    if (app_mic_wav()) {
        wav_fmt_t f = wav_format();
        if (app_mic_raw() && f.rate) snprintf(b, sizeof b, "%u ch  %u bit  %u kHz", f.channels, f.bits, (unsigned)(f.rate / 1000));
        else snprintf(b, sizeof b, "%s " LV_SYMBOL_RIGHT " %s", app_mic_voice() ? "Voice filter" : src_text()->vfd, app_mic_file());
        ui_label(u.vfd_codec, u.state == DECK_STOPPED ? "" : b);
        return;
    }
    if (mic_source()) {
        snprintf(b, sizeof b, "%s " LV_SYMBOL_RIGHT " Opus %u", app_mic_voice() ? "Voice filter" : src_text()->vfd, mic_kbps());
        ui_label(u.vfd_codec, u.state == DECK_STOPPED ? "" : b);
        return;
    }
    if (!u.codec.sample_rate) { ui_label(u.vfd_codec, u.source[0] ? u.source : ""); return; }
    const deck_settings_t *cfg = app_settings();
    unsigned khz = (unsigned)((u.codec.sample_rate + 500) / 1000);
    if (u.codec.codec == TD_CODEC_AAC)
        snprintf(b, sizeof b, "AAC %u kHz " LV_SYMBOL_RIGHT " .m4a  " LV_SYMBOL_OK, khz);
    else
        snprintf(b, sizeof b, "SBC %u kHz " LV_SYMBOL_RIGHT " Opus %u", khz, (unsigned)cfg->opus_bitrate_kbps);
    ui_label(u.vfd_codec, b);
}

/* the pencil beside "SAVED …"; LIB_NONE takes it away */
static void name_offer(uint32_t id)
{
    u.name_id = id;
    lv_obj_set_hidden(u.name_btn, id == LIB_NONE);
    lv_obj_set_width(u.vfd_msg, id == LIB_NONE ? 236 : 184);
    lv_obj_set_y(u.name_btn, lv_obj_get_y_aligned(u.vfd_msg) + 1);
}
static void name_cb(lv_event_t *e) { (void)e; const uint32_t id = u.name_id; name_offer(LIB_NONE); ui_name_song(id); }

/* while playing, what comes next shares its place with passing messages */
static void refresh_next(void)
{
    bool play = u.state == DECK_PLAYING || u.state == DECK_PAUSED;
    const bool list = play && u.queue_len && !u.radio, say = u.flash_until || u.notice[0];
    bool line = list && !say;
    ui_next_show(list, line);
    ui_next_poll();
    /* with the RADIO button there it has the place of the hint */
    const bool hint = !lv_obj_is_hidden(u.radio_row) && !say;
    lv_obj_set_hidden(u.vfd_msg, line || hint);
    lv_obj_set_y(u.vfd_time, !lv_obj_is_hidden(u.radio_row) && say ? -100 : 86);
    lv_obj_set_style_text_color(u.vfd_msg, u.notice[0] && !u.flash_until ? C_RED : C_AMBER3, 0);
}

/* AUTO: the chip sets the level. MANUAL: a fader, set against the meter below it. */
static void refresh_level(void)
{
    const deck_settings_t *cfg = app_settings();
    bool rec = u.state == DECK_REC_STANDBY || u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED;
    bool show = rec && mic_source();
    lv_obj_set_hidden(u.lvl_row, !show);
    bool play = u.state == DECK_PLAYING || u.state == DECK_PAUSED;
    lv_obj_set_hidden(u.play_row, !play);
    lv_obj_set_hidden(u.radio_row, u.state != DECK_STOPPED && u.state != DECK_SPEAKER_PICK);
    lv_obj_set_hidden(u.words_btn, u.radio);
    lv_obj_set_hidden(u.stations_btn, !u.radio);
    const bool phone = rec && !mic_source();
    const bool alone = u.state == DECK_REC_STANDBY && phone && !u.source[0];
    lv_obj_set_hidden(u.mon_row, !phone || alone);
    lv_obj_set_hidden(u.pair_row, !alone);
    up_lit(u.pair_btn, u.pair_l, u.pairing);
    ui_label(u.pair_l, u.pairing ? "PAIRING: TAP TO STOP" : "PAIR A NEW PHONE");
    up_lit(u.mon_btn, u.mon_l, u.mon != MON_OFF);
    ui_label(u.mon_l, u.mon == MON_USB ? "MONITOR: USB" : u.mon == MON_BOARD ? "MONITOR: DECK" : "MONITOR");
    lv_obj_set_state(u.mon_dn, LV_STATE_DISABLED, u.mon == MON_OFF);
    lv_obj_set_state(u.mon_up, LV_STATE_DISABLED, u.mon == MON_OFF);
    up_lit(u.mon_ic, u.mon_ic_l, u.mon != MON_OFF);
    const bool hear = show && u.mon != MON_OFF;         /* there is nothing to wind on a microphone's tape: its keys are the volume */
    lv_obj_set_hidden(u.keys[K_REW], hear);
    lv_obj_set_hidden(u.keys[K_FF], hear);
    lv_obj_set_hidden(u.keys[K_MON_DN], !hear);
    lv_obj_set_hidden(u.keys[K_MON_UP], !hear);
    lv_obj_set_y(u.vfd_msg, u.state == DECK_STOPPED || u.state == DECK_SPEAKER_PICK ? 92 : show || play || phone ? 106 : 150);
    refresh_next();
    bool have = play && ui_lyrics_have();
    const bool ask = !have && u.find != FIND_CANT;
    ui_label(u.words_l, !ask ? LV_SYMBOL_LIST "  LYRICS" : u.find == FIND_BUSY ? "SEARCHING" : "FIND LYRICS");
    lv_obj_set_state(u.words_btn, LV_STATE_DISABLED, ask ? u.find == FIND_BUSY : !have);
    lv_obj_set_hidden(u.find_btn, ui_lyrics_timed() || u.find == FIND_CANT);
    ui_lyrics_room(u.find == FIND_CANT ? 0 : 58);
    ui_label(u.find_l, u.find == FIND_BUSY ? "SEARCHING" : "FIND TIMED LYRICS");
    lv_obj_set_state(u.find_btn, LV_STATE_DISABLED, u.find == FIND_BUSY);
    up_lit(u.words_btn, u.words_l, have && u.words_on);
    lv_obj_set_hidden(u.words, !(have && u.words_on));
    ui_label(u.sing_l, u.sing == SING_USB ? "USB MIC" : u.sing == SING_BOARD ? "DECK MICS" : "SING");
    up_lit(u.sing_btn, u.sing_l, u.sing != SING_OFF);
    if (!show) return;
    /* to WAV nothing rides the level: there are only the gains on the inputs screen */
    bool raw = app_mic_raw(), inputs = app_inputs();
    lv_obj_set_hidden(u.lvl_btn, raw);
    ui_label(u.lvl_mode, cfg->mic_auto ? "AUTO" : "MANUAL");
    lv_obj_set_hidden(u.lvl_in, !inputs);
    if (inputs) {
        char b[40];
        usb_inputs_t in;
        usb_mic_inputs(&in);
        snprintf(b, sizeof b, "INPUTS %d/%d", __builtin_popcount(in.picked), in.channels);
        ui_label(u.lvl_in_l, b);
        lv_obj_set_x(u.lvl_in, raw ? 12 : 92);
        lv_obj_set_width(u.lvl_in, raw ? 188 : 108);
        lv_obj_set_hidden(u.lvl_fader, true);
        lv_obj_set_hidden(u.lvl_text, true);
        return;
    }
    lv_obj_set_hidden(u.lvl_fader, cfg->mic_auto);
    lv_obj_set_hidden(u.lvl_text, !cfg->mic_auto);
    if (!lv_obj_has_state(u.lvl_fader, LV_STATE_PRESSED)) lv_slider_set_value(u.lvl_fader, cfg->mic_level, LV_ANIM_OFF);
}

static void refresh_state(void)
{
    static const char *big[] = {
        [DECK_BOOT] = "", [DECK_STOPPED] = "STOPPED", [DECK_REC_STANDBY] = "READY",
        [DECK_RECORDING] = "RECORDING", [DECK_REC_PAUSED] = "REC PAUSE", [DECK_SPEAKER_PICK] = "SELECT",
        [DECK_PLAYING] = "PLAYING", [DECK_PAUSED] = "PAUSED",
    };
    ui_label(u.vfd_big, u.state == DECK_PAUSED && u.play_state == TD_PLAY_WAITING ? (u.radio ? "TUNING" : "WAITING") : big[u.state]);
    if (radio_on() && u.state == DECK_PLAYING) ui_label(u.vfd_big, u.taping ? (u.tape_waits ? "REC PAUSE" : "RECORDING") : "ON AIR");
    bool rec = u.state == DECK_REC_STANDBY || u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED;
    ui_label(u.lamp_text, rec ? (u.state == DECK_REC_STANDBY ? "STANDBY" : "REC") : "REC");
    if (u.keys[K_VOL_UP]) {             /* SPLIT only matters while recording, volume only while playing */
        lv_obj_set_hidden(u.keys[K_SPLIT], is_play_role());
        lv_obj_set_hidden(u.keys[K_VOL_DN], !is_play_role());
        lv_obj_set_hidden(u.keys[K_VOL_UP], !is_play_role());
    }
    lights();
    /* the radio turns no tape, unless it is recorded */
    reels();
    if (u.state == DECK_STOPPED || u.state == DECK_SPEAKER_PICK) {
        u.route[0] = 0;
        u.queue_len = 0;
        u.play_pos = 0;
    }
    if (u.state == DECK_SPEAKER_PICK) {
        memset(&u.meta, 0, sizeof u.meta);
        set_art(NULL);
        ui_label(u.vfd_time, u.speaker_connected ? "Tap the cassette for the library" : "Tap the top right corner to pick a speaker");
    } else if (u.state == DECK_PAUSED && u.play_state == TD_PLAY_WAITING && !u.radio) {
        ui_label(u.vfd_time, "Waiting for the speaker…");
    }
    if (u.state == DECK_STOPPED) {
        memset(&u.meta, 0, sizeof u.meta);
        memset(&u.codec, 0, sizeof u.codec);
        set_art(NULL);
        ui_label(u.vfd_time, mic_source() ? src_text()->hint : "REC  record from your phone\nPLAY  play to a speaker");
    } else if (u.state == DECK_REC_STANDBY && mic_source()) {
        ui_label(u.vfd_time, "Press PAUSE to start the tape");
    } else if (u.state == DECK_REC_STANDBY && !u.source[0]) {
        ui_label(u.vfd_time, u.pairing ? "On your phone, pick \"Tape Deck\"" : "Waiting for your phone");
    }
    refresh_label();
    refresh_status();
    refresh_codec();
    refresh_level();
}

/* 4 Hz: counter, lamp, reel progress, message timeout */
static void tick_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t now = lv_tick_get();
    u.blink = !u.blink;
    const bool lamp_on = recording_lit();
    lights();
    lv_obj_set_style_bg_color(u.lamp, lamp_on ? C_RED : C_RED_OFF, 0);
    lv_obj_set_style_shadow_width(u.lamp, lamp_on ? 12 : 0, 0);
    rec_lamp_set(lamp_on && app_settings()->led_mirror);

    bool play = is_play_role();
    /* listening to the radio moves no tape, so nothing to count */
    uint32_t total = !play || u.taping ? recorder_elapsed_ms() : radio_on() ? 0 : u.play_pos, track = recorder_track_ms();
    char b[64], t1[16], t2[16];
    if (total < u.counter_zero) u.counter_zero = 0;       /* new song / new tape */
    uint32_t shown = total - u.counter_zero;
    if (app_settings()->counter_time) {
        unsigned sec = (unsigned)(shown / 1000);
        if (sec >= 6000) snprintf(b, sizeof b, "%u:%02u", sec / 3600, sec / 60 % 60);
        else snprintf(b, sizeof b, "%u:%02u", sec / 60, sec % 60);
    } else {
        /* Mechanical counter: about 600 counts per 45-minute side, like a real deck. */
        snprintf(b, sizeof b, "%03lu", (unsigned long)((shown / 1000) * 10 / 45 % 1000));
    }
    ui_label(u.counter, b);
    /* blank the screen when idle (black, and dark where the board can switch the light). While
     * recording or playing the cassette shows the track, so it stays on, unless the board is
     * running from its battery. The idle time counts from the last touch or key, or from when the
     * tape stopped or the power was unplugged, whichever is later. */
    static uint32_t busy_at;
    bool busy = (u.state == DECK_RECORDING || u.state == DECK_PLAYING) && !u.on_battery;
    if (busy) busy_at = now;
    uint32_t quiet = lv_display_get_inactive_time(NULL);
    if (now - busy_at < quiet) quiet = now - busy_at;
    bool idle = !busy && quiet > SCREEN_OFF_MS && (int32_t)(now - u.peek_until) >= 0;
    if (idle != !lv_obj_is_hidden(u.blank)) set_blank(idle);
    if (mic_clipped() && !lv_obj_is_hidden(u.lvl_row) && !u.flash_until) {
        ui_label(u.vfd_msg, app_settings()->mic_auto ? "TOO LOUD" : "TOO LOUD: turn it down");
        u.flash_until = now + 1500;
    }
    const bool served = !radio_on() && library_served(player_current_id());
    if ((radio_on() || served) && u.state == DECK_PAUSED && u.play_state == TD_PLAY_WAITING) {
        const radio_state_t rs = radio_state();
        ui_label(u.vfd_time, rs == RADIO_JOINING || (rs == RADIO_AGAIN && radio_trouble() == RADIO_NO_WIFI) ? "Waiting for the Wi-Fi…" : rs == RADIO_AGAIN ? "The connection broke: trying again…"
                           : rs != RADIO_ON && rs != RADIO_DONE ? (served ? "Asking the server for the song…" : "Looking for the station…") : !u.speaker_connected ? "Waiting for the speaker…" : "Nearly there…");
    } else if (u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED || (u.taping && u.state == DECK_PLAYING)) {
        snprintf(b, sizeof b, "TRACK %s  TOTAL %s", fmt_ms(t1, sizeof t1, track), fmt_ms(t2, sizeof t2, total));
        ui_label(u.vfd_time, b);
        float p = u.meta.duration_ms ? (float)track / (float)u.meta.duration_ms : (float)(total % 2700000) / 2700000.0f;
        ui_cassette_set_progress(u.cassette, p);
    } else if (u.state == DECK_REC_STANDBY && mic_source()) {
        const unsigned kept = (unsigned)((recorder_ready_ms() + 500) / 1000);
        const bool room = !lv_label_get_text(u.vfd_msg)[0];                 /* a message takes the second line */
        snprintf(b, sizeof b, kept && room ? "Press PAUSE to start the tape\nThe last %u s will be on it" : "Press PAUSE to start the tape", kept);
        ui_label(u.vfd_time, b);
    } else if (radio_on()) {
        snprintf(b, sizeof b, u.state == DECK_PLAYING ? "LISTENING  %s" : "PLAY goes on with what is on then", fmt_ms(t1, sizeof t1, u.play_pos));
        ui_label(u.vfd_time, b);
        ui_cassette_set_progress(u.cassette, 0);
    } else if (play && u.meta.title[0]) {
        snprintf(b, sizeof b, "%s / %s", fmt_ms(t1, sizeof t1, u.play_pos), fmt_ms(t2, sizeof t2, u.meta.duration_ms));
        if (u.state == DECK_PLAYING || (u.state == DECK_PAUSED && u.play_state != TD_PLAY_WAITING)) ui_label(u.vfd_time, b);
        ui_cassette_set_progress(u.cassette, u.meta.duration_ms ? (float)u.play_pos / (float)u.meta.duration_ms : 0);
    }
    if (u.flash_until && (int32_t)(now - u.flash_until) > 0) {
        u.flash_until = 0;
        name_offer(LIB_NONE);
        msg_rest();
    }
    refresh_next();
    refresh_case();
    static uint32_t last_status;
    if (now - last_status > 10000) { last_status = now; refresh_status(); }
}

/* 30 Hz: meter ballistics (fast attack, ~300 ms release) and segment refresh */
static void vu_cb(lv_timer_t *t)
{
    (void)t;
    if (!lv_obj_is_hidden(u.blank)) return;             /* nobody is looking */
    const int8_t wind = (int8_t)player_winding();
    if (wind != u.wind) {
        u.wind = wind;
        set_light(K_REW, wind < 0);
        set_light(K_FF, wind > 0);
        reels();
    }
    if (!lv_obj_is_hidden(u.words)) ui_lyrics_at(player_heard_ms());
    int16_t db = -600;
    bool fresh = vu_take(&db);
    bool live = u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED || u.state == DECK_REC_STANDBY ||
                u.state == DECK_PLAYING;
    float target = fresh && live ? db / 10.0f : -60.0f;
    u.vu_db += (target - u.vu_db) * (target > u.vu_db ? 0.65f : 0.10f);
    /* -36 … 0 dBFS */
    int lit = (int)((u.vu_db + 36.0f) * VU_SEGS / 36.0f + 0.5f);
    lit = lit < 0 ? 0 : lit > VU_SEGS ? VU_SEGS : lit;
    if (lit == u.vu_lit) return;
    const int from = LV_MIN(lit, u.vu_lit), to = LV_MAX(lit, u.vu_lit);
    lv_area_t a;                                        /* in one go: many small areas would redraw the whole screen */
    lv_obj_get_coords(u.vu_seg[from], &a);
    a.x2 += (to - 1 - from) * VU_STEP;
    lv_obj_invalidate_area(u.vu, &a);
    for (int i = from; i < to; i++) {
        bool on = i < lit;
        lv_color_t col = i >= VU_RED ? (on ? C_RED : C_RED_OFF) : (on ? C_AMBER : lv_color_hex(0x3A2A12));
        lv_obj_set_style_bg_color(u.vu_seg[i], col, 0);
    }
    u.vu_lit = (int8_t)lit;
}

/* ---- screens ------------------------------------------------------------------------- */
static void counter_cb(lv_event_t *e)
{
    (void)e;
    td_post(TD_EVT_UI_COUNTER_RESET, NULL, 0);
}

static void gear_cb(lv_event_t *e)
{
    (void)e;
    td_post(TD_EVT_UI_SETTINGS, NULL, 0);
}

static void lvl_mode_cb(lv_event_t *e)
{
    (void)e;
    td_setting_change_t c = { TD_SET_MIC_AUTO, !app_settings()->mic_auto };
    td_post(TD_EVT_UI_SETTING, &c, sizeof c);
}

static void lvl_fader_cb(lv_event_t *e)
{
    (void)e;
    td_setting_change_t c = { TD_SET_MIC_LEVEL, lv_slider_get_value(u.lvl_fader) };
    if (c.value != app_settings()->mic_level) td_post(TD_EVT_UI_SETTING, &c, sizeof c);
}

static void monitor_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_MONITOR, NULL, 0); }
static void pair_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_PAIR, NULL, 0); }
static void mon_vol_cb(lv_event_t *e) { td_key((td_key_t)(intptr_t)lv_event_get_user_data(e), false); }
static void source_cb(lv_event_t *e) { (void)e; if (source_fixed()) ui_flash("Stop recording to change this"); else ui_devices_source(u.scr_deck); }
static void levels_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_LEVELS, NULL, 0); }
static void speakers_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_SPEAKERS, NULL, 0); }
static void inputs_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_INPUTS, NULL, 0); }
static void find_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_FIND_WORDS, NULL, 0); }
static void words_cb(lv_event_t *e)
{
    if (!ui_lyrics_have()) { find_cb(e); return; }
    u.words_on = !u.words_on;
    refresh_level();
}
static void sing_cb(lv_event_t *e)  { (void)e; td_post(TD_EVT_UI_SING, NULL, 0); }

static void radio_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_RADIO, NULL, 0); }

static void history_cb(lv_event_t *e)
{
    (void)e;
    td_post(TD_EVT_UI_HISTORY, NULL, 0);
}

static void blank_cb(lv_event_t *e)
{
    (void)e;
    lv_display_trigger_activity(NULL);
    set_blank(false);
}

static void cassette_cb(lv_event_t *e)
{
    (void)e;
    bool rec = u.state == DECK_REC_STANDBY || u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED;
    if (!rec) td_post(TD_EVT_UI_BROWSE, NULL, 0);
}

static void build_deck(void)
{
    u.scr_deck = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(u.scr_deck, C_FACE, 0);
    lv_obj_set_scrollable(u.scr_deck, false);

    lv_obj_t *bar = panel(u.scr_deck, 0, 0, 800, 48, C_BAR, 0);
    label(bar, 16, 6, 0, &lv_font_montserrat_20, C_TEXT, "TAPE DECK");
    label(bar, 16, 28, 0, &lv_font_montserrat_14, C_MUTED, "STEREO CASSETTE DECK");
    /* what REC records, and to what: a list. A drop-down like the output at the other end */
    u.src_btn = lv_button_create(bar);
    lv_obj_set_pos(u.src_btn, 200, 8);
    lv_obj_set_size(u.src_btn, 184, 32);
    lv_obj_set_style_bg_color(u.src_btn, lv_color_hex(0x1A191D), 0);
    lv_obj_set_style_bg_color(u.src_btn, lv_color_hex(0x34333A), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(u.src_btn, 1, 0);
    lv_obj_set_style_border_color(u.src_btn, C_AMBER3, 0);
    lv_obj_set_style_radius(u.src_btn, 4, 0);
    lv_obj_set_style_shadow_width(u.src_btn, 0, 0);
    lv_obj_add_event_cb(u.src_btn, source_cb, LV_EVENT_CLICKED, NULL);
    u.src_l = label(u.src_btn, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, "");
    lv_obj_center(u.src_l);
    /* history and settings */
    for (int i = 0; i < 2; i++) {
        lv_obj_t *gear = lv_button_create(bar);
        lv_obj_set_pos(gear, 388 + i * 44, 8);
        lv_obj_set_size(gear, 40, 32);
        lv_obj_set_style_bg_color(gear, lv_color_hex(0x1A191D), 0);
        lv_obj_set_style_bg_color(gear, lv_color_hex(0x34333A), LV_STATE_PRESSED);
        lv_obj_set_style_border_width(gear, 1, 0);
        lv_obj_set_style_border_color(gear, C_AMBER3, 0);
        lv_obj_set_style_radius(gear, 4, 0);
        lv_obj_set_style_shadow_width(gear, 0, 0);
        lv_obj_add_event_cb(gear, i ? gear_cb : history_cb, LV_EVENT_CLICKED, NULL);
        if (i) { lv_obj_center(label(gear, 0, 0, 0, &lv_font_montserrat_20, C_AMBER, LV_SYMBOL_SETTINGS)); continue; }
        lv_obj_t *cal = panel(gear, 0, 0, 20, 18, C_AMBER, 0);        /* the font has no calendar */
        lv_obj_set_style_bg_opa(cal, LV_OPA_TRANSP, 0);
        lv_obj_set_clickable(cal, false);
        lv_obj_center(cal);
        lv_obj_t *page = panel(cal, 0, 3, 20, 15, C_AMBER, 2);
        lv_obj_set_style_bg_opa(page, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(page, 2, 0);
        lv_obj_set_style_border_color(page, C_AMBER, 0);
        lv_obj_set_clickable(page, false);
        lv_obj_set_clickable(panel(cal, 2, 7, 16, 2, C_AMBER, 0), false);
        for (int k = 0; k < 2; k++) lv_obj_set_clickable(panel(cal, 5 + k * 8, 0, 2, 5, C_AMBER, 0), false);
    }
    u.status = label(bar, 500, 16, 284, &lv_font_montserrat_14, C_AMBER, "");
    lv_obj_set_style_text_align(u.status, LV_TEXT_ALIGN_RIGHT, 0);
    u.levels = up_button(bar, 480, 8, 84, 32, "LEVELS", NULL, levels_cb, NULL);
    lv_obj_set_hidden(u.levels, true);
    u.spk_btn = up_button(bar, 480, 8, 304, 32, "", &u.spk_l, speakers_cb, NULL);
    lv_obj_set_width(u.spk_l, 260);
    lv_obj_align(u.spk_l, LV_ALIGN_LEFT_MID, 12, 0);
    u.spk_v = label(u.spk_btn, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_DOWN);
    lv_obj_align(u.spk_v, LV_ALIGN_RIGHT_MID, -10, 0);
    lv_obj_set_height(u.spk_l, 17);
    lv_label_set_long_mode(u.spk_l, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t *bay = panel(u.scr_deck, 16, 56, 488, 316, C_BAY, 14);
    lv_obj_set_style_border_width(bay, 2, 0);
    lv_obj_set_style_border_color(bay, lv_color_hex(0x2F2E34), 0);
    u.cassette = ui_cassette_create(bay);
    lv_obj_set_pos(u.cassette, 12, 11);
    lv_obj_set_clickable(u.cassette, true);                 /* tap: the library */
    lv_obj_add_event_cb(u.cassette, cassette_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *photo = ui_cassette_photo(u.cassette);        /* the photo on it: the case, with the cover large */
    lv_obj_set_clickable(photo, true);
    lv_obj_add_event_cb(photo, photo_cb, LV_EVENT_CLICKED, NULL);
    u.words = up_box(bay, 0, 0, 484, 312, C_BAY, 12);       /* lies over it */
    ui_lyrics_create(u.words);
    ui_lyrics_set(NULL);
    u.find_btn = up_button(u.words, 132, 262, 220, 40, "FIND TIMED LYRICS", &u.find_l, find_cb, NULL);
    lv_obj_set_hidden(u.words, true);

    u.lamp = panel(u.scr_deck, 520, 72, 16, 16, C_RED_OFF, LV_RADIUS_CIRCLE);
    lv_obj_set_style_shadow_color(u.lamp, C_RED, 0);
    u.lamp_text = label(u.scr_deck, 544, 70, 120, &lv_font_montserrat_14, C_MUTED, "REC");
    lv_obj_t *cbox = panel(u.scr_deck, 672, 56, 112, 48, lv_color_hex(0x0B0A0C), 4);
    lv_obj_set_style_border_width(cbox, 1, 0);
    lv_obj_set_style_border_color(cbox, lv_color_hex(0x3A3940), 0);
    u.counter = label(cbox, 0, 0, 0, &lv_font_montserrat_40, lv_color_hex(0xF4F1EA), "000");
    lv_obj_center(u.counter);
    lv_obj_set_clickable(cbox, true);
    lv_obj_add_event_cb(cbox, counter_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *vfd = panel(u.scr_deck, 520, 114, 264, 258, lv_color_hex(0x0B0A0C), 8);
    lv_obj_set_style_border_width(vfd, 1, 0);
    lv_obj_set_style_border_color(vfd, C_LINE, 0);
    u.vfd_big = label(vfd, 14, 12, 236, &lv_font_montserrat_28, C_AMBER, "");
    u.vfd_codec = label(vfd, 14, 54, 236, &lv_font_montserrat_20, C_AMBER2, "");
    u.vfd_time = label(vfd, 14, 86, 236, &lv_font_montserrat_14, C_AMBER2, "");
    lv_label_set_long_mode(u.vfd_time, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(u.vfd_time, LV_SIZE_CONTENT);
    u.vfd_msg = label(vfd, 14, 150, 236, &lv_font_montserrat_20, C_AMBER3, "");
    lv_label_set_long_mode(u.vfd_msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(u.vfd_msg, 76);
    u.name_btn = up_button(vfd, 206, 0, 44, 44, LV_SYMBOL_EDIT, NULL, name_cb, NULL);
    lv_obj_set_hidden(u.name_btn, true);
    u.lvl_row = panel(vfd, 0, 200, 262, 46, lv_color_hex(0x0B0A0C), 0);
    u.play_row = up_box(vfd, 0, 200, 262, 46, lv_color_hex(0x0B0A0C), 0);
    u.words_btn = up_button(u.play_row, 12, 3, 114, 38, LV_SYMBOL_LIST "  LYRICS", &u.words_l, words_cb, NULL);
    u.sing_btn = up_button(u.play_row, 136, 3, 114, 38, "SING", &u.sing_l, sing_cb, NULL);
    lv_obj_set_hidden(u.play_row, true);
    u.stations_btn = up_button(u.play_row, 12, 3, 114, 38, "STATIONS", NULL, radio_cb, NULL);
    u.radio_row = up_box(vfd, 0, 200, 262, 46, lv_color_hex(0x0B0A0C), 0);
    up_button(u.radio_row, 12, 3, 238, 38, LV_SYMBOL_WIFI "  RADIO", NULL, radio_cb, NULL);
    ui_next_create(vfd, 126, bay);                          /* the card goes over the words */
    lv_obj_t *lm = u.lvl_btn = lv_button_create(u.lvl_row);
    lv_obj_set_pos(lm, 12, 3);
    lv_obj_set_size(lm, 74, 38);
    lv_obj_set_style_bg_color(lm, C_FACE, 0);
    lv_obj_set_style_border_width(lm, 1, 0);
    lv_obj_set_style_border_color(lm, C_AMBER3, 0);
    lv_obj_set_style_radius(lm, 4, 0);
    lv_obj_set_style_shadow_width(lm, 0, 0);
    lv_obj_add_event_cb(lm, lvl_mode_cb, LV_EVENT_CLICKED, NULL);
    u.lvl_mode = label(lm, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, "AUTO");
    lv_obj_center(u.lvl_mode);
    u.lvl_in = up_button(u.lvl_row, 92, 3, 108, 38, "INPUTS", &u.lvl_in_l, inputs_cb, NULL);
    u.mon_ic = up_button(u.lvl_row, 206, 3, 44, 38, LV_SYMBOL_VOLUME_MAX, &u.mon_ic_l, monitor_cb, NULL);
    u.mon_row = up_box(vfd, 0, 200, 262, 46, lv_color_hex(0x0B0A0C), 0);
    u.mon_btn = up_button(u.mon_row, 12, 3, 138, 38, "MONITOR", &u.mon_l, monitor_cb, NULL);
    u.mon_dn = up_button(u.mon_row, 156, 3, 44, 38, LV_SYMBOL_MINUS, NULL, mon_vol_cb, (void *)(intptr_t)TD_KEY_VOL_DOWN);
    u.mon_up = up_button(u.mon_row, 206, 3, 44, 38, LV_SYMBOL_PLUS, NULL, mon_vol_cb, (void *)(intptr_t)TD_KEY_VOL_UP);
    lv_obj_set_hidden(u.mon_row, true);
    u.pair_row = up_box(vfd, 0, 200, 262, 46, lv_color_hex(0x0B0A0C), 0);
    u.pair_btn = up_button(u.pair_row, 12, 3, 238, 38, "", &u.pair_l, pair_cb, NULL);
    lv_obj_set_hidden(u.pair_row, true);
    u.lvl_text = label(u.lvl_row, 94, 14, 110, &lv_font_montserrat_14, C_AMBER3, "sets itself");
    u.lvl_fader = lv_slider_create(u.lvl_row);              /* a slot with a metal cap */
    lv_obj_set_pos(u.lvl_fader, 102, 19);
    lv_obj_set_size(u.lvl_fader, 88, 6);
    lv_obj_set_ext_click_area(u.lvl_fader, 12);
    lv_slider_set_range(u.lvl_fader, 0, MIC_LEVELS - 1);
    lv_obj_set_style_bg_color(u.lvl_fader, lv_color_hex(0x3A3940), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(u.lvl_fader, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(u.lvl_fader, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(u.lvl_fader, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(u.lvl_fader, C_KEY, LV_PART_KNOB);
    lv_obj_set_style_radius(u.lvl_fader, 3, LV_PART_KNOB);
    lv_obj_set_style_pad_hor(u.lvl_fader, 6, LV_PART_KNOB);
    lv_obj_set_style_pad_ver(u.lvl_fader, 12, LV_PART_KNOB);
    lv_obj_set_style_border_width(u.lvl_fader, 2, LV_PART_KNOB);
    lv_obj_set_style_border_color(u.lvl_fader, lv_color_hex(0x6E6A75), LV_PART_KNOB);
    lv_obj_add_event_cb(u.lvl_fader, lvl_fader_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_set_hidden(u.lvl_row, true);
    /* VU meter: a row of amber LED segments, the top three red, like a 90s deck. One for all channels. */
    u.vu = panel(u.scr_deck, 16, 380, 768, 36, lv_color_hex(0x0B0A0C), 6);
    lv_obj_set_style_border_width(u.vu, 1, 0);
    lv_obj_set_style_border_color(u.vu, C_LINE, 0);
    for (int i = 0; i < VU_SEGS; i++) u.vu_seg[i] = panel(u.vu, 9 + i * VU_STEP, 6, 12, 22, i >= VU_RED ? C_RED_OFF : lv_color_hex(0x3A2A12), 1);
    u.vu_db = -60.0f;

    u.keys[K_REC]   = key(u.scr_deck, 16, 100, NULL, NULL, TD_KEY_REC);
    u.keys[K_PLAY]  = key(u.scr_deck, 124, 100, LV_SYMBOL_PLAY, NULL, TD_KEY_PLAY);
    u.keys[K_REW]   = key(u.scr_deck, 232, 100, LV_SYMBOL_PREV, NULL, TD_KEY_REW);
    u.keys[K_FF]    = key(u.scr_deck, 340, 100, LV_SYMBOL_NEXT, NULL, TD_KEY_FF);
    u.keys[K_MON_DN] = key(u.scr_deck, 232, 100, LV_SYMBOL_VOLUME_MID, "VOL-", TD_KEY_VOL_DOWN);
    u.keys[K_MON_UP] = key(u.scr_deck, 340, 100, LV_SYMBOL_VOLUME_MAX, "VOL+", TD_KEY_VOL_UP);
    u.keys[K_STOP]  = key(u.scr_deck, 448, 100, LV_SYMBOL_STOP "  " LV_SYMBOL_EJECT, NULL, TD_KEY_STOP);
    u.keys[K_PAUSE] = key(u.scr_deck, 556, 100, LV_SYMBOL_PAUSE, NULL, TD_KEY_PAUSE);
    u.keys[K_SPLIT] = key(u.scr_deck, 672, 112, LV_SYMBOL_CUT, "SPLIT", TD_KEY_SPLIT);
    if (!board_has_volume_keys()) {     /* share the SPLIT key's place */
        u.keys[K_VOL_DN] = key(u.scr_deck, 672, 53, LV_SYMBOL_VOLUME_MID, "VOL-", TD_KEY_VOL_DOWN);
        u.keys[K_VOL_UP] = key(u.scr_deck, 731, 53, LV_SYMBOL_VOLUME_MAX, "VOL+", TD_KEY_VOL_UP);
    }

    build_lights();

    lv_timer_create(tick_cb, 250, NULL);
    u.vu_timer = lv_timer_create(vu_cb, 33, NULL);
}

/* a black layer on top of whatever screen is showing; any tap removes it */
static void build_blank(void)
{
    u.blank = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(u.blank);
    lv_obj_set_size(u.blank, 800, 480);
    lv_obj_set_style_bg_color(u.blank, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(u.blank, LV_OPA_COVER, 0);
    lv_obj_set_clickable(u.blank, true);
    lv_obj_add_event_cb(u.blank, blank_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_set_hidden(u.blank, true);
}

static void boot_screen(void)
{
    lv_obj_t *scr = lv_screen_active();
    u.scr_boot = scr;
    lv_obj_set_style_bg_color(scr, C_FACE, 0);
    lv_obj_t *t = label(scr, 0, 24, 0, &lv_font_montserrat_40, C_TEXT, "TAPE DECK");
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 24);
    lv_obj_t *c = ui_cassette_create(scr);
    lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 96);
    ui_cassette_set_label(c, "Tape Deck", "Record off the radio");
    ui_cassette_set_footer(c, "HELLO");
    ui_cassette_set_spinning(c, 1);
    lv_obj_t *tag = label(scr, 0, 0, 0, &lv_font_montserrat_28, lv_color_hex(0xF2E8D0), "Record off the radio with Tape Deck");
    lv_obj_align(tag, LV_ALIGN_TOP_MID, 0, 404);
}

/* ---- public ------------------------------------------------------------------------- */
esp_err_t ui_init(void)
{
    if (board_display_start() != ESP_OK) { ESP_LOGE(TAG, "display start failed"); return ESP_FAIL; }
    board_display_lock(0);
    boot_screen();
    u.scr_case = ui_case_create(case_away, case_song, case_volume, case_pause);
    build_deck();
    u.scr_browse = ui_browse_create();
    u.scr_settings = ui_settings_create();
    u.scr_history = ui_history_create();
    u.scr_bench = ui_workbench_create();
    u.scr_inputs = ui_inputs_create();
    build_battery();
    build_blank();
    lv_refr_now(NULL);                  /* first frame drawn before the light comes on */
    board_backlight(true);
    board_display_unlock();
    return ESP_OK;
}

void ui_show_deck(void)
{
    board_display_lock(0);
    ui_radio_close();
    lv_screen_load(u.scr_deck);
    if (u.scr_boot) { lv_obj_delete(u.scr_boot); u.scr_boot = NULL; }
    refresh_state();
    board_display_unlock();
}

void ui_set_state(deck_state_t s)
{
    board_display_lock(0);
    if (s != u.state) ui_devices_pick(NULL, NULL, 0, NULL);     /* a list that is open is about before */
    u.state = s;
    refresh_state();
    /* its meters only move while the microphone is listened to */
    if (s != DECK_REC_STANDBY && s != DECK_RECORDING && s != DECK_REC_PAUSED && lv_screen_active() == u.scr_inputs) lv_screen_load(u.scr_deck);
    ui_inputs_refresh();
    board_display_unlock();
}

void ui_set_track(const td_track_meta_t *m)
{
    board_display_lock(0);
    peek(m->title, m->artist);
    u.meta = *m;
    refresh_label();
    peek_now();
    board_display_unlock();
}

void ui_set_art(uint8_t *jpeg, size_t len)
{
    artwork_t *a = artwork_make(jpeg, len);              /* takes a while: the screen goes on meanwhile */
    free(jpeg);
    board_display_lock(0);
    set_art(a);
    board_display_unlock();
}

void ui_set_volume(uint8_t v)
{
    board_display_lock(0);
    ui_case_volume((v * 100 + 63) / 127);
    board_display_unlock();
}

void ui_set_source(const char *name)
{
    board_display_lock(0);
    snprintf(u.source, sizeof u.source, "%s", name ? (name[0] ? name : "PHONE") : "");
    if (!name) { memset(&u.codec, 0, sizeof u.codec); memset(&u.meta, 0, sizeof u.meta); set_art(NULL); }
    if (u.state == DECK_REC_STANDBY) { refresh_state(); if (name) ui_label(u.vfd_time, "Press play on your phone"); }
    refresh_status();
    refresh_codec();
    refresh_label();
    board_display_unlock();
}

void ui_set_pairing(bool on)
{
    board_display_lock(0);
    u.pairing = on;
    refresh_state();
    board_display_unlock();
}

void ui_ask_phone(const td_peer_t *p)
{
    board_display_lock(0);
    ui_devices_ask(p);
    board_display_unlock();
}

void ui_devices_changed(void)
{
    board_display_lock(0);
    ui_devices_refresh();
    board_display_unlock();
}

void ui_set_codec(const td_codec_info_t *c)
{
    board_display_lock(0);
    u.codec = *c;
    refresh_codec();
    board_display_unlock();
}

bool ui_deck_visible(void)
{
    board_display_lock(0);
    const bool y = lv_screen_active() == u.scr_deck;
    board_display_unlock();
    return y;
}

static void skip_dark(lv_timer_t *t) { (void)t; set_light(K_REW, u.wind < 0); set_light(K_FF, u.wind > 0); }

/* it is there at once, so the light only blinks */
void ui_skipped(int by)
{
    board_display_lock(0);
    set_light(by < 0 ? K_REW : K_FF, true);
    set_light(by < 0 ? K_FF : K_REW, false);
    static lv_timer_t *t;
    if (!t) t = lv_timer_create(skip_dark, SKIP_MS, NULL);
    lv_timer_reset(t);
    lv_timer_set_repeat_count(t, 1);
    lv_timer_set_auto_delete(t, false);
    lv_timer_resume(t);
    board_display_unlock();
}

void ui_flash(const char *msg)
{
    board_display_lock(0);
    ui_label(u.vfd_msg, msg);
    u.flash_until = lv_tick_get() + 5000;
    if (!u.flash_until) u.flash_until = 1;
    name_offer(LIB_NONE);
    refresh_next();
    board_display_unlock();
}

void ui_notice(const char *msg)
{
    board_display_lock(0);
    if (msg || u.notice[0]) {
        snprintf(u.notice, sizeof u.notice, "%s", msg ? msg : "");
        if (msg) u.flash_until = 0;
        name_offer(LIB_NONE);
        if (!u.flash_until) msg_rest();
        refresh_next();
    }
    board_display_unlock();
}

/* ---- radio ---- */
void ui_show_radio(void)
{
    board_display_lock(0);
    if (lv_screen_active() != u.scr_deck) lv_screen_load(u.scr_deck);
    ui_radio_open(u.scr_deck);
    board_display_unlock();
}

void ui_radio_changed(void)
{
    board_display_lock(0);
    refresh_state();
    ui_radio_refresh();
    board_display_unlock();
}

void ui_stations_changed(void)
{
    board_display_lock(0);
    ui_radio_refresh();
    board_display_unlock();
}

void ui_set_taping(bool on, bool paused)
{
    board_display_lock(0);
    u.taping = on;
    u.tape_waits = on && paused;
    u.counter_zero = 0;
    refresh_state();
    board_display_unlock();
}

void ui_flash_saved(const char *msg, uint32_t id)
{
    board_display_lock(0);
    ui_flash(msg);
    u.flash_until += 7000;                                  /* time to reach for it */
    if (!u.flash_until) u.flash_until = 1;
    name_offer(id);
    board_display_unlock();
}

void ui_tape_named(const char *old, const char *name)
{
    board_display_lock(0);
    ui_browse_tape_named(old, name);
    board_display_unlock();
}

/* ---- play side -------------------------------------------------------------------------- */
void ui_show_browse(void)
{
    board_display_lock(0);
    ui_browse_reload();
    lv_screen_load_anim(u.scr_browse, LV_SCREEN_LOAD_ANIM_MOVE_LEFT, 200, 0, false);
    board_display_unlock();
}

void ui_show_deck_anim(void)
{
    board_display_lock(0);
    ui_radio_close();
    if (lv_screen_active() != u.scr_deck) lv_screen_load_anim(u.scr_deck, LV_SCREEN_LOAD_ANIM_MOVE_RIGHT, 200, 0, false);
    refresh_state();
    board_display_unlock();
}

bool ui_browse_visible(void) { return lv_screen_active() == u.scr_browse; }

void ui_note(const char *msg)
{
    ui_flash(msg);
    board_display_lock(0);
    ui_browse_note(msg);
    board_display_unlock();
}

void ui_library_changed(void)
{
    board_display_lock(0);
    ui_browse_reload();
    ui_history_names_changed();
    ui_next_changed();
    board_display_unlock();
}

void ui_set_now_playing(const td_now_playing_t *np)
{
    board_display_lock(0);
    peek(np->title, np->artist);
    memset(&u.meta, 0, sizeof u.meta);
    snprintf(u.meta.title, sizeof u.meta.title, "%s", np->title);
    snprintf(u.meta.artist, sizeof u.meta.artist, "%s", np->artist);
    snprintf(u.meta.album, sizeof u.meta.album, "%s", np->album);
    u.meta.track_no = np->track_no;
    u.meta.track_total = np->track_total;
    u.meta.duration_ms = np->duration_ms;
    u.queue_pos = np->queue_pos;
    u.queue_len = np->queue_len;
    if (!np->radio || !u.radio) u.play_pos = 0;
    u.radio = np->radio;
    if (u.radio) { static station_t st; radio_station(&st); u.fm = st.fm; u.radio_kbps = st.kbps; }
    snprintf(u.route, sizeof u.route, "%s", np->route);
    ui_browse_mark_playing(np->id);
    refresh_state();
    peek_now();
    board_display_unlock();
}

void ui_set_play_state(td_play_state_t st)
{
    board_display_lock(0);
    u.play_state = st;
    if (st == TD_PLAY_STOPPED) ui_browse_mark_playing(LIB_NONE);
    refresh_state();
    board_display_unlock();
}

void ui_set_lyrics(lyrics_t *l, ui_find_t find)
{
    board_display_lock(0);
    ui_lyrics_set(l);
    u.find = find;
    refresh_level();
    board_display_unlock();
}

void ui_set_find(ui_find_t find)
{
    board_display_lock(0);
    u.find = find;
    refresh_level();
    board_display_unlock();
}

void ui_show_lyrics(void)
{
    board_display_lock(0);
    u.words_on = true;
    refresh_level();
    board_display_unlock();
}

void ui_set_sing(sing_t mic)
{
    board_display_lock(0);
    u.sing = mic;
    refresh_level();
    board_display_unlock();
}

void ui_set_monitor(monitor_t m)
{
    board_display_lock(0);
    u.mon = m;
    refresh_level();
    board_display_unlock();
}

void ui_show_inputs(void)
{
    board_display_lock(0);
    ui_inputs_open();
    lv_screen_load_anim(u.scr_inputs, LV_SCREEN_LOAD_ANIM_MOVE_LEFT, 200, 0, false);
    ui_inputs_refresh();
    board_display_unlock();
}

void ui_inputs_changed(void)
{
    board_display_lock(0);
    ui_inputs_refresh();
    refresh_codec();
    refresh_level();
    board_display_unlock();
}

void ui_show_workbench(void)
{
    board_display_lock(0);
    ui_workbench_open();
    lv_screen_load_anim(u.scr_bench, LV_SCREEN_LOAD_ANIM_MOVE_LEFT, 200, 0, false);
    board_display_unlock();
}

void ui_workbench_changed(void)
{
    board_display_lock(0);
    ui_workbench_refresh();
    board_display_unlock();
}

void ui_workbench_say(const char *msg)
{
    board_display_lock(0);
    ui_workbench_note(msg);
    board_display_unlock();
}

void ui_set_play_pos(uint32_t ms)
{
    board_display_lock(0);
    u.play_pos = ms;
    board_display_unlock();
}

void ui_set_speaker(const char *name, bool connected)
{
    board_display_lock(0);
    snprintf(u.speaker, sizeof u.speaker, "%s", name ? name : "");
    u.speaker_connected = connected && name;
    if (name && app_settings()->output == OUT_BT) snprintf(u.spk_last, sizeof u.spk_last, "%s", name);
    ui_browse_set_speaker(name, connected);
    refresh_status();
    refresh_codec();
    board_display_unlock();
}

void ui_pick_speaker(const td_peer_t *p, int n)
{
    board_display_lock(0);
    if (!is_rec_role()) ui_devices_pick(u.scr_deck, p, n, u.state != DECK_STOPPED ? u.speaker : app_settings()->output == OUT_BOARD ? "This device" : u.spk_last);
    board_display_unlock();
}

void ui_show_levels(void)
{
    board_display_lock(0);
    ui_devices_levels(u.scr_deck);
    board_display_unlock();
}

const char *ui_headset(void) { return u.headset; }

void ui_last_headset(const char *name)
{
    board_display_lock(0);
    snprintf(u.headset, sizeof u.headset, "%s", name);
    ui_devices_drop_refresh();
    board_display_unlock();
}

void ui_last_speaker(const char *name)
{
    board_display_lock(0);
    snprintf(u.spk_last, sizeof u.spk_last, "%s", name);
    refresh_status();
    board_display_unlock();
}

void ui_find_speaker(void)
{
    board_display_lock(0);
    ui_browse_speakers_show();
    board_display_unlock();
}

void ui_speakers_clear(bool scanning)
{
    board_display_lock(0);
    ui_browse_speakers_clear(scanning);
    board_display_unlock();
}

void ui_speakers_scanning(void)
{
    board_display_lock(0);
    ui_browse_scanning();
    board_display_unlock();
}

bool ui_speakers_open(void)
{
    board_display_lock(0);
    const bool open = ui_browse_speakers_open();
    board_display_unlock();
    return open;
}

void ui_speaker_found(const td_peer_t *p)
{
    board_display_lock(0);
    ui_browse_speaker_found(p);
    board_display_unlock();
}

void ui_speakers_done(void)
{
    board_display_lock(0);
    ui_browse_scan_done();
    board_display_unlock();
}

void ui_set_modes(bool shuffle, uint8_t repeat)
{
    board_display_lock(0);
    ui_browse_set_modes(shuffle, repeat);
    board_display_unlock();
}

/* ---- settings, counter, wake ------------------------------------------------------------- */
void ui_show_settings(void)
{
    board_display_lock(0);
    ui_settings_refresh();
    lv_screen_load_anim(u.scr_settings, LV_SCREEN_LOAD_ANIM_MOVE_LEFT, 200, 0, false);
    board_display_unlock();
}

void ui_show_history(void)
{
    board_display_lock(0);
    ui_history_refresh();
    ui_history_open();
    lv_screen_load_anim(u.scr_history, LV_SCREEN_LOAD_ANIM_MOVE_LEFT, 200, 0, false);
    board_display_unlock();
}

void ui_net_changed(void)
{
    board_display_lock(0);
    ui_wifi_changed();
    board_display_unlock();
}

void ui_server_changed(void)
{
    board_display_lock(0);
    ui_server_refresh();
    ui_browse_server();
    ui_workbench_refresh();
    ui_settings_refresh();
    board_display_unlock();
}

void ui_settings_changed(void)
{
    board_display_lock(0);
    ui_settings_refresh();
    ui_devices_drop_refresh();
    ui_history_refresh();
    ui_browse_set_modes(app_settings()->shuffle, app_settings()->repeat);
    refresh_status();
    refresh_codec();
    refresh_level();
    board_display_unlock();
}

void ui_settings_info(const char *storage, const char *about)
{
    board_display_lock(0);
    ui_settings_set_info(storage, about);
    board_display_unlock();
}

void ui_counter_reset(void)
{
    board_display_lock(0);
    bool play = is_play_role();
    u.counter_zero = !play || u.taping ? recorder_elapsed_ms() : radio_on() ? 0 : u.play_pos;
    board_display_unlock();
}

void ui_wake_by_touch(void)
{
    board_display_lock(0);
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) lv_indev_wait_release(i);     /* that touch did its job */
    board_display_unlock();
    ui_wake();
}

void ui_wake(void)
{
    board_display_lock(0);
    lv_display_trigger_activity(NULL);
    if (u.blank && !lv_obj_is_hidden(u.blank)) set_blank(false);
    board_display_unlock();
}
