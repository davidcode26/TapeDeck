#include "ui/ui.h"
#include "app/psram.h"
#include "ui/ui_glide.h"
#include "ui/ui_text.h"
#include "ui/ui_cassette.h"
#include "ui/ui_case.h"
#include "ui/ui_speakers.h"
#include "ui/ui_taping.h"
#include "ui/ui_scape.h"
#include "ui/ui_settings.h"
#include "ui/ui_wifi.h"
#include "ui/ui_server.h"
#include "ui/ui_group.h"
#include "ui/ui_devices.h"
#include "ui/ui_radio.h"
#include "radio/radio.h"
#include "ui/ui_find.h"
#include "ui/ui_history.h"
#include "ui/ui_lyrics.h"
#include "ui/ui_details.h"
#include "ui/ui_name.h"
#include "ui/ui_next.h"
#include "ui/ui_workbench.h"
#include "ui/ui_inputs.h"
#include "ui/ui_parts.h"
#include "play/play_queue.h"
#include "play/player.h"
#include "lib/library.h"
#include "lib/lines.h"
#include "audio/mic.h"
#include "audio/usb_mic.h"
#include "audio/vu.h"
#include "app/app_controller.h"
#include "app/led.h"
#include "app/called.h"
#include "rec/recorder.h"
#include "board/board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DECK_NAME "David's Tape Deck"         /* yours? put your own name here */

static const char *TAG = "ui";

#define C_BAY     lv_color_hex(0x0E0D10)
#define C_AMBER2  lv_color_hex(0xE8A23C)
#define C_RED_OFF lv_color_hex(0x4A2422)
/* played: green and yellow, for there is nothing to turn down, and red beside green looks as if it stood lower. Recorded: yellow and red */
#define C_VU_PLAY     lv_color_hex(0x3DDC6A)
#define C_VU_PLAY_OFF lv_color_hex(0x15331F)
#define C_VU_REC      lv_color_hex(0xFFDD2E)
#define C_VU_REC_OFF  lv_color_hex(0x3A3312)
#define C_KEY_DN  lv_color_hex(0xA29EAA)

/* The deck is upright: 480 wide, and from top to bottom its title, where the sound comes from and goes to, the bay with the tape, the
 * window, the meter and the keys. What a longer screen has more goes to the bay, for the words of the songs, to the window and to the keys */
#define EXTRA  (UI_UP_H - 800)
#define PICK_Y 60                            /* the two lists, 44 high */
#define BAY_Y  110
#define BAY_W  464
#define BAY_H  (298 + EXTRA / 2)
#define WIN_Y  (BAY_Y + BAY_H + 6)
#define WIN_H  (270 + EXTRA / 3)
#define VU_Y   (WIN_Y + WIN_H + 6)
#define KEY_Y  (VU_Y + 28 + 8)
#define KEY_H  (UI_UP_H - 8 - KEY_Y)
#define ROW_Y  (WIN_H - 52)                  /* the row of buttons in the window, and the one above it */
#define ROW2_Y (ROW_Y - 46)
#define WM     200                           /* the window's rows were made for one 262 wide: this much more goes to the names and the buttons */
enum { VU_STEP = 16, VU_SEGS = 28, VU_TOP = 24 };
enum { K_REC, K_PLAY, K_REW, K_FF, K_STOP, K_PAUSE, K_REPEAT, K_SPLIT, K_SHUFFLE, K_COUNT };

static struct {
    lv_obj_t *scr_deck, *scr_settings, *scr_history, *scr_find, *scr_bench, *scr_inputs, *scr_case, *scr_boot, *blank, *search, *scape_btn, *cassette, *status, *src_btn, *src_l, *src_2;
    lv_obj_t *batt, *batt_fill, *batt_bolt;
    bool      batt_shown, on_battery;
    lv_timer_t *vu_timer;
    lv_obj_t *sub_x;                        /* stops what goes on, of which sub tells then */
    lv_obj_t *sub;                          /* under the deck's name */
    lv_obj_t *vfd_src, *vfd_dot, *vfd_big, *vfd_time, *vfd_msg, *name_btn, *info_btn;
    lv_obj_t *keys[K_COUNT];
    lv_obj_t *mon_row, *mon_btn, *mon_l, *mon_dn, *mon_up;           /* the same place while something is recorded */
    lv_obj_t *pair_row, *pair_btn, *pair_l;                          /* likewise, until one is there */
    bool      pairing;
    monitor_t mon;
    lv_obj_t *play_row, *words_btn, *words_l, *sing_btn, *sing_l;    /* the same place while playing */
    lv_obj_t *words;
    uint32_t  song_at;                   /* on the radio: when this song began */
    lv_obj_t *vol_row;                   /* while the radio is recorded: SPLIT has its keys' place */
    lv_obj_t *voice_row, *voice_fader;   /* the same place, with the words of a song: its voice, turned down to sing it yourself */
    lv_obj_t *radio_row, *radio_btn, *radio_l, *near_btn, *near_l, *near_art, *near_art_l, *stations_btn;  /* the way to the radio: with nothing on, and while it plays */
    bool      radio, taping, tape_waits; /* a station is on; and is recorded; and that is paused */
    uint16_t  fm;
    char      notice[96];
    char      heard[200];                    /* ui_heard */
    bool      near, near_placed;             /* the tape shown is a song that is on in the room; it is known where in it */
    uint32_t  near_begin;                    /* lv_tick: when it began */
    struct { uint32_t id, pos, queue_pos, queue_len, queue_gen; uint16_t fm; char station[sizeof ((station_t *)0)->name]; td_track_meta_t meta; } was;       /* the tape that is really in */
    lv_obj_t *find_btn, *find_l;        /* on words without times */
    ui_find_t find, find_art;
    lv_obj_t *art_btn, *art_l;          /* between LYRICS and SING, while the song has no cover */
    bool      words_on;                 /* wanted; shown when the song has some */
    sing_t    sing;
    lv_obj_t *vu, *vu_seg[VU_SEGS];
    bool vu_rec;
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
    lv_obj_t *tool[2];                      /* history and settings: at the right end, beside the battery */
    lv_obj_t *spk_btn, *spk_l, *spk_v;      /* where to; tap for another */
    char     headset[64];          /* the one with a microphone; "": none */
    char     spk_last[64];         /* the Bluetooth one PLAY will call */
    uint32_t peek_until;
    unsigned radio_kbps;                    /* as the directory has it; 0: it doesn't say */
    bool     peek;
    uint32_t play_pos, queue_pos, queue_len, queue_gen;
    td_play_state_t play_state;
    uint32_t flash_until;
    uint32_t name_id;                    /* what the pencil beside "SAVED" is for */
    bool blink;
    bool rests;                          /* the phone that is recorded is paused */
    uint32_t song_id;                    /* what meta is about, if it is a song of the library; else LIB_NONE */
    char station[sizeof ((station_t *)0)->name];   /* the one that is on, or was when the deck was stopped; "" for a song */
    bool has_art;
    stripes_t stripes;                   /* of that cover */
} u IN_PSRAM;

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

