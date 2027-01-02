#include "ui/ui_taping.h"
#include "app/psram.h"
#include "app/app_state.h"
#include "app/called.h"
#include "rec/recorder.h"
#include "bt/bt_known.h"
#include "ui/ui.h"
#include "ui/ui_find.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "ui/ui_width.h"
#include <stdio.h>
#include <string.h>

#define PIC   240                                            /* the cover: ART_S, three times as large */
#define BAR_W (UI_UP_W - 48)
#define ART_Y 84
#define CALL_MS 8000                                         /* so long a phone that is called has to answer */
static struct {
    lv_obj_t      *over, *art, *none, *title, *who, *all, *bar, *time, *state;
    lv_image_dsc_t dsc;
    uint16_t       px[ART_S * ART_S];
    uint16_t       w, h;
    uint16_t      *big;                                      /* the cover as large as the deck has it, while this is up; NULL: the small one is drawn larger */
    uint16_t       bw, bh;
    uint32_t       duration_ms, shown_at;
    bool           armed, pairing;                           /* armed: the deck has got as far as REC since this came up */
    bool           taped;                                   /* there was sound to record since it is shown */
    bool           fresh;                                    /* a new phone is wanted, whichever is connected or known */
    uint32_t       asked;                                    /* when the deck was told to let a new phone in; 0: not since this came up */
    known_t        known[KNOWN_MAX];
    lv_obj_t      *dot;                                      /* red: blinks until sound comes from the phone, then stays */
    lv_obj_t      *spk, *spk_l, *vol;                        /* the speaker that plays along: on or off, and how loud */
    bool           vol_held;
    bool           rests;                                   /* the phone is paused, and the tape waits for it */
    bool           calling;                                  /* the deck is calling the phone that was here last: the list waits for how that ends */
    bool           pos_known;                                /* the phone has said where in the song it is: it may have begun in the middle */
    uint32_t       pos_ms, pos_at;
    char           t_title[TD_META_STR], t_who[TD_META_STR], phone[64];   /* phone "": none is connected */
} s IN_PSRAM;

bool ui_taping_shown(void) { return s.over != NULL; }

static void clock_of(char *b, size_t n, uint32_t ms) { snprintf(b, n, "%u:%02u", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60)); }

static void fill(void)
{
    if (!s.over) return;
    char none[160];
    char how[80];
    const bool there = s.phone[0] && !s.fresh;
    snprintf(none, sizeof none, s.fresh ? "Pair a new phone" : s.calling ? "Calling your phone" : "Waiting for a phone");
    snprintf(how, sizeof how, "On the phone, choose \"%s\" under Bluetooth", deck_called());
    if (there) snprintf(none, sizeof none, "%s is connected", s.phone);
    ui_label(s.title, s.t_title[0] ? s.t_title : none);
    ui_label(s.who, s.t_title[0] ? s.t_who : there ? "Press play on it" : s.calling ? "It connects by itself if it is near" : how);
    lv_image_set_src(s.art, NULL);
    lv_image_cache_drop(&s.dsc);
    const bool pic = s.w && s.h;
    if (pic) {
        memset(&s.dsc, 0, sizeof s.dsc);
        s.dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        s.dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        const uint16_t w = s.big ? s.bw : s.w, h = s.big ? s.bh : s.h, longer = w > h ? w : h;
        s.dsc.header.w = w;
        s.dsc.header.h = h;
        s.dsc.header.stride = (uint32_t)w * 2;
        s.dsc.data = (const uint8_t *)(s.big ? s.big : s.px);
        s.dsc.data_size = (uint32_t)w * h * 2;
        lv_image_set_src(s.art, &s.dsc);
        lv_obj_set_pos(s.art, (UI_UP_W - w) / 2, ART_Y + (PIC - h) / 2);          /* it grows or shrinks about its middle */
        lv_image_set_scale(s.art, 256u * PIC / longer);
    }
    lv_obj_set_hidden(s.art, !pic);
    lv_obj_set_hidden(s.none, pic);
}

/* To the phone the deck is a speaker: it is chosen there. waits: none is connected, and the one of last time isn't being
 * called. New ones are let in for as long as that is on the screen */
static void pair(uint8_t how) { td_post(TD_EVT_UI_PAIR, &how, sizeof how); }
bool ui_taping_waits(void) { return s.over && !s.calling && (s.fresh || !s.phone[0]); }
static bool knows_a_phone(void)
{
    const int n = known_list(s.known);
    for (int i = 0; i < n; i++) if (s.known[i].kind == KNOWN_PHONE) return true;
    return false;
}

/* It is over: what was recorded is in the list then, the latest album first */
static void quit(void) { const bool taped = s.taped; ui_taping_show(NULL); if (taped) ui_find_newest(); }