static bool mic_source(void) { return app_settings()->rec_source != REC_SRC_PHONE; }
/* microphones by where they are: the type box, the cassette, and the stopped display */
typedef struct { const char *type, *tape, *hint, *sign; } src_text_t;
static const src_text_t *src_text(void)
{
    static const src_text_t t[] = {
        [REC_SRC_MIC] = { "MIC", "Microphones", "the mics", "MICROPHONES" },
        [REC_SRC_USB] = { "USB MIC", "USB microphone", "the USB mic", "USB MICROPHONE" },
        [REC_SRC_BT]  = { "BT MIC", "Bluetooth headset", "the headset", "BLUETOOTH HEADSET" },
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
    bool known = false;
    if (!lines_space(&total, &free_bytes, &known)) { snprintf(b, n, known ? "no card" : "..."); return; }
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

/* off, all, one */
static void shuffle_cb(lv_event_t *e) { (void)e; const bool v = !app_settings()->shuffle; td_post(TD_EVT_UI_SHUFFLE, &v, sizeof v); }
static void repeat_cb(lv_event_t *e) { (void)e; const uint8_t v = (uint8_t)((app_settings()->repeat + 1) % 3); td_post(TD_EVT_UI_REPEAT, &v, sizeof v); }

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
    const bool narrow = text && w < 90;                          /* the word below the symbol, else beside it */
    lv_obj_t *s = sym ? label(b, 0, 0, 0, narrow ? &lv_font_montserrat_14 : &lv_font_montserrat_20, C_FACE, sym)
                      : panel(b, 0, 0, 18, 18, lv_color_hex(0xE5322B), LV_RADIUS_CIRCLE);
    lv_obj_set_clickable(s, false);                      /* the dot would keep the tap */
    lv_obj_align(s, LV_ALIGN_CENTER, text && !narrow ? -26 : 0, !text ? 5 : narrow ? -4 : 0);
    if (text) lv_obj_align(label(b, 0, 0, 0, &lv_font_montserrat_14, C_FACE, text), LV_ALIGN_CENTER, narrow ? 0 : 14, narrow ? 14 : 0);
    return b;
}

/* ---- the lights in the keys ---- */
static const struct { uint8_t key; uint32_t on, off; } k_light[] = {
    { K_REC, 0xFF3B30, 0x5A2A28 }, { K_PLAY, 0x3DDC6A, 0x24492F }, { K_PAUSE, 0xFFB547, 0x57431F }, { K_REW, 0xFFB547, 0x57431F }, { K_FF, 0xFFB547, 0x57431F },
    { K_REPEAT, 0x3DDC6A, 0x24492F }, { K_SHUFFLE, 0x3DDC6A, 0x24492F },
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
/* the tape stays in the deck when it is stopped: PLAY goes on there */
static bool rests(void) { return (u.state == DECK_STOPPED || u.state == DECK_SPEAKER_PICK) && u.song_id != LIB_NONE; }
static bool rests_radio(void) { return (u.state == DECK_STOPPED || u.state == DECK_SPEAKER_PICK) && u.station[0]; }
static bool rests_song(void) { return rests() && !rests_radio() && !u.near; }          /* the tape's own, not one from the room */
static bool radio_on(void) { return u.radio && (u.state == DECK_PLAYING || u.state == DECK_PAUSED); }

/* while a station plays it is all REC can record */
bool ui_radio_plays(void) { return radio_on(); }
const char *ui_radio_rate(char *out, size_t cap)
{
    out[0] = 0;
    if (u.radio_kbps) snprintf(out, cap, " · %u kbps", u.radio_kbps);
    return out;
}

/* REC waits for a phone over Bluetooth: to connect, to be paired, or to play */
/* The lamp while a phone is recorded from: it blinks blue until a phone is connected, blinks red until the phone's sound
 * comes, and is red while that is recorded; when the phone is paused, it blinks red again */
static bool bt_waited(void) { return u.state == DECK_REC_STANDBY && !mic_source() && !u.source[0]; }
static bool phone_rests(void) { return u.state == DECK_RECORDING && u.rests && !mic_source(); }
static bool recording_lit(void)
{
    if (phone_rests()) return u.blink;
    return u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED || u.taping || (u.state == DECK_REC_STANDBY && (mic_source() || u.blink));
}

/* REC or PLAY, and PAUSE with it while it is paused; both only when the radio, which plays, is recorded. REC and PLAY blink
 * while they wait: for the music, or for the speaker or the station. Microphones begin paused */
static void lights(void)
{
    const bool waits = u.state == DECK_PAUSED && u.play_state == TD_PLAY_WAITING;
    set_light(K_REC, recording_lit());
    if (bt_waited() && recording_lit())                     /* it blinks for Bluetooth: in Bluetooth's color */
        for (int i = 0; i < LIGHTS; i++) if (k_light[i].key == K_REC) lv_obj_set_style_bg_color(s_light[i], lv_color_hex(0x2F7BFF), 0);
    set_light(K_PLAY, u.state == DECK_PLAYING || (u.state == DECK_PAUSED && (!waits || u.blink)));
    set_light(K_PAUSE, u.state == DECK_REC_PAUSED || (u.state == DECK_REC_STANDBY && mic_source()) || (u.state == DECK_PAUSED && !waits) || (u.taping && u.tape_waits));
    const uint8_t repeat = app_settings()->repeat;             /* the library's button and the settings change it, too */
    set_light(K_REPEAT, repeat != REPEAT_OFF);
    set_light(K_SHUFFLE, app_settings()->shuffle);
    ui_label(lv_obj_get_child(u.keys[K_REPEAT], 0), repeat == REPEAT_ONE ? LV_SYMBOL_LOOP " 1" : LV_SYMBOL_LOOP);
}

/* three times as fast is all: beyond that the spokes seem to go the other way */
static void reels(void)
{
    const bool on = u.state == DECK_RECORDING || (u.state == DECK_PLAYING && (!u.radio || (u.taping && !u.tape_waits)));
    ui_cassette_set_spinning(u.cassette, on && u.wind ? 3 * u.wind : on);
}

#define SUBTITLE "STEREO CASSETTE DECK"
static void (*s_prog_stop)(void);
static void prog_stop_cb(lv_event_t *e) { (void)e; if (s_prog_stop) s_prog_stop(); }
static bool hears(void) { return u.heard[0] && (u.state == DECK_STOPPED || u.state == DECK_SPEAKER_PICK); }
static bool has_say(void) { return u.flash_until || u.notice[0] || hears(); }

/* the message line when nothing passes by */
static void msg_rest(void)
{
    char saved[48];
    const unsigned n = recorder_saved_count();
    snprintf(saved, sizeof saved, "%u SONG%s SAVED ON THIS TAPE", n, n == 1 ? "" : "S");
    ui_label(u.vfd_msg, u.notice[0] ? u.notice : hears() ? u.heard : recorder_saved_count() ? saved : "");
}

#if !defined(SCREEN_OFF_MS) && defined(TD_HEADLESS)    /* no screen: the picture goes to a web page, and that one needn't go dark */
#define SCREEN_OFF_MS UINT32_MAX
#endif
#ifndef SCREEN_OFF_MS                       /* the Mac app: never, a window needn't go dark (mac/build.sh). The iPhone app: never, iOS darkens its screen itself (ios/lib.sh) */
#define SCREEN_OFF_MS 60000
#endif
#define PEEK_MS       10000                  /* on a dark screen, each new song is shown for this long */

static _Atomic bool s_dark;                /* the power task asks */
static _Atomic bool s_lit;                 /* something goes on that is watched, such as the iPhone app taking in a folder: it stays on */
void ui_keep_lit(bool on) { s_lit = on; }

static bool s_away;                        /* the iPhone app isn't in front: nothing lights the screen */

static void set_blank(bool on)
{
    if (!on && s_away) return;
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
    if (!title[0] || (!rests() && !strcmp(title, u.meta.title) && !strcmp(artist, u.meta.artist))) return;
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
#define BATT_X (UI_UP_W - 36)
#define BATT_FILL 28
static void build_battery(void)                 /* upright, 24 wide */
{
    u.batt = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(u.batt);
    lv_obj_set_pos(u.batt, BATT_X, 6);
    lv_obj_set_size(u.batt, 24, 36);
    lv_obj_set_clickable(u.batt, false);
    lv_obj_set_scrollable(u.batt, false);
    panel(u.batt, 7, 0, 10, 3, C_TEXT, 0);
    lv_obj_t *body = panel(u.batt, 1, 3, 22, BATT_FILL + 4, C_BAR, 4);
    lv_obj_set_style_border_width(body, 1, 0);
    lv_obj_set_style_border_color(body, C_TEXT, 0);
    lv_obj_set_clickable(body, false);
    u.batt_fill = panel(body, 1, 1, 18, BATT_FILL, C_AMBER, 2);
    u.batt_bolt = label(body, 0, 0, 0, &lv_font_montserrat_14, C_TEXT, LV_SYMBOL_CHARGE);
    lv_obj_center(u.batt_bolt);
    lv_obj_set_hidden(u.batt, true);
}

/* the deck's bar is taller than the others */
static void batt_y_cb(lv_event_t *e) { if (u.batt) lv_obj_set_y(u.batt, lv_event_get_code(e) == LV_EVENT_SCREEN_LOAD_START ? 10 : 6); }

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
        bool low = v.percent <= 15 && !v.charging;
        lv_obj_set_style_bg_color(u.batt_fill, low ? C_RED : v.charging ? C_AMBER3 : C_AMBER, 0);
        const int h = LV_CLAMP(1, (v.percent * BATT_FILL + 50) / 100, BATT_FILL);
        lv_obj_set_y(u.batt_fill, 1 + BATT_FILL - h);
        lv_obj_set_height(u.batt_fill, h);
        lv_obj_set_hidden(u.batt_bolt, !v.charging);
    }
    if (shown == u.batt_shown) return;
    /* make room for it on the deck's status line */
    u.batt_shown = shown;
    lv_obj_set_hidden(u.batt, !shown || ui_case_is_open());
}

/* ---- the cover, and the case of the tape --------------------------------------------- */
static bool case_fits(void) { return (u.state == DECK_PLAYING || u.state == DECK_PAUSED) && !u.radio; }
static bool stands(void)   { return u.state == DECK_STOPPED || u.state == DECK_SPEAKER_PICK; }
static bool records(void)  { return u.state == DECK_REC_STANDBY || u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED; }
static bool case_rests(void) { return rests() && !rests_radio(); }              /* a stopped tape has one, too */

static void refresh_stripes(void)
{
    /* in the colours of the cover while a tape plays or is in the deck; a tape being recorded, the radio and songs without one have the deck's own */
    ui_cassette_set_stripes(u.cassette, u.has_art && (case_fits() || rests()) ? &u.stripes : NULL);
}

static void set_art(artwork_t *a)               /* takes ownership */
{
    u.has_art = a != NULL;
    if (a) u.stripes = a->stripes;
    ui_cassette_set_art(u.cassette, a ? a->small : NULL, a ? a->sw : 0, a ? a->sh : 0);
    ui_taping_art(a);
    ui_case_set_art(a);
    refresh_stripes();
}

/* ---- where the screens are --------------------------------------------------------------------
 * One map, and every change of screen slides by it: the new one comes in from the side it lies on, the old one leaves the
 * other way. Across a corner both move at once.
 *
 *      levels        the cover
 *      workbench  settings  THE DECK  history
 *                          the search, where it starts
 */
static bool placed(const lv_obj_t *s, int *x, int *y)
{
    const struct { const lv_obj_t *s; int x, y; } at[] = {
#if defined(TD_STORE) || defined(TD_NO_DECK) /* only the library and, left of it, the settings */
        { u.scr_find, 0, 0 },
#else
        { u.scr_deck, 0, 0 }, { u.scr_case, 0, -1 }, { u.scr_find, 0, 1 }, { u.scr_history, 1, 0 },
#endif
        { u.scr_settings, -1, 0 }, { u.scr_bench, -2, 0 }, { u.scr_inputs, -1, -1 },
    };
    for (size_t i = 0; i < sizeof at / sizeof *at; i++) if (s && at[i].s == s) { *x = at[i].x; *y = at[i].y; return true; }
    return false;
}
static void go_y(void *o, int32_t v) { lv_obj_set_y(o, v); }
static void go(lv_obj_t *to)
{
#ifdef TD_NO_DECK                           /* a board whose only screens are the library and the settings: whatever leads to the deck, its
                                             * cassette's case or the history ends at the library */
    if (to && (to == u.scr_deck || to == u.scr_case || to == u.scr_history)) { ui_find_open(); to = u.scr_find; }
#endif
    lv_obj_t *from = lv_screen_active();
    int fx, fy, tx, ty;
    if (!to || from == to) return;
    if (!placed(from, &fx, &fy) || !placed(to, &tx, &ty)) { lv_screen_load(to); return; }
    const int dx = (tx > fx) - (tx < fx), dy = (ty > fy) - (ty < fy);
    if (!dx && !dy) { lv_screen_load(to); return; }
    /* "move left": both go to the left, so the new one comes from the right. And so on */
    lv_screen_load_anim(to, dx > 0 ? LV_SCREEN_LOAD_ANIM_MOVE_LEFT : dx < 0 ? LV_SCREEN_LOAD_ANIM_MOVE_RIGHT
                          : dy > 0 ? LV_SCREEN_LOAD_ANIM_MOVE_TOP : LV_SCREEN_LOAD_ANIM_MOVE_BOTTOM, 200, 0, false);
    if (!dx || !dy) return;
    const int32_t h = lv_display_get_vertical_resolution(NULL);        /* across a corner: up or down as well */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_exec_cb(&a, go_y);
    lv_anim_set_duration(&a, 200);
    lv_anim_set_var(&a, to);   lv_anim_set_values(&a, dy * h, 0);  lv_anim_start(&a);
    lv_anim_set_var(&a, from); lv_anim_set_values(&a, 0, -dy * h); lv_anim_start(&a);
}

static void case_away(void)
{
    if (!ui_case_is_open()) return;
    go(u.scr_deck);
}

static bool case_song(int step)
{
    if (records()) return false;
    if (radio_on()) { td_key(step > 0 ? TD_KEY_FF : TD_KEY_REW, false); return true; }      /* another station */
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
static void case_pause(void)      { td_key(stands() ? TD_KEY_PLAY : TD_KEY_PAUSE, false); }

/* where in the song that is shown: on the tape, or in the room */
static uint32_t song_ms(void)
{
    if (!u.near_placed) return u.play_pos;
    const uint32_t at = lv_tick_elaps(u.near_begin);
    return u.meta.duration_ms ? LV_MIN(at, u.meta.duration_ms) : at;
}

static void refresh_case(void)
{
    const bool open = ui_case_is_open(), hide = open || !u.batt_shown;      /* the battery would lie on the picture */
    if (u.batt && lv_obj_is_hidden(u.batt) != hide) lv_obj_set_hidden(u.batt, hide);
    if (!open) return;
    const uint8_t repeat = app_settings()->repeat;
    queue_view_t v;
    queue_view(repeat, &v);
    const case_now_t n = {
        .pos_ms = (!case_fits() && !case_rests()) || (u.near && !u.near_placed) ? UINT32_MAX : song_ms(), .duration_ms = u.meta.duration_ms,
        .what = records() ? u.state == DECK_REC_STANDBY ? "READY TO RECORD" : "RECORDING" : radio_on() ? "RADIO" : NULL,
        .turning = u.state == DECK_PLAYING || u.state == DECK_RECORDING, .paused = u.state == DECK_REC_PAUSED || (u.state == DECK_PAUSED && u.play_state != TD_PLAY_WAITING),
        .next = v.next != QUEUE_NONE ? library_title(v.next, LIB_ROOM) : NULL,
        .say = has_say() ? lv_label_get_text(u.vfd_msg) : NULL,
        .can_next = radio_on() || (!records() && queue_next(repeat, true) != QUEUE_NONE), .stopped = stands(),
    };
    ui_case_now(&n);
}

static void photo_cb(lv_event_t *e)
{
    (void)e;
    if (!ui_case_open()) return;
    go(u.scr_case);
    refresh_case();
}

/* what the song on the tape is stored as; M4A and Opus are what the deck makes of a phone's music: two types of tape */
static const char *song_type(void)
{
    if (u.song_id == LIB_NONE || !library_has(u.song_id)) return "TYPE I";
    const struct { uint8_t format; } t = { library_format(u.song_id) };
    return t.format == MF_OPUS ? "TYPE II" : t.format == MF_MP3 ? "MP3" : t.format == MF_WAV ? "WAV" : t.format == MF_AIFF ? "AIFF" : t.format == MF_FLAC ? "FLAC" : t.format == MF_SCAPE ? "SYNTH" : t.format == MF_ALAC ? "ALAC" : t.format == MF_VORBIS ? "VORBIS" : t.format == MF_WMA ? "WMA" : "TYPE I";
}

static void refresh_type(void)
{
    ui_cassette_set_type(u.cassette, radio_on() || rests_radio() ? "RADIO" : !is_rec_role() ? song_type() : mic_source() ? src_text()->type : !phone_to_opus() ? "TYPE I" : "TYPE II");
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
    char mode[48], as[24];                  /* its two lines */
    /* how it is connected goes as a symbol, as in the list; the deck's own microphones have none */
    const char *by = cfg->rec_source == REC_SRC_USB ? LV_SYMBOL_USB " " : cfg->rec_source == REC_SRC_MIC ? "" : LV_SYMBOL_BLUETOOTH " ";
    snprintf(mode, sizeof mode, "%s%s", radio_on() ? LV_SYMBOL_WIFI " " : by, radio_on() ? "RADIO" : mic_source() ? "MIC" : "BLUETOOTH");
    as[0] = 0;
    if (radio_on()) { if (u.radio_kbps) snprintf(as, sizeof as, "%u kbps", u.radio_kbps); }
    else if (app_mic_wav()) snprintf(as, sizeof as, "%s", app_mic_file());
    else if (mic_source()) snprintf(as, sizeof as, "OPUS %u", mic_kbps());
    else snprintf(as, sizeof as, "%s", direct ? "M4A" : "OPUS");
    ui_label(u.src_l, mode);
    ui_label(u.src_2, as);
    lv_obj_set_y(u.src_l, as[0] ? -9 : 0);
    refresh_type();
    lv_obj_set_style_opa(u.src_btn, source_fixed() ? LV_OPA_60 : LV_OPA_COVER, 0);
    const bool levels = mic_source() && (u.state == DECK_STOPPED || is_rec_role());
    const int w = levels ? (BAY_W - 76 - 12) / 2 : (BAY_W - 8) / 2, x = 8 + BAY_W - w;           /* source and output as wide as each other */
    lv_obj_set_width(u.src_btn, w);
    lv_obj_set_x(u.levels, 14 + w);
    lv_obj_set_state(u.search, LV_STATE_DISABLED, is_rec_role());               /* nothing to play is picked meanwhile */
    lv_obj_set_pos(u.status, x + (levels ? 0 : 8), PICK_Y + 14);
    lv_obj_set_width(u.status, w - (levels ? 0 : 8));
    lv_obj_set_hidden(u.levels, !levels);
    lv_obj_set_x(u.spk_btn, x);
    lv_obj_set_width(u.spk_btn, w);
    lv_obj_set_width(u.spk_l, w - 51);
    lv_obj_set_hidden(u.spk_btn, is_rec_role());
    lv_obj_set_hidden(u.status, !is_rec_role());
    if (u.state == DECK_STOPPED) {
        const bool usb = cfg->output == OUT_USB, here = cfg->output == OUT_BOARD;
        snprintf(b, sizeof b, "%s%s", usb ? LV_SYMBOL_USB "  " : here ? "" : LV_SYMBOL_BLUETOOTH "  ",
                 usb ? "USB speaker" : here ? "This device" : u.spk_last[0] ? u.spk_last : "NO SPEAKER");     /* none: only if the deck's own is broken */
        ui_label(u.spk_l, b);
        return;
    }
    if (is_play_role()) {
        const bool usb = cfg->output == OUT_USB, here = cfg->output == OUT_BOARD;
        const char *name = here ? "This device" : u.speaker[0] ? u.speaker : usb ? "USB speaker" : u.spk_last;     /* the last one: it is waited for */
        snprintf(b, sizeof b, "%s%s%s", usb ? LV_SYMBOL_USB "  " : here ? "" : LV_SYMBOL_BLUETOOTH "  ",
                 name[0] ? name : "NO SPEAKER", here || u.speaker_connected || !name[0] ? "" : usb ? ": unplugged" : "…");
        ui_label(u.spk_l, b);
        return;
    }
    if (mic_source())
        b[0] = 0;
    else
        snprintf(b, sizeof b, "BT %s",
                 u.source[0] ? u.source : u.state != DECK_REC_STANDBY ? "IDLE" : !u.pairing ? "WAITING" : "VISIBLE AS \"TAPE DECK\"");
    ui_label(u.status, b);
}

static void refresh_label(void)
{
    bool rec = u.state == DECK_REC_STANDBY || u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED;
    char title[TD_META_STR + 8], sub[2 * TD_META_STR + 8], foot[24];
    if (rests_radio()) {
        snprintf(title, sizeof title, "%s", u.station);
        snprintf(sub, sizeof sub, "Internet radio");
    } else if (radio_on()) {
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
    else if ((radio_on() || rests_radio()) && u.fm) snprintf(foot, sizeof foot, "%u.%u FM", u.fm / 10, u.fm % 10);
    else if (radio_on() || rests_radio()) foot[0] = 0;
    else if ((is_play_role() || rests()) && u.queue_len) snprintf(foot, sizeof foot, queue_whole() ? "%u / %u" : "%u", (unsigned)u.queue_pos + 1, (unsigned)u.queue_len);     /* of how many: only where that is known without counting */
    else if (u.meta.track_no && u.meta.track_total) snprintf(foot, sizeof foot, "%u / %u", u.meta.track_no, u.meta.track_total);
    else if (rests()) foot[0] = 0;
    else snprintf(foot, sizeof foot, "TAPE %02u", (unsigned)recorder_tape_no());
    ui_cassette_set_label(u.cassette, title, sub);
    ui_cassette_set_footer(u.cassette, foot);
    ui_cassette_set_radio(u.cassette, !u.near && (radio_on() || rests_radio()));
    refresh_type();
    refresh_stripes();
    /* put away when the tape ends or is stopped; one that was opened after that stays, also while PLAY looks for the speaker. It opens for
     * whatever is on, or for nothing: then with what the label says */
    static bool played;
    const bool plays = case_fits();
    if (!plays && played) case_away();
    played = plays;
    const bool named = u.meta.title[0] && !rests_radio();
    const case_label_t l = { .title = title, .artist = named ? u.meta.artist : sub, .album = named ? u.meta.album : "", .track = foot, .heard = u.near };
    ui_case_set_label(&l);
}

/* the pencil beside "SAVED …"; LIB_NONE takes it away */
static void name_offer(uint32_t id)
{
    u.name_id = id;
    lv_obj_set_hidden(u.name_btn, id == LIB_NONE);
    lv_obj_set_width(u.vfd_msg, WM + (id == LIB_NONE ? 236 : 184));
    lv_obj_set_y(u.name_btn, lv_obj_get_y_aligned(u.vfd_msg) + 1);
}
static void info_cb(lv_event_t *e) { (void)e; ui_details_open(u.song_id); }
static void name_cb(lv_event_t *e) { (void)e; const uint32_t id = u.name_id; name_offer(LIB_NONE); ui_name_song(id); }

/* while playing, what comes next shares its place with passing messages */
static void refresh_next(void)
{
    bool play = u.state == DECK_PLAYING || u.state == DECK_PAUSED;
    const bool list = play && u.queue_len && !u.radio, say = has_say();
    bool line = list && !say;
    if (list && u.queue_gen != queue_generation()) {         /* the mix that plays has changed */
        u.queue_gen = queue_generation();
        u.queue_len = queue_len();
        u.queue_pos = queue_pos();
        refresh_label();
    }
    ui_next_show(list, line);
    ui_next_poll();
    /* with the RADIO button there it has the place of the hint */
#ifdef TD_NO_RADIO                          /* no RADIO button: the row is there only for what is beside it */
    const bool row = !lv_obj_is_hidden(u.radio_row) && (!lv_obj_is_hidden(u.near_btn) || !lv_obj_is_hidden(u.near_art));
#else
    const bool row = !lv_obj_is_hidden(u.radio_row);
#endif
    const bool hint = row && !say;
    lv_obj_set_hidden(u.vfd_msg, line || hint);
    lv_obj_set_y(u.vfd_time, row && say ? -100 : 54);
    lv_obj_set_style_text_color(u.vfd_msg, u.notice[0] && !u.flash_until ? C_RED : C_AMBER3, 0);
}

/* AUTO: the chip sets the level. MANUAL: a fader, set against the meter below it. */
static void refresh_level(void)
{
    bool rec = u.state == DECK_REC_STANDBY || u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED;
    bool play = u.state == DECK_PLAYING || u.state == DECK_PAUSED;
    lv_obj_set_hidden(u.play_row, !play);
    lv_obj_set_hidden(u.radio_row, u.state != DECK_STOPPED && u.state != DECK_SPEAKER_PICK);
    lv_obj_set_hidden(u.words_btn, u.radio);
    lv_obj_set_hidden(u.stations_btn, !u.radio);
    const bool phone = rec && !mic_source();
    const bool alone = u.state == DECK_REC_STANDBY && phone && !u.source[0];
    lv_obj_set_hidden(u.mon_row, !rec || alone);
    lv_obj_set_hidden(u.pair_row, !alone);
    up_lit(u.pair_btn, u.pair_l, u.pairing);
    ui_label(u.pair_l, u.pairing ? "PAIRING: TAP TO STOP" : "PAIR A NEW PHONE");
    up_lit(u.mon_btn, u.mon_l, u.mon != MON_OFF);
    ui_label(u.mon_l, u.mon == MON_USB ? "MONITOR: USB" : u.mon == MON_BOARD ? "MONITOR: DECK" : "MONITOR");
    lv_obj_set_state(u.mon_dn, LV_STATE_DISABLED, u.mon == MON_OFF);
    lv_obj_set_state(u.mon_up, LV_STATE_DISABLED, u.mon == MON_OFF);
    lv_obj_set_y(u.vfd_msg, u.state == DECK_STOPPED || u.state == DECK_SPEAKER_PICK ? 60 : 106);
    lv_obj_set_hidden(u.scape_btn, u.state != DECK_STOPPED && u.state != DECK_SPEAKER_PICK);
    refresh_next();
    bool have = (play || u.near_placed) && ui_lyrics_have();
    const bool ask = !have && u.find != FIND_CANT;
    ui_label(u.words_l, !ask ? LV_SYMBOL_LIST "  LYRICS" : u.find == FIND_BUSY ? "SEARCHING" : "FIND LYRICS");
    lv_obj_set_state(u.words_btn, LV_STATE_DISABLED, ask ? u.find == FIND_BUSY : !have);
    lv_obj_set_hidden(u.find_btn, ui_lyrics_timed() || u.find == FIND_CANT);
    ui_lyrics_room(BAY_H - 4 - (u.find == FIND_CANT ? 0 : 58));
    ui_label(u.find_l, u.find == FIND_BUSY ? "SEARCHING" : "FIND TIMED LYRICS");
    lv_obj_set_state(u.find_btn, LV_STATE_DISABLED, u.find == FIND_BUSY);
    up_lit(u.words_btn, u.words_l, have && u.words_on);
    const bool near = (u.near_placed || rests_song()) && (have || ask);       /* beside RADIO, as it is beside SING while a tape plays */
    const bool cover = (u.near || rests_song()) && u.find_art != FIND_CANT, both = near && cover;
#ifdef TD_NO_RADIO
    lv_obj_set_hidden(u.radio_btn, true);
#endif
    lv_obj_set_x(u.radio_btn, 12);
    lv_obj_set_width(u.radio_btn, both ? 140 : near || cover ? 114 + WM / 2 : 238 + WM);
    lv_obj_set_hidden(u.near_art, !cover);
    lv_obj_set_x(u.near_art, both ? 161 : 136 + WM / 2);
    lv_obj_set_width(u.near_art, both ? 140 : 114 + WM / 2);
    ui_label(u.near_art_l, u.find_art == FIND_BUSY ? "LOOKING" : "FIND ART");
    lv_obj_set_state(u.near_art, LV_STATE_DISABLED, u.find_art == FIND_BUSY);
    lv_obj_set_hidden(u.near_btn, !near);
    lv_obj_set_x(u.near_btn, both ? 310 : 136 + WM / 2);
    lv_obj_set_width(u.near_btn, both ? 140 : 114 + WM / 2);
    ui_label(u.near_l, lv_label_get_text(u.words_l));
    lv_obj_set_state(u.near_btn, LV_STATE_DISABLED, ask && u.find == FIND_BUSY);
    up_lit(u.near_btn, u.near_l, have && u.words_on);
#ifdef TD_NO_RADIO
    refresh_next();                         /* the hint has the row when nothing is in it, which is known only now */
#endif
    lv_obj_set_hidden(u.words, !(have && u.words_on));
    const bool voice = play && !u.radio && have && u.words_on && player_can_voice();
    lv_obj_set_hidden(u.voice_row, !voice);
    player_voice(voice ? lv_slider_get_value(u.voice_fader) : 100);       /* it stays down from song to song, as long as the words are there */
    const bool art = play && !u.radio && u.find_art != FIND_CANT && u.sing == SING_OFF;       /* a microphone's name needs the room */
    lv_obj_set_hidden(u.art_btn, !art);
    ui_label(u.art_l, u.find_art == FIND_BUSY ? "LOOKING" : "FIND ART");
    lv_obj_set_state(u.art_btn, LV_STATE_DISABLED, u.find_art == FIND_BUSY);
    lv_obj_set_x(u.words_btn, art ? 6 : 12);
    lv_obj_set_width(u.words_btn, art ? 104 + WM / 3 : 114 + WM / 2);
    lv_obj_set_x(u.sing_btn, art ? 202 + WM * 2 / 3 : 136 + WM / 2);
    lv_obj_set_width(u.sing_btn, art ? 54 + WM / 3 : 114 + WM / 2);
    ui_label(u.sing_l, u.sing == SING_USB ? "USB MIC" : u.sing == SING_BOARD ? "DECK MICS" : "SING");
    up_lit(u.sing_btn, u.sing_l, u.sing != SING_OFF);
}

/* The top of the display, always the same two things: where the sound comes from, and what the deck does with it.
 * The red dot is there whenever something goes on the tape. */
static void refresh_sign(void)
{
    static const char *big[] = {
        [DECK_BOOT] = "", [DECK_STOPPED] = "STOPPED", [DECK_REC_STANDBY] = "REC READY",
        [DECK_RECORDING] = "RECORDING", [DECK_REC_PAUSED] = "REC PAUSED", [DECK_SPEAKER_PICK] = "STOPPED",
        [DECK_PLAYING] = "PLAYING", [DECK_PAUSED] = "PAUSED",
    };
    const bool radio = radio_on() || rests_radio();
    const char *now = big[u.state];
    if (u.state == DECK_PAUSED && u.play_state == TD_PLAY_WAITING) now = u.radio ? "TUNING" : "WAITING";
    if (phone_rests()) now = "REC PAUSED";
    if (u.state == DECK_REC_STANDBY && mic_source()) now = "REC PAUSED";       /* a microphone is on already: PAUSE lets the tape go. A phone is waited for */
    if (u.state == DECK_SPEAKER_PICK && !u.speaker_connected && !rests() && !rests_radio()) now = "NO SPEAKER";
    if (radio_on() && u.state == DECK_PLAYING && u.taping) now = u.tape_waits ? "REC PAUSED" : "RECORDING";
    const bool red = (u.state == DECK_RECORDING && !phone_rests()) || (radio_on() && u.state == DECK_PLAYING && u.taping && !u.tape_waits);
    ui_label(u.vfd_src, u.state == DECK_BOOT ? "" : radio ? "RADIO" : is_rec_role() ? (mic_source() ? src_text()->sign : "BLUETOOTH")
                      : u.song_id != LIB_NONE && library_served(u.song_id) ? library_lent(u.song_id) ? "BORROWED TAPE" : "MUSIC SERVER" : u.near ? "NEARBY" : "TAPE");
    ui_label(u.vfd_big, now);
    lv_obj_set_hidden(u.vfd_dot, !red);
    lv_obj_set_x(u.vfd_big, red ? 35 : 14);
}

static void refresh_state(void)
{
    refresh_sign();
    {                                   /* one place for both: SHUFFLE, and SPLIT while a tape is recorded or its recording is paused */
        const bool split = u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED || u.taping;
        lv_obj_set_hidden(u.keys[K_SPLIT], !split);
        lv_obj_set_hidden(u.keys[K_SHUFFLE], split);
        lv_obj_set_hidden(u.vol_row, board_has_volume_keys() || !is_play_role() || u.state == DECK_SPEAKER_PICK);      /* the volume: in the window, not among the keys */
    }
    lv_obj_set_hidden(u.info_btn, u.song_id == LIB_NONE || !(is_play_role() || rests()));
    lights();
    /* the radio turns no tape, unless it is recorded */
    reels();
    char from[24] = "PLAY  to a speaker", t[16], hint[80];
    const bool radio = u.near ? u.was.station[0] : rests_radio();      /* what PLAY plays, whatever is heard */
    const uint32_t pos = !rests() ? 0 : !u.near ? u.play_pos : u.was.id != LIB_NONE ? u.was.pos : 0;
    const bool goes_on = radio || pos >= 1000;
    if (radio) strcpy(from, "PLAY  the radio");
    else if (goes_on) snprintf(from, sizeof from, "PLAY  from %s", ui_clock(t, sizeof t, pos));
    if (u.state == DECK_SPEAKER_PICK) {
        ui_label(u.vfd_time, u.speaker_connected && goes_on ? from : u.speaker_connected ? "Tap the cassette to pick a song" : "Pick a speaker at the top");
    } else if (u.state == DECK_PAUSED && u.play_state == TD_PLAY_WAITING && !u.radio) {
        ui_label(u.vfd_time, "Waiting for the speaker…");
    }
    if (u.state == DECK_STOPPED) {
        snprintf(hint, sizeof hint, "REC  from %s\n%s", mic_source() ? src_text()->hint : LV_SYMBOL_BLUETOOTH, from);
        ui_label(u.vfd_time, hint);
    } else if (u.state == DECK_REC_STANDBY && mic_source()) {
        ui_label(u.vfd_time, "Press PAUSE to start the tape");
    } else if (u.state == DECK_REC_STANDBY && !u.source[0]) {
        snprintf(hint, sizeof hint, "On your phone, pick \"%s\"", deck_called());
        ui_label(u.vfd_time, u.pairing ? hint : "Waiting for " LV_SYMBOL_BLUETOOTH);
    }
    refresh_label();
    refresh_status();
    refresh_level();
}

/* 4 Hz: times, the board's lamp, reel progress, message timeout */
static void tick_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t now = lv_tick_get();
    u.blink = !u.blink;
    const bool lamp_on = recording_lit();
    lights();
    /* a screen where a Bluetooth device is paired is up, the phones' or the speakers': the board's lamp blinks blue for as long */
    const bool pairs = ui_taping_waits() || ui_speakers_shown();
    ui_taping_lamp(lamp_on, bt_waited());       /* the dot of the recording screen: as the lamp, at the same moment */
    ui_taping_rests(phone_rests());
    const bool rec = u.taping || u.state == DECK_REC_STANDBY || u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED;
    if (!app_settings()->led_mirror) led_want(LED_REC, LED_DARK);             /* switched off: nor does the disk have it */
    else if (pairs || rec) led_want(LED_REC, !(pairs ? u.blink : lamp_on) ? LED_DARK : pairs || bt_waited() ? LED_BLUE : LED_RED);
    else led_want(LED_REC, LED_FREE);
    led_stick();

    const bool play = is_play_role();
    const uint32_t total = recorder_elapsed_ms(), track = recorder_track_ms();
    char b[64], t1[16], t2[16];
    /* blank the screen when idle (black, and dark where the board can switch the light). While
     * recording or playing the cassette shows the track, so it stays on, unless the board is
     * running from its battery. The idle time counts from the last touch or key, or from when the
     * tape stopped or the power was unplugged, whichever is later. */
    static uint32_t busy_at;
    bool busy = (u.state == DECK_RECORDING || u.state == DECK_PLAYING || (u.near_placed && (!lv_obj_is_hidden(u.words) || ui_case_is_open()))) && !u.on_battery;
    if (s_lit || ui_find_words_shown()) busy = true;
    if (busy) busy_at = now;
    uint32_t quiet = lv_display_get_inactive_time(NULL);
    if (now - busy_at < quiet) quiet = now - busy_at;
    bool idle = s_away || (!busy && quiet > SCREEN_OFF_MS && (int32_t)(now - u.peek_until) >= 0);
    if (idle != !lv_obj_is_hidden(u.blank)) set_blank(idle);
    if (mic_clipped() && mic_source() && is_rec_role() && !u.flash_until) {
        ui_label(u.vfd_msg, app_settings()->mic_auto ? "TOO LOUD" : "TOO LOUD: turn it down");
        u.flash_until = now + 1500;
    }
    const bool lent = !radio_on() && library_lent(player_current_id()), served = !lent && !radio_on() && library_served(player_current_id());
    if ((radio_on() || served) && u.state == DECK_PAUSED && u.play_state == TD_PLAY_WAITING) {
        const radio_state_t rs = radio_state();
        ui_label(u.vfd_time, rs == RADIO_JOINING || (rs == RADIO_AGAIN && radio_trouble() == RADIO_NO_WIFI) ? "Waiting for the Wi-Fi…" : rs == RADIO_AGAIN ? "The connection broke: trying again…"
                           : rs != RADIO_ON && rs != RADIO_DONE ? (served ? "Asking the server for the song…" : "Looking for the station…") : !u.speaker_connected ? "Waiting for the speaker…" : "Nearly there…");
    } else if (lent && u.state == DECK_PAUSED && u.play_state == TD_PLAY_WAITING) {
        ui_label(u.vfd_time, "Getting it from the other Tape Deck…");
    } else if (u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED || (u.taping && u.state == DECK_PLAYING)) {
        snprintf(b, sizeof b, "TRACK  %s\nTOTAL  %s", ui_clock(t1, sizeof t1, track), ui_clock(t2, sizeof t2, total));
        ui_label(u.vfd_time, b);
        /* the radio's song may have been on before REC, and a file may hold many */
        float p = u.meta.duration_ms ? (float)(u.radio ? now - u.song_at : track) / (float)u.meta.duration_ms : (float)(total % 2700000) / 2700000.0f;
        ui_cassette_set_progress(u.cassette, p);
    } else if (u.state == DECK_REC_STANDBY && mic_source()) {
        const unsigned kept = (unsigned)((recorder_ready_ms() + 500) / 1000);
        const bool room = !lv_label_get_text(u.vfd_msg)[0];                 /* a message takes the second line */
        snprintf(b, sizeof b, kept && room ? "Press PAUSE to start the tape\nThe last %u s will be on it" : "Press PAUSE to start the tape", kept);
        ui_label(u.vfd_time, b);
    } else if (radio_on()) {
        snprintf(b, sizeof b, u.state == DECK_PLAYING ? "LISTENING  %s" : "PLAY goes on with what is on then", ui_clock(t1, sizeof t1, u.play_pos));
        ui_label(u.vfd_time, b);
        ui_cassette_set_progress(u.cassette, 0);
    } else if ((play || rests()) && u.meta.title[0]) {
        snprintf(b, sizeof b, u.meta.duration_ms < 86400000u ? "%s / %s" : "%s\n/ %s", ui_clock(t1, sizeof t1, u.play_pos), ui_clock(t2, sizeof t2, u.meta.duration_ms));
        if (u.state == DECK_PLAYING || (u.state == DECK_PAUSED && u.play_state != TD_PLAY_WAITING)) ui_label(u.vfd_time, b);
        ui_cassette_set_progress(u.cassette, u.meta.duration_ms ? LV_MIN((float)song_ms() / (float)u.meta.duration_ms, 1.0f) : 0);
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
    if (!lv_obj_is_hidden(u.words)) ui_lyrics_at(u.near_placed ? lv_tick_elaps(u.near_begin) : player_heard_ms());
    int16_t db = -600;
    bool fresh = vu_take(&db);
    bool live = u.state == DECK_RECORDING || u.state == DECK_REC_PAUSED || u.state == DECK_REC_STANDBY ||
                u.state == DECK_PLAYING;
    float target = fresh && live ? db / 10.0f : -60.0f;
    u.vu_db += (target - u.vu_db) * (target > u.vu_db ? 0.65f : 0.10f);
    /* -36 … 0 dBFS */
    const bool rec = source_fixed() || u.state == DECK_REC_STANDBY;     /* yellow: this goes onto a tape. Green: it is only played */
    int lit = (int)((u.vu_db + 36.0f) * VU_SEGS / 36.0f + 0.5f);
    lit = lit < 0 ? 0 : lit > VU_SEGS ? VU_SEGS : lit;
    if (lit == u.vu_lit && rec == u.vu_rec) return;
    const bool all = rec != u.vu_rec;
    const int from = all ? 0 : LV_MIN(lit, u.vu_lit), to = all ? VU_SEGS : LV_MAX(lit, u.vu_lit);
    u.vu_rec = rec;
    lv_area_t a;                                        /* in one go: many small areas would redraw the whole screen */
    lv_obj_get_coords(u.vu_seg[from], &a);
    a.x2 += (to - 1 - from) * VU_STEP;
    lv_obj_invalidate_area(u.vu, &a);
    for (int i = from; i < to; i++) {
        bool on = i < lit;
        const bool top = i >= VU_TOP;
        const lv_color_t col = rec && top ? (on ? C_RED : C_RED_OFF) : rec || top ? (on ? C_VU_REC : C_VU_REC_OFF) : on ? C_VU_PLAY : C_VU_PLAY_OFF;
        lv_obj_set_style_bg_color(u.vu_seg[i], col, 0);
    }
    u.vu_lit = (int8_t)lit;
}

/* ---- screens ------------------------------------------------------------------------- */
static void gear_cb(lv_event_t *e)
{
    (void)e;
    td_post(TD_EVT_UI_SETTINGS, NULL, 0);
}

static void monitor_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_MONITOR, NULL, 0); }
static void pair_cb(lv_event_t *e) { (void)e; const uint8_t p = u.pairing ? PAIR_SHUT : PAIR_NEW; td_post(TD_EVT_UI_PAIR, &p, sizeof p); }
static void mon_vol_cb(lv_event_t *e) { td_key((td_key_t)(intptr_t)lv_event_get_user_data(e), false); }
static void source_cb(lv_event_t *e) { (void)e; if (source_fixed()) ui_flash("Stop recording to change this"); else ui_devices_source(u.scr_deck); }
static void levels_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_LEVELS, NULL, 0); }
static void speakers_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_SPEAKERS, NULL, 0); }
static void find_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_FIND_WORDS, &u.song_id, sizeof u.song_id); }
static void art_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_FIND_ART, &u.song_id, sizeof u.song_id); }
static void words_cb(lv_event_t *e)
{
    if (!ui_lyrics_have() || rests_song()) { find_cb(e); return; }       /* a stopped tape shows none: looked for only */
    u.words_on = !u.words_on;
    refresh_level();
}
static void voice_cb(lv_event_t *e) { player_voice(lv_slider_get_value(lv_event_get_target_obj(e))); }
static void sing_cb(lv_event_t *e)  { (void)e; td_post(TD_EVT_UI_SING, NULL, 0); }

static void scape_cb(lv_event_t *e) { (void)e; ui_scape_make(); }
static void search_cb(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_FIND, NULL, 0); }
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
    if (!rec) td_post(TD_EVT_UI_FIND, NULL, 0);
}

static void build_deck(void)
{
    u.scr_deck = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(u.scr_deck, C_FACE, 0);
    lv_obj_set_scrollable(u.scr_deck, false);

    lv_obj_t *bar = panel(u.scr_deck, 0, 0, UI_UP_W, 56, C_BAR, 0);
    lv_obj_add_event_cb(u.scr_deck, batt_y_cb, LV_EVENT_SCREEN_LOAD_START, NULL);
    lv_obj_add_event_cb(u.scr_deck, batt_y_cb, LV_EVENT_SCREEN_UNLOAD_START, NULL);
    u.search = up_button(bar, 8, 4, 96, 48, "LIBRARY", NULL, search_cb, NULL);
    label(bar, 116, 10, 212, &lv_font_montserrat_20, C_TEXT, DECK_NAME);
    u.sub = label(bar, 116, 32, 212, &lv_font_montserrat_14, C_MUTED, SUBTITLE);
    u.sub_x = up_button(bar, 302, 28, 28, 24, LV_SYMBOL_CLOSE, NULL, prog_stop_cb, NULL);
    lv_obj_set_ext_click_area(u.sub_x, 8);
    lv_obj_set_hidden(u.sub_x, true);
    /* what REC records, and to what: a list, with a red dot. A drop-down like the output at the other end, with a speaker */
    u.src_btn = lv_button_create(u.scr_deck);
    lv_obj_set_pos(u.src_btn, 8, PICK_Y);
    lv_obj_set_size(u.src_btn, 156, 44);
    lv_obj_set_style_pad_all(u.src_btn, 0, 0);
    lv_obj_set_style_bg_color(u.src_btn, lv_color_hex(0x1A191D), 0);
    lv_obj_set_style_bg_color(u.src_btn, lv_color_hex(0x34333A), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(u.src_btn, 1, 0);
    lv_obj_set_style_border_color(u.src_btn, C_AMBER3, 0);
    lv_obj_set_style_radius(u.src_btn, 4, 0);
    lv_obj_set_style_shadow_width(u.src_btn, 0, 0);
    lv_obj_add_event_cb(u.src_btn, source_cb, LV_EVENT_CLICKED, NULL);
    u.src_l = label(u.src_btn, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, "");
    lv_obj_align(u.src_l, LV_ALIGN_LEFT_MID, 22, -9);
    u.src_2 = label(u.src_btn, 0, 0, 0, &lv_font_montserrat_14, C_AMBER2, "");
    lv_obj_align(u.src_2, LV_ALIGN_LEFT_MID, 22, 9);
    lv_obj_t *mic = panel(u.src_btn, 0, 0, 13, 20, C_AMBER, 0);            /* the font has no microphone, either */
    lv_obj_set_style_bg_opa(mic, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(mic, false);
    lv_obj_align(mic, LV_ALIGN_LEFT_MID, 5, 0);
    lv_obj_set_clickable(panel(mic, 4, 0, 5, 11, C_AMBER, 2), false);
    lv_obj_t *half = panel(mic, 0, 8, 13, 7, C_AMBER, 0);                  /* the lower half of a ring */
    lv_obj_set_style_bg_opa(half, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(half, false);
    lv_obj_t *cup = panel(half, 0, -6, 13, 13, C_AMBER, 6);
    lv_obj_set_style_bg_opa(cup, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(cup, false);
    lv_obj_set_style_border_width(cup, 2, 0);
    lv_obj_set_style_border_color(cup, C_AMBER, 0);
    lv_obj_set_clickable(panel(mic, 6, 15, 1, 3, C_AMBER, 0), false);
    lv_obj_set_clickable(panel(mic, 3, 18, 7, 2, C_AMBER, 0), false);
    lv_obj_align(label(u.src_btn, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_DOWN), LV_ALIGN_RIGHT_MID, -7, 0);
    /* history and settings */
    for (int i = 0; i < 2; i++) {
        lv_obj_t *gear = u.tool[i] = lv_button_create(bar);
        lv_obj_set_pos(gear, 334 + 52 * i, 4);
        lv_obj_set_size(gear, 48, 48);
        lv_obj_set_style_pad_all(gear, 0, 0);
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
    u.status = label(u.scr_deck, 360, PICK_Y + 14, 1, &lv_font_montserrat_14, C_AMBER, "");
    lv_obj_set_style_text_align(u.status, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_t *levels_l;
    u.levels = up_button(u.scr_deck, 360, PICK_Y, 76, 44, "LEVELS", &levels_l, levels_cb, NULL);
    lv_obj_set_hidden(u.levels, true);
    lv_obj_set_style_pad_all(u.levels, 0, 0);
    lv_obj_align(levels_l, LV_ALIGN_LEFT_MID, 17, 0);
    lv_obj_t *dot = panel(u.levels, 0, 0, 10, 10, C_RED, LV_RADIUS_CIRCLE);          /* it is about what is recorded, too */
    lv_obj_set_clickable(dot, false);
    lv_obj_align(dot, LV_ALIGN_LEFT_MID, 4, 0);
    u.spk_btn = up_button(u.scr_deck, 360, PICK_Y, 320, 44, "", &u.spk_l, speakers_cb, NULL);
    lv_obj_set_width(u.spk_l, 260);
    lv_obj_align(u.spk_l, LV_ALIGN_LEFT_MID, 30, 0);
    lv_obj_align(label(u.spk_btn, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_VOLUME_MAX), LV_ALIGN_LEFT_MID, 9, 0);
    u.spk_v = label(u.spk_btn, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_DOWN);
    lv_obj_align(u.spk_v, LV_ALIGN_RIGHT_MID, -8, 0);
    lv_obj_set_height(u.spk_l, LV_SIZE_CONTENT);            /* one line in the middle, or two */
    lv_obj_set_style_max_height(u.spk_l, 2 * lv_font_get_line_height(&lv_font_montserrat_14), 0);
    lv_label_set_long_mode(u.spk_l, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t *bay = panel(u.scr_deck, 8, BAY_Y, BAY_W, BAY_H, C_BAY, 14);
    lv_obj_set_style_border_width(bay, 2, 0);
    lv_obj_set_style_border_color(bay, lv_color_hex(0x2F2E34), 0);
    u.cassette = ui_cassette_create(bay);
    lv_obj_set_pos(u.cassette, (BAY_W - 4 - UI_CASSETTE_W) / 2, (BAY_H - 4 - UI_CASSETTE_H) / 2);
    lv_obj_set_clickable(u.cassette, true);                 /* tap: to the search */
    lv_obj_add_event_cb(u.cassette, cassette_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *photo = ui_cassette_photo(u.cassette);        /* the photo on it, or its empty place: the case, with the cover large */
    lv_obj_set_clickable(photo, true);
    lv_obj_add_event_cb(photo, photo_cb, LV_EVENT_CLICKED, NULL);
    u.words = up_box(bay, 0, 0, BAY_W - 4, BAY_H - 4, C_BAY, 12);       /* lies over it */
    ui_lyrics_create(u.words);
    ui_lyrics_set(NULL);
    u.find_btn = up_button(u.words, 120, BAY_H - 54, 220, 40, "FIND TIMED LYRICS", &u.find_l, find_cb, NULL);
    lv_obj_set_hidden(u.words, true);

    lv_obj_t *vfd = panel(u.scr_deck, 8, WIN_Y, BAY_W, WIN_H, lv_color_hex(0x0B0A0C), 8);
    lv_obj_set_style_border_width(vfd, 1, 0);
    lv_obj_set_style_border_color(vfd, C_LINE, 0);
    u.vfd_src = label(vfd, 14, 6, 190 + WM, &lv_font_montserrat_14, C_AMBER3, "");
    u.vfd_big = label(vfd, 14, 21, 236 + WM, &lv_font_montserrat_28, C_AMBER, "");
    u.vfd_dot = panel(vfd, 14, 31, 14, 14, C_RED, LV_RADIUS_CIRCLE);
    lv_obj_set_clickable(u.vfd_dot, false);
    lv_obj_set_hidden(u.vfd_dot, true);
    u.vfd_time = label(vfd, 14, 54, 236 + WM, &lv_font_montserrat_20, C_AMBER2, "");
    lv_label_set_long_mode(u.vfd_time, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(u.vfd_time, LV_SIZE_CONTENT);
    u.vfd_msg = label(vfd, 14, 106, 236 + WM, &lv_font_montserrat_20, C_AMBER3, "");
    lv_label_set_long_mode(u.vfd_msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(u.vfd_msg, 2 * lv_font_get_line_height(&lv_font_montserrat_20) + 2);
    u.name_btn = up_button(vfd, 206 + WM, 0, 44, 44, LV_SYMBOL_EDIT, NULL, name_cb, NULL);
    lv_obj_set_hidden(u.name_btn, true);
    u.info_btn = ui_details_button(vfd, 206 + WM, 4, 48, 48, C_AMBER, info_cb, NULL);
    lv_obj_set_hidden(u.info_btn, true);
    u.play_row = up_box(vfd, 0, ROW_Y, 262 + WM, 46, lv_color_hex(0x0B0A0C), 0);
    u.words_btn = up_button(u.play_row, 12, 3, 114 + WM / 2, 38, LV_SYMBOL_LIST "  LYRICS", &u.words_l, words_cb, NULL);
    u.sing_btn = up_button(u.play_row, 136 + WM / 2, 3, 114 + WM / 2, 38, "SING", &u.sing_l, sing_cb, NULL);
    u.art_btn = up_button(u.play_row, 114 + WM / 3, 3, 84 + WM / 3, 38, "FIND ART", &u.art_l, art_cb, NULL);
    lv_obj_set_hidden(u.play_row, true);
    u.stations_btn = up_button(u.play_row, 12, 3, 114 + WM / 2, 38, "STATIONS", NULL, radio_cb, NULL);
    u.radio_row = up_box(vfd, 0, ROW_Y, 262 + WM, 46, lv_color_hex(0x0B0A0C), 0);
    u.radio_btn = up_button(u.radio_row, 12, 3, 238 + WM, 38, UP_AIR "  RADIO", &u.radio_l, radio_cb, NULL);
    u.near_art = up_button(u.radio_row, 64, 3, 84, 38, "FIND ART", &u.near_art_l, art_cb, NULL);
    u.near_btn = up_button(u.radio_row, 136 + WM / 2, 3, 114 + WM / 2, 38, LV_SYMBOL_LIST "  LYRICS", &u.near_l, words_cb, NULL);
    ui_next_create(vfd, ROW2_Y - 52, 262 + WM, bay, BAY_W - 4, BAY_H - 4);                          /* the card goes over the words */
    /* it is like a recording, only that nothing has to be there to be recorded */
    u.scape_btn = up_button(vfd, 12, ROW2_Y + 3, 238 + WM, 38, LV_SYMBOL_PLUS "  NEW SOUNDSCAPE", NULL, scape_cb, NULL);
    u.mon_row = up_box(vfd, 0, ROW_Y, 262 + WM, 46, lv_color_hex(0x0B0A0C), 0);
    u.mon_btn = up_button(u.mon_row, 12, 3, 138 + WM, 38, "MONITOR", &u.mon_l, monitor_cb, NULL);
    u.mon_dn = up_button(u.mon_row, 156 + WM, 3, 44, 38, LV_SYMBOL_MINUS, NULL, mon_vol_cb, (void *)(intptr_t)TD_KEY_VOL_DOWN);
    u.mon_up = up_button(u.mon_row, 206 + WM, 3, 44, 38, LV_SYMBOL_PLUS, NULL, mon_vol_cb, (void *)(intptr_t)TD_KEY_VOL_UP);
    lv_obj_set_hidden(u.mon_row, true);
    u.vol_row = up_box(vfd, 0, ROW2_Y, 262 + WM, 46, lv_color_hex(0x0B0A0C), 0);
    up_text(u.vol_row, 14, 14, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_VOLUME_MAX "  VOLUME");
    up_button(u.vol_row, 156 + WM, 3, 44, 38, LV_SYMBOL_MINUS, NULL, mon_vol_cb, (void *)(intptr_t)TD_KEY_VOL_DOWN);
    up_button(u.vol_row, 206 + WM, 3, 44, 38, LV_SYMBOL_PLUS, NULL, mon_vol_cb, (void *)(intptr_t)TD_KEY_VOL_UP);
    lv_obj_set_hidden(u.vol_row, true);
    u.voice_row = up_box(vfd, 0, ROW2_Y, 262 + WM, 46, lv_color_hex(0x0B0A0C), 0);
    up_text(u.voice_row, 14, 14, 0, &lv_font_montserrat_14, C_AMBER, "VOCALS");
    u.voice_fader = up_fader(u.voice_row, 96, 20, 146 + WM, 0, 100, voice_cb, NULL);
    lv_slider_set_value(u.voice_fader, 100, false);
    lv_obj_set_hidden(u.voice_row, true);
    u.pair_row = up_box(vfd, 0, ROW_Y, 262 + WM, 46, lv_color_hex(0x0B0A0C), 0);
    u.pair_btn = up_button(u.pair_row, 12, 3, 238 + WM, 38, "", &u.pair_l, pair_cb, NULL);
    lv_obj_set_hidden(u.pair_row, true);
    /* VU meter: a row of LED segments, green for what plays, yellow for what is recorded, the top ones red. One for all channels. */
    u.vu = panel(u.scr_deck, 8, VU_Y, BAY_W, 28, lv_color_hex(0x0B0A0C), 6);
    lv_obj_set_style_border_width(u.vu, 1, 0);
    lv_obj_set_style_border_color(u.vu, C_LINE, 0);
    for (int i = 0; i < VU_SEGS; i++) u.vu_seg[i] = panel(u.vu, 9 + i * VU_STEP, 5, 12, 16, i >= VU_TOP ? C_VU_REC_OFF : C_VU_PLAY_OFF, 1);
    u.vu_db = -60.0f;

    /* in groups: REC PAUSE | REW PLAY FF | STOP | REPEAT SHUFFLE */
    const int sm = 48, md = 58, lg = 76, in = 4, gap = 8;
    const int x_rec = 8, x_pause = x_rec + sm + in, x_rew = x_pause + sm + gap, x_play = x_rew + sm + in, x_ff = x_play + lg + in,
              x_stop = x_ff + sm + gap, x_rep = x_stop + md + gap, split = x_rep + sm + in;
    u.keys[K_REC]      = key(u.scr_deck, x_rec, sm, NULL, NULL, TD_KEY_REC);
    u.keys[K_PLAY]     = key(u.scr_deck, x_play, lg, LV_SYMBOL_PLAY, NULL, TD_KEY_PLAY);
    u.keys[K_REW]      = key(u.scr_deck, x_rew, sm, LV_SYMBOL_PREV, NULL, TD_KEY_REW);
    u.keys[K_FF]       = key(u.scr_deck, x_ff, sm, LV_SYMBOL_NEXT, NULL, TD_KEY_FF);
    u.keys[K_STOP]     = key(u.scr_deck, x_stop, md, LV_SYMBOL_STOP " " LV_SYMBOL_EJECT, NULL, TD_KEY_STOP);
    u.keys[K_PAUSE]    = key(u.scr_deck, x_pause, sm, LV_SYMBOL_PAUSE, NULL, TD_KEY_PAUSE);
    u.keys[K_REPEAT]   = key(u.scr_deck, x_rep, sm, LV_SYMBOL_LOOP, NULL, TD_KEY_PLAY);
    lv_obj_remove_event_cb(u.keys[K_REPEAT], key_cb);     /* a setting, not the transport */
    lv_obj_add_event_cb(u.keys[K_REPEAT], repeat_cb, LV_EVENT_CLICKED, NULL);
    u.keys[K_SPLIT] = key(u.scr_deck, split, UI_UP_W - 8 - split, LV_SYMBOL_CUT, "SPLIT", TD_KEY_SPLIT);
    u.keys[K_SHUFFLE] = key(u.scr_deck, split, UI_UP_W - 8 - split, LV_SYMBOL_SHUFFLE, NULL, TD_KEY_PLAY);       /* shares the SPLIT key's place */
    lv_obj_remove_event_cb(u.keys[K_SHUFFLE], key_cb);
    lv_obj_add_event_cb(u.keys[K_SHUFFLE], shuffle_cb, LV_EVENT_CLICKED, NULL);

    build_lights();

    ui_speakers_create(u.scr_deck);

    lv_timer_create(tick_cb, 250, NULL);
    u.vu_timer = lv_timer_create(vu_cb, 33, NULL);
}

/* a black layer on top of whatever screen is showing; any tap removes it */
static void build_blank(void)
{
    u.blank = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(u.blank);
    lv_obj_set_size(u.blank, UI_UP_W, UI_UP_H);
    lv_obj_set_style_bg_color(u.blank, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(u.blank, LV_OPA_COVER, 0);
    lv_obj_set_clickable(u.blank, true);
    lv_obj_add_event_cb(u.blank, blank_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_set_hidden(u.blank, true);
}

#ifdef TD_NO_BOOT_SCREEN                    /* the boards (src/CMakeLists.txt): no name, cassette and line of greeting while it starts;
                                             * the screen it starts on is plain until the library is there, and goes then as before */
static void boot_screen(void)
{
    u.scr_boot = lv_screen_active();
    lv_obj_set_style_bg_color(u.scr_boot, C_FACE, 0);
}
#else
#ifdef TD_STORE                             /* nothing records there */
#define TAG_LINE "Find your songs by ear"
#else
#define TAG_LINE "Record off the radio"
#endif
#include "ui_hello.h"
static void boot_screen(void)
{
    lv_obj_t *scr = lv_screen_active();
    u.scr_boot = scr;
    lv_obj_set_style_bg_color(scr, C_FACE, 0);
    lv_obj_t *t = label(scr, 0, 24, 0, &lv_font_montserrat_40, C_TEXT, DECK_NAME);
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -230);
    lv_obj_t *c = ui_cassette_create(scr);
    lv_obj_align(c, LV_ALIGN_CENTER, 0, -20);
    ui_cassette_set_label(c, "Tape Deck", TAG_LINE);
    ui_cassette_set_footer(c, "HELLO");
    ui_cassette_set_art(c, k_hello_art, 80, 80);
    ui_cassette_set_spinning(c, 1);
    lv_obj_t *tag = label(scr, 0, 0, 0, &lv_font_montserrat_20, lv_color_hex(0xF2E8D0), TAG_LINE " with Tape Deck");
    lv_obj_align(tag, LV_ALIGN_CENTER, 0, 170);
}
#endif

static void boot_over(void)
{
    if (u.scr_boot) lv_obj_delete(u.scr_boot);
    u.scr_boot = NULL;
}

/* ---- public ------------------------------------------------------------------------- */
esp_err_t ui_init(void)
{
    if (board_display_start() != ESP_OK) { ESP_LOGE(TAG, "display start failed"); return ESP_FAIL; }
    board_display_lock(0);
    u.song_id = LIB_NONE;
    board_display_turn(true);
    ui_glide_start(lv_indev_get_next(NULL));
    lv_obj_set_style_bg_color(lv_layer_bottom(), C_FACE, 0);      /* LVGL's own is white: seen where no screen is, while two of them go across a corner */
    boot_screen();
    u.scr_case = ui_case_create(case_away, case_song, case_volume, case_pause);
    build_deck();
    u.scr_settings = ui_settings_create();
    u.scr_history = ui_history_create();
    u.scr_find = ui_find_create();
#ifndef TD_NO_WORKBENCH                     /* the boards have none (src/CMakeLists.txt) */
    u.scr_bench = ui_workbench_create();
#endif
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
#ifdef TD_STORE
    ui_show_find();
    return;
#endif
    board_display_lock(0);
    ui_radio_close();
    go(u.scr_deck);
    boot_over();
    refresh_state();
    board_display_unlock();
}

static void near_away(bool back);
void ui_set_state(deck_state_t s)
{
    board_display_lock(0);
    const bool other = s != u.state;
    if (other) ui_devices_pick(NULL, NULL, 0, NULL);            /* a list that is open is about before */
    u.state = s;
    if (u.heard[0] && s != DECK_STOPPED && s != DECK_SPEAKER_PICK) { u.heard[0] = 0; if (!u.flash_until) msg_rest(); }
    if (s != DECK_STOPPED && s != DECK_SPEAKER_PICK) near_away(!is_rec_role());          /* PLAY goes on with the tape that is in */
    /* only once: the first song says what it is before the deck has left DECK_SPEAKER_PICK */
    const bool stopped = s == DECK_STOPPED || s == DECK_SPEAKER_PICK;
    if (other && (stopped ? u.song_id == LIB_NONE : is_rec_role() && (u.song_id != LIB_NONE || u.station[0]))) {      /* a song or station stays in; REC takes a new tape */
        if (!stopped) u.station[0] = 0;
        u.song_id = LIB_NONE;
        u.queue_len = 0;
        u.play_pos = 0;
        memset(&u.meta, 0, sizeof u.meta);
        if (s == DECK_STOPPED) memset(&u.codec, 0, sizeof u.codec);
        set_art(NULL);
    }
    refresh_state();
    /* its meters only move while the microphone is listened to */
    if (s != DECK_REC_STANDBY && s != DECK_RECORDING && s != DECK_REC_PAUSED && lv_screen_active() == u.scr_inputs) go(u.scr_deck);
    ui_inputs_refresh();
    board_display_unlock();
}

void ui_set_track(const td_track_meta_t *m)
{
    board_display_lock(0);
    if (u.song_id != LIB_NONE || rests_radio()) { board_display_unlock(); return; }       /* a phone; the tape that is in is another */
    peek(m->title, m->artist);
    u.meta = *m;
    ui_taping_track(m);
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
    u.rests = false;
    snprintf(u.source, sizeof u.source, "%s", name ? (name[0] ? name : "PHONE") : "");
    if (!name) memset(&u.codec, 0, sizeof u.codec);
    if (!name && u.song_id == LIB_NONE) { memset(&u.meta, 0, sizeof u.meta); set_art(NULL); ui_taping_track(NULL); }
    ui_taping_phone(u.source);
    if (u.state == DECK_REC_STANDBY) { refresh_state(); if (name) ui_label(u.vfd_time, "Press play on your phone"); }
    refresh_status();
    refresh_label();
    board_display_unlock();
}

void ui_phone_rests(bool rests)              /* the lamps see it at their next tick */
{
    board_display_lock(0);
    u.rests = rests;
    refresh_sign();
    board_display_unlock();
}

void ui_set_pairing(bool on)
{
    board_display_lock(0);
    u.pairing = on;
    ui_taping_pairing(on);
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
    refresh_status();
    board_display_unlock();
}

bool ui_taping_visible(void) { return ui_taping_shown(); }
void ui_play_position(uint32_t ms, uint32_t ago) { ui_taping_position(ms, ago); }
bool ui_deck_visible(void)
{
#if defined(TD_STORE) || defined(TD_NO_DECK)
    return false;
#endif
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
    if (lv_screen_active() == u.scr_find) ui_find_note(msg);
    u.flash_until = lv_tick_get() + 5000;
    if (!u.flash_until) u.flash_until = 1;
    name_offer(LIB_NONE);
    refresh_next();
    board_display_unlock();
}

void ui_progress(const char *line, const char *brief, void (*stop)(void))
{
    board_display_lock(0);
    s_prog_stop = stop;
    lv_obj_set_hidden(u.sub_x, !line);
    lv_obj_set_width(u.sub, line ? 176 : 212);
    ui_label(u.sub, line ? brief : SUBTITLE);
    lv_obj_set_style_text_color(u.sub, line ? C_AMBER : C_MUTED, 0);
    ui_find_progress(line, stop);
    board_display_unlock();
}

void ui_heard(const char *msg)
{
    board_display_lock(0);
    snprintf(u.heard, sizeof u.heard, "%s", msg ? msg : "");
    if (!u.flash_until) msg_rest();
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
#if defined(TD_STORE) || defined(TD_NO_RADIO_PAGE)      /* the stations are in the library there: the apps for the App Store, and the boards */
    return;
#endif
    board_display_lock(0);
    go(u.scr_deck);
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

void ui_mix_add(pick_by_t by, const char *name, uint32_t song)
{
    static pick_t *p;
    static uint32_t n;
    board_display_lock(0);
    if (n && !app_mix_in()) { pick_free(p, n); p = NULL; n = 0; }      /* another tape has come in since: a new mix */
    pick_t one = { 0 }, *more = (song != LIB_NONE ? pick_song(&one, song) : pick_named(&one, by, name, NULL)) ? &one : NULL;
    for (uint32_t i = 0; more && i < n; i++) if (pick_same(&p[i], &one)) { pick_drop(&one); more = NULL; }       /* it is on it already */
    if (more && (more = realloc(p, (n + 1) * sizeof *p))) {
        p = more;
        p[n++] = one;
        td_list_req_t r = { .first = LIB_NONE, .mix = true, .picks = picks_in_order(p, n, LIB_BY_ARTIST), .npicks = n };
        if (r.picks && td_post(TD_EVT_UI_MIX, &r, sizeof r) != ESP_OK) pick_free(r.picks, n);
    }
    board_display_unlock();
}

void ui_stations_changed(void)
{
    board_display_lock(0);
    ui_radio_refresh();
    ui_find_stations_changed();
    board_display_unlock();
}

void ui_set_taping(bool on, bool paused)
{
    board_display_lock(0);
    u.taping = on;
    u.tape_waits = on && paused;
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

/* ---- play side -------------------------------------------------------------------------- */
/* TD_STORE, the apps for the App Store: only the library. The deck, the radio, the inputs, the workbench and the history are never shown */
void ui_show_find(void)
{
    board_display_lock(0);
    ui_radio_close();
    ui_find_open();
    go(u.scr_find);
    boot_over();
    board_display_unlock();
}

void ui_show_deck_anim(void)
{
#ifdef TD_STORE
    ui_show_find();
    return;
#endif
    board_display_lock(0);
    ui_radio_close();
    go(u.scr_deck);
    refresh_state();
    board_display_unlock();
}

void ui_covers_changed(void)
{
    board_display_lock(0);
    ui_details_cover();
    board_display_unlock();
}

/* What the library has of a song, looked up before the display is locked: that may wait for the card. To be freed; NULL: none */
static lib_track_t *look_up(uint32_t id)
{
    lib_track_t *t = id == LIB_NONE ? NULL : malloc(sizeof *t);
    if (t && !library_get(id, t)) { free(t); t = NULL; }
    return t;
}
static void put_song(const lib_track_t *t)                   /* NULL: none */
{
    memset(&u.meta, 0, sizeof u.meta);
    u.song_id = t ? t->id : LIB_NONE;
    if (!t) { u.queue_len = 0; u.play_pos = 0; set_art(NULL); return; }
    snprintf(u.meta.title, sizeof u.meta.title, "%s", t->title);
    snprintf(u.meta.artist, sizeof u.meta.artist, "%s", t->artist);
    snprintf(u.meta.album, sizeof u.meta.album, "%s", t->album);
    u.meta.track_no = t->track_no;
    u.meta.track_total = t->track_total;
    u.meta.duration_ms = t->duration_ms;
}

/* ---- the tape shows what is on in the room ---- */
static void near_words(lyrics_t *l, ui_find_t find)
{
    ui_lyrics_set(l);
    u.find = find;
    u.near_placed = false;
}

static void near_put(void)                                   /* of the song that was put in */
{
    if (u.song_id != LIB_NONE) player_cover(u.song_id);                       /* comes in a moment */
    ui_cassette_set_heard(u.cassette, u.near);
    refresh_state();
}

/* back: the tape that is in is shown again. Otherwise another one comes in now */
static void near_away(bool back)
{
    if (!u.near) return;
    u.near = false;
    u.find_art = FIND_CANT;
    near_words(NULL, FIND_CANT);
    ui_cassette_set_heard(u.cassette, false);
    if (!back) return;
    u.play_pos = u.was.pos;
    u.queue_pos = u.was.queue_pos;
    u.queue_len = u.was.queue_len;
    u.queue_gen = u.was.queue_gen;
    u.fm = u.was.fm;
    snprintf(u.station, sizeof u.station, "%s", u.was.station);
    set_art(NULL);
    u.song_id = u.was.id != LIB_NONE && library_has(u.was.id) ? u.was.id : LIB_NONE;
    if (u.song_id == LIB_NONE) { memset(&u.meta, 0, sizeof u.meta); u.queue_len = 0; u.play_pos = 0; } else u.meta = u.was.meta;
    near_put();
}

void ui_library_changed(void)
{
    const uint32_t id = u.song_id;
    lib_track_t *t = look_up(id);
    board_display_lock(0);
    ui_history_names_changed();
    ui_find_library_changed();
    ui_next_changed();
    if (rests()) {                                  /* it may have another name now, or be gone */
        if (id == u.song_id) put_song(t);           /* else another one has come in meanwhile */
        refresh_state();
    }
    board_display_unlock();
    free(t);
}

void ui_set_last(uint32_t id, uint32_t pos_ms)
{
    lib_track_t *t = look_up(id);
    board_display_lock(0);
    u.play_pos = pos_ms;
    u.station[0] = 0;
    put_song(t);
    refresh_state();
    board_display_unlock();
    free(t);
}

void ui_set_last_station(const char *name, uint16_t fm)
{
    board_display_lock(0);
    put_song(NULL);
    snprintf(u.station, sizeof u.station, "%s", name[0] ? name : "Radio");
    u.fm = fm;
    refresh_state();
    board_display_unlock();
}

void ui_set_now_playing(const td_now_playing_t *np)
{
    board_display_lock(0);
    near_away(false);
    peek(np->title, np->artist);
    if (strcmp(np->title, u.meta.title) || strcmp(np->artist, u.meta.artist)) u.song_at = lv_tick_get();
    memset(&u.meta, 0, sizeof u.meta);
    snprintf(u.meta.title, sizeof u.meta.title, "%s", np->title);
    snprintf(u.meta.artist, sizeof u.meta.artist, "%s", np->artist);
    snprintf(u.meta.album, sizeof u.meta.album, "%s", np->album);
    u.meta.track_no = np->track_no;
    u.meta.track_total = np->track_total;
    u.meta.duration_ms = np->duration_ms;
    u.song_id = np->radio ? LIB_NONE : np->id;
    snprintf(u.station, sizeof u.station, "%s", np->radio ? np->album : "");
    u.queue_pos = np->queue_pos;
    u.queue_len = np->queue_len;
    u.queue_gen = queue_generation();
    if (!np->radio || !u.radio) u.play_pos = 0;
    u.radio = np->radio;
    if (u.radio) { static station_t st IN_PSRAM; radio_station(&st); u.fm = st.fm; u.radio_kbps = st.kbps; }
    ui_history_mark_playing(np->id);
    ui_history_now(np->title[0] ? np->title : np->album, np->title[0] ? np->artist : "", np->radio ? LIB_NONE : np->id, false);
#ifdef TD_RADIO_FIND                        /* no other place says which station it is */
    if (np->radio) {
        char song[sizeof np->artist + sizeof np->title + 4];
        snprintf(song, sizeof song, "%s%s%s", np->artist, np->artist[0] && np->title[0] ? " - " : "", np->title);
        ui_find_now(np->album, song, LIB_NONE, 0);
    } else
#endif
    ui_find_now(np->title[0] ? np->title : np->album, np->artist, np->radio ? LIB_NONE : np->id, np->duration_ms);
    refresh_state();
    ui_devices_drop_refresh();             /* the list of sources is another one for the radio */
    peek_now();
    board_display_unlock();
}

void ui_set_play_state(td_play_state_t st)
{
    board_display_lock(0);
    u.play_state = st;
    if (st == TD_PLAY_STOPPED) { ui_find_words(false); ui_history_mark_playing(LIB_NONE); ui_history_now(NULL, "", LIB_NONE, false); ui_find_now(NULL, "", LIB_NONE, 0); }
    ui_find_playing(st == TD_PLAY_PLAYING, st == TD_PLAY_WAITING);
    refresh_state();
    board_display_unlock();
}

void ui_set_lyrics(lyrics_t *l, ui_find_t find)
{
    board_display_lock(0);
    ui_lyrics_set(l);
    ui_find_words(ui_lyrics_have());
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

void ui_set_find_art(ui_find_t find)
{
    board_display_lock(0);
    u.find_art = find;
    refresh_level();
    board_display_unlock();
}

void ui_pop_words(lyrics_t *l, const char *title, const char *artist, uint32_t ms, bool open)
{
    board_display_lock(0);
    ui_find_room_words(l, title, artist, ms, open);
    board_display_unlock();
}
void ui_pop_words_over(void)
{
    board_display_lock(0);
    ui_find_room_words_over();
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
#ifdef TD_STORE
    return;
#endif
    board_display_lock(0);
    ui_inputs_open();
    go(u.scr_inputs);
    ui_inputs_refresh();
    board_display_unlock();
}

void ui_inputs_changed(void)
{
    board_display_lock(0);
    ui_inputs_refresh();
    refresh_level();
    board_display_unlock();
}

void ui_show_workbench(void)
{
#if defined(TD_STORE) || defined(TD_NO_WORKBENCH)
    return;
#endif
    board_display_lock(0);
    ui_workbench_open();
    go(u.scr_bench);
    board_display_unlock();
}

#ifdef TD_NO_WORKBENCH                      /* there is no such screen to bring up to date */
void ui_workbench_changed(void) {}
void ui_workbench_say(const char *msg) { (void)msg; }
#else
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
#endif

void ui_set_play_pos(uint32_t ms)
{
    board_display_lock(0);
    u.play_pos = ms;
    ui_find_pos(ms);
    if (rests()) refresh_state();
    board_display_unlock();
}

void ui_set_speaker(const char *name, bool connected)
{
    board_display_lock(0);
    snprintf(u.speaker, sizeof u.speaker, "%s", name ? name : "");
    u.speaker_connected = connected && name;
    if (name && app_settings()->output == OUT_BT) snprintf(u.spk_last, sizeof u.spk_last, "%s", name);
    ui_speakers_set(name, connected);
    refresh_status();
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
#ifdef TD_STORE
    return;
#endif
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
    if (lv_screen_active() == u.scr_find) ui_speakers_on(u.scr_find);      /* asked for there (its list of outputs): it stays there */
#ifdef TD_NO_DECK                           /* asked for elsewhere, the settings: the library is where it can be seen */
    else { ui_find_open(); ui_speakers_on(u.scr_find); go(u.scr_find); }
#else
    else { ui_speakers_on(u.scr_deck); go(u.scr_deck); }
#endif
    ui_speakers_show();
    board_display_unlock();
}

void ui_speakers_cant(const char *why)
{
    board_display_lock(0);
    ui_speakers_trouble(why);
    board_display_unlock();
}

void ui_speakers_clear(bool scanning)
{
    board_display_lock(0);
    ui_speakers_wipe(scanning);
    board_display_unlock();
}

void ui_speakers_scanning(void)
{
    board_display_lock(0);
    ui_speakers_scan();
    board_display_unlock();
}

bool ui_speakers_open(void)
{
    board_display_lock(0);
    const bool open = ui_speakers_shown() && lv_screen_active() == u.scr_deck;
    board_display_unlock();
    return open;
}

void ui_speaker_found(const td_peer_t *p)
{
    board_display_lock(0);
    ui_speakers_add(p);
    board_display_unlock();
}

void ui_speakers_done(void)
{
    board_display_lock(0);
    ui_speakers_scanned();
    board_display_unlock();
}

void ui_set_modes(bool shuffle, uint8_t repeat)
{
    board_display_lock(0);
    (void)shuffle; (void)repeat;                    /* app_settings() has them */
    ui_find_modes();
    lights();
    board_display_unlock();
}

/* ---- settings, wake ------------------------------------------------------------- */
void ui_show_settings(void)
{
    board_display_lock(0);
    ui_settings_refresh();
    go(u.scr_settings);
    board_display_unlock();
}

void ui_set_nearby_places(const uint32_t *ms, int n, uint32_t heard_ms)
{
    board_display_lock(0);
    ui_find_heard_places(ms, n, heard_ms);
    board_display_unlock();
}
void ui_set_nearby_at(uint32_t ms)
{
    board_display_lock(0);
    ui_find_heard_at(ms);
    board_display_unlock();
}
void ui_set_nearby(const char *title, const char *artist, uint32_t id)
{
    lib_track_t *t = title && library_has(id) ? look_up(id) : NULL;
    board_display_lock(0);
    ui_history_now(title, artist, id, true);
    ui_find_heard(title, id);
    if (!title) near_away(true);
    else if ((u.state == DECK_STOPPED || u.state == DECK_SPEAKER_PICK) && t) {
        near_words(NULL, FIND_CANT);
        if (!u.near) {
            u.was.id = u.song_id;
            u.was.meta = u.meta;
            u.was.pos = u.play_pos;
            u.was.queue_pos = u.queue_pos;
            u.was.queue_len = u.queue_len;
            u.was.queue_gen = u.queue_gen;
            u.was.fm = u.fm;
            snprintf(u.was.station, sizeof u.was.station, "%s", u.station);
        }
        u.near = true;
        u.station[0] = 0;
        u.play_pos = u.queue_len = 0;
        set_art(NULL);
        put_song(t);
        near_put();
    }
    board_display_unlock();
    free(t);
}

void ui_set_heard_words(lyrics_t *l, ui_find_t find, uint32_t ms)
{
    board_display_lock(0);
    if (!u.near) { if (l) lyrics_free(l); board_display_unlock(); return; }
    near_words(l, find);
    u.near_placed = true;
    u.near_begin = lv_tick_get() - ms;
    refresh_level();
    board_display_unlock();
}

void ui_show_history(void)
{
#if defined(TD_STORE) || defined(TD_NO_DECK)
    return;
#endif
    board_display_lock(0);
    ui_history_refresh();
    ui_history_open(lv_screen_active() == u.scr_find);
    go(u.scr_history);
    board_display_unlock();
}

void ui_net_changed(void)
{
    board_display_lock(0);
    ui_wifi_changed();
    ui_settings_refresh();
    board_display_unlock();
}

void ui_group_news(void)
{
    board_display_lock(0);
    ui_find_reach();
    ui_group_changed();
    ui_settings_refresh();
    board_display_unlock();
}

void ui_server_changed(void)
{
    board_display_lock(0);
    ui_server_refresh();
#ifndef TD_NO_WORKBENCH
    ui_workbench_refresh();
#endif
    ui_settings_refresh();
    board_display_unlock();
}

void ui_settings_changed(void)
{
    board_display_lock(0);
    ui_settings_refresh();
    ui_devices_drop_refresh();
    ui_history_refresh();
    refresh_status();
    refresh_level();
    board_display_unlock();
}

void ui_update_changed(const char *why_not)
{
    board_display_lock(0);
    ui_settings_update(why_not);
    board_display_unlock();
}

void ui_settings_info(const char *storage, const char *about)
{
    board_display_lock(0);
    ui_settings_set_info(storage, about);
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

void ui_away(bool away)
{
    board_display_lock(0);
    s_away = away;
    if (!away) ui_find_back();
    lv_display_trigger_activity(NULL);
    if (u.blank && lv_obj_is_hidden(u.blank) == away) set_blank(away);
    board_display_unlock();
}