/* how far it is: of the song, if its length is known; else how much is on the tape */
static void on_timer(lv_timer_t *t)
{
    (void)t;
    if (!s.over) return;
    const deck_state_t st = app_state_get();
    const bool runs = st == DECK_RECORDING, rec = runs || st == DECK_REC_PAUSED || st == DECK_REC_STANDBY;
    if (rec) s.armed = true;
    if (runs) s.taped = true;
    /* it was ended elsewhere. But the REC that came with this screen takes a moment to get there, or doesn't: no card, no memory */
    if (!rec && (s.armed || lv_tick_elaps(s.shown_at) > 3000)) { quit(); return; }
    if (s.calling && (s.phone[0] || lv_tick_elaps(s.shown_at) > CALL_MS)) {      /* it has answered, or it won't */
        s.calling = false;
        fill();
    }
    if (ui_taping_waits() && !s.pairing && st == DECK_REC_STANDBY && (!s.asked || lv_tick_elaps(s.asked) > 3000)) {      /* also when its time is over */
        s.asked = lv_tick_get() | 1;
        pair(PAIR_OPEN);
    }
    const uint32_t track = recorder_track_ms(), total = recorder_elapsed_ms();
    char a[16], b[16], line[48];
    const bool known = s.duration_ms != 0;
    lv_obj_set_hidden(s.all, !known);
    lv_obj_set_hidden(s.bar, !known);
    if (known) {
        /* where the phone is, if it says so, and on from there while it stays silent (it says it every second, or is asked after 3); else what is on the tape */
        uint32_t on = lv_tick_elaps(s.pos_at);
        if (!runs || s.rests) on = 0; else if (on > 10000) on = 10000;
        const uint32_t now = s.pos_known ? s.pos_ms + on : track;
        const uint32_t at = now < s.duration_ms ? now : s.duration_ms;
        lv_obj_set_width(s.bar, at ? 4 + (int32_t)((uint64_t)(BAR_W - 4) * at / s.duration_ms) : 0);
        clock_of(a, sizeof a, at);
        clock_of(b, sizeof b, s.duration_ms);
        snprintf(line, sizeof line, "%s / %s", a, b);
    } else {
        clock_of(a, sizeof a, total);
        snprintf(line, sizeof line, "%s recorded", a);
    }
    ui_label(s.time, line);
    const bool heard = app_heard_here();
    up_lit(s.spk, s.spk_l, heard);
    ui_label(s.spk_l, heard ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_MUTE);
    lv_obj_set_style_opa(s.vol, heard ? LV_OPA_COVER : LV_OPA_40, 0);
    if (heard && !s.vol_held && app_volume() >= 0 && lv_slider_get_value(s.vol) != app_volume()) lv_slider_set_value(s.vol, app_volume(), LV_ANIM_OFF);
    ui_label(s.state, runs && !s.rests ? LV_SYMBOL_BLUETOOTH "  RECORDING" : runs || st == DECK_REC_PAUSED ? LV_SYMBOL_BLUETOOTH "  PAUSED" : !s.phone[0] ? LV_SYMBOL_BLUETOOTH "  NO PHONE CONNECTED" : LV_SYMBOL_BLUETOOTH "  READY");
}

static void on_spk(lv_event_t *e) { (void)e; const bool on = !app_heard_here(); td_post(TD_EVT_UI_MONITOR_HERE, &on, sizeof on); }
static void on_vol(lv_event_t *e)
{
    const lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) s.vol_held = true;
    else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) s.vol_held = false;
    else if (c == LV_EVENT_VALUE_CHANGED) { const uint8_t v = (uint8_t)lv_slider_get_value(s.vol); td_post(TD_EVT_UI_VOLUME, &v, sizeof v); }
}

static void on_x(lv_event_t *e) { (void)e; quit(); td_key(TD_KEY_STOP, false); }

void ui_taping_show(lv_obj_t *screen)
{
    s.fresh = false;
    s.asked = 0;
    if (s.over) { lv_image_set_src(s.art, NULL); lv_image_cache_drop(&s.dsc); lv_obj_delete_async(s.over); s.over = NULL; lv_free(s.big); s.big = NULL; }
    if (!screen) return;
    s.over = up_box(screen, 0, 0, UI_UP_W, UI_UP_H, C_FACE, 0);
    lv_obj_set_clickable(s.over, true);                     /* nothing gets through to the list */
    up_box(s.over, 0, 0, UI_UP_W, 48, C_BAR, 0);
    s.dot = up_box(s.over, 14, 14, 20, 20, lv_color_hex(0xE0241A), 10);
    s.state = up_text(s.over, 46, 15, UI_UP_W - 110, &lv_font_montserrat_14, C_AMBER, "");
    up_button(s.over, UI_UP_W - 54, 8, 46, 32, LV_SYMBOL_CLOSE, NULL, on_x, NULL);
    const int x = (UI_UP_W - PIC) / 2, y = ART_Y;
    s.none = up_box(s.over, x, y, PIC, PIC, C_BAR, 6);
    lv_obj_center(up_text(s.none, 0, 0, 0, &lv_font_montserrat_14, C_MUTED, "no cover"));
    s.art = lv_image_create(s.over);
    lv_obj_set_pos(s.art, x + (PIC - ART_S) / 2, y + (PIC - ART_S) / 2);      /* it grows about its middle */
    s.title = up_text(s.over, 24, y + PIC + 28, UI_UP_W - 48, &lv_font_montserrat_20, C_TEXT, "");
    s.who = up_text(s.over, 24, y + PIC + 60, UI_UP_W - 48, &lv_font_montserrat_14, C_MUTED, "");
    lv_label_set_long_mode(s.title, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_long_mode(s.who, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(s.title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(s.who, LV_TEXT_ALIGN_CENTER, 0);
    s.all = up_box(s.over, 24, y + PIC + 104, BAR_W, 12, C_LINE, 4);
    s.bar = up_box(s.over, 24, y + PIC + 104, 0, 12, C_AMBER, 4);
    s.time = up_text(s.over, 24, y + PIC + 126, UI_UP_W - 48, &lv_font_montserrat_20, C_AMBER, "");
    lv_obj_set_style_text_align(s.time, LV_TEXT_ALIGN_CENTER, 0);
    /* the board's speaker playing along: off or on, and how loud */
    s.spk = up_button(s.over, 24, UI_UP_H - 72, 64, 44, LV_SYMBOL_VOLUME_MAX, &s.spk_l, on_spk, NULL);
    s.vol = lv_slider_create(s.over);
    lv_obj_set_pos(s.vol, 24 + 64 + 28, UI_UP_H - 72 + 16);
    lv_obj_set_size(s.vol, UI_UP_W - 24 - 64 - 28 - 40, 12);
    lv_slider_set_range(s.vol, 0, 127);
    lv_slider_set_value(s.vol, app_volume() < 0 ? 0 : app_volume(), LV_ANIM_OFF);
    lv_obj_set_ext_click_area(s.vol, 16);
    lv_obj_set_style_bg_color(s.vol, C_LINE, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s.vol, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s.vol, C_AMBER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s.vol, C_AMBER, LV_PART_KNOB);
    lv_obj_add_event_cb(s.vol, on_vol, LV_EVENT_ALL, NULL);
    s.vol_held = false;
    s.pos_known = false;
    s.armed = s.taped = false;
    s.shown_at = lv_tick_get();
    static lv_timer_t *timer;
    if (!timer) timer = lv_timer_create(on_timer, 500, NULL);
    /* no phone yet: the deck calls the one that was here last. Meanwhile, and if there is none, it can be chosen on any phone */
    s.calling = !s.phone[0] && knows_a_phone();
    fill();
    on_timer(NULL);
}

void ui_taping_new(void)
{
    if (!s.over) return;
    s.calling = false;                                       /* the one of last time isn't wanted */
    s.fresh = true;
    s.asked = lv_tick_get() | 1;
    pair(PAIR_NEW);
    fill();
}

void ui_taping_lamp(bool lit, bool blue)
{
    if (!s.over) return;
    lv_obj_set_style_bg_color(s.dot, lv_color_hex(blue ? 0x2A6BFF : 0xE0241A), 0);
    lv_obj_set_style_opa(s.dot, lit ? LV_OPA_COVER : LV_OPA_20, 0);
}

void ui_taping_rests(bool rests) { s.rests = rests; }

void ui_taping_position(uint32_t ms, uint32_t ago) { s.pos_ms = ms; s.pos_at = lv_tick_get() - ago; s.pos_known = true; }

void ui_taping_track(const td_track_meta_t *m)
{
    if (!m || strcmp(m->title, s.t_title) || strcmp(m->artist, s.t_who)) s.pos_known = false;     /* another song: until the phone says where it is */
    snprintf(s.t_title, sizeof s.t_title, "%s", m ? m->title : "");
    snprintf(s.t_who, sizeof s.t_who, "%s", m ? m->artist : "");
    s.duration_ms = m ? m->duration_ms : 0;
    fill();
}

void ui_taping_art(const artwork_t *a)
{
    s.w = s.h = 0;
    if (s.over) { lv_image_set_src(s.art, NULL); lv_image_cache_drop(&s.dsc); }       /* before what it shows is freed */
    lv_free(s.big);
    s.big = NULL;
    if (s.over && a && a->px && a->w && a->h && a->w <= ART_L && a->h <= ART_L && (s.big = lv_malloc((size_t)a->w * a->h * sizeof *s.big))) {
        memcpy(s.big, a->px, (size_t)a->w * a->h * sizeof *s.big);
        s.bw = a->w; s.bh = a->h;
    }
    if (a && a->sw && a->sh && a->sw <= ART_S && a->sh <= ART_S) {
        memcpy(s.px, a->small, (size_t)a->sw * a->sh * sizeof *s.px);
        s.w = a->sw; s.h = a->sh;
    }
    fill();
}

void ui_taping_phone(const char *name)
{
    snprintf(s.phone, sizeof s.phone, "%s", name ? name : "");
    if (s.phone[0]) s.fresh = false;
    fill();
}

void ui_taping_pairing(bool on) { s.pairing = on; }
