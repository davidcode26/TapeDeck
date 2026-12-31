#include "audio/mic.h"
#include "app/psram.h"
#include "ui/ui.h"
#include "ui/ui_devices.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_state.h"
#include "bt/bt_known.h"
#ifdef TD_ON_A_MAC                       /* the Mac app, see mac/devices.c */
#include "mac.h"
#ifdef TD_ANY_WIDTH                      /* the iPhone app: iOS's list, and no settings for a microphone */
#define FIND "OTHER SPEAKERS"
#define MORE_INPUTS 0
#else
#define FIND "BLUETOOTH SETTINGS"
#define MORE_INPUTS 1
#endif
static const char *mac_icon(bool in, int i) { const mac_link_t l = mac_link(in, i); return l == MAC_BLUETOOTH ? LV_SYMBOL_BLUETOOTH : l == MAC_USB ? LV_SYMBOL_USB : NULL; }
#define BOARD_ICON(p) mac_icon(false, (p)->rssi)
#else
#define FIND "FIND ANOTHER"
#define BOARD_ICON(p) NULL
#endif
#include <stdio.h>
#include <string.h>

#define C_NOTE     lv_color_hex(0xF7F1E1)      /* a paper note, as in the history */
#define C_NOTE_INK lv_color_hex(0x2B2A33)

#ifndef TD_FEW_SETTINGS                     /* the list of phones and speakers: see the header */
static struct {
    lv_obj_t *over, *none;
    lv_obj_t *icon[UL_ROWS], *name[UL_ROWS], *what[UL_ROWS], *forget_l[UL_ROWS];
    up_list_t list;
    known_t   d[KNOWN_MAX];
    int       n;
    uint8_t   sure[6];                       /* forget this one? asked once */
    bool      asked;
} s IN_PSRAM;

static void fill(int r, uint32_t i)
{
    const known_t *k = &s.d[i];
    ui_label(s.icon[r], k->kind == KNOWN_PHONE ? LV_SYMBOL_CALL : LV_SYMBOL_VOLUME_MAX);
    ui_label(s.name[r], k->name[0] ? k->name : k->kind == KNOWN_PHONE ? "A phone" : "A speaker");
    ui_label(s.what[r], k->kind == KNOWN_PHONE ? "May be recorded" : "To play to");
    ui_label(s.forget_l[r], s.asked && !memcmp(s.sure, k->bda, 6) ? "SURE?" : "FORGET");
}

void ui_devices_refresh(void)
{
    if (!s.over) return;
    s.n = known_list(s.d);
    lv_obj_set_hidden(s.none, s.n > 0);
    up_list_set(&s.list, (uint32_t)s.n);
}

static void on_back(lv_event_t *e) { (void)e; lv_obj_delete_async(s.over); s.over = NULL; }

static void on_forget(lv_event_t *e)
{
    const uint32_t i = s.list.at[(int)(intptr_t)lv_event_get_user_data(e)];
    if (i >= (uint32_t)s.n) return;
    if (s.asked && !memcmp(s.sure, s.d[i].bda, 6)) { s.asked = false; td_post(TD_EVT_UI_FORGET, s.sure, sizeof s.sure); return; }
    s.asked = true;
    memcpy(s.sure, s.d[i].bda, 6);
    up_list_set(&s.list, (uint32_t)s.n);
}

void ui_devices_open(lv_obj_t *screen)
{
    if (s.over) return;
    memset(&s, 0, sizeof s);
    s.over = up_box(screen, 0, 0, UI_UP_W, UI_UP_H, C_FACE, 0);
    lv_obj_set_clickable(s.over, true);                                 /* nothing gets through to what's behind */
    up_box(s.over, 0, 0, UI_UP_W, 48, C_BAR, 0);
    up_button(s.over, 8, 8, 98, 32, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    up_text(s.over, 124, 12, 0, &lv_font_montserrat_20, C_TEXT, "PHONES AND SPEAKERS");
    up_text(s.over, 16, 60, 0, &lv_font_montserrat_14, C_MUTED, "These connect by themselves. One you forget has to pair again.\nTo add a phone, press REC.");
    up_list_init(&s.list, s.over, 8, 108, 464, UI_UP_H - 108, 56, fill);
    s.none = up_text(s.over, 24, 120, 432, &lv_font_montserrat_20, C_TEXT, "None yet");      /* the list would hide it */
    for (int r = 0; r < UL_ROWS; r++) {
        lv_obj_t *p = s.list.row[r];
        s.icon[r] = up_text(p, 12, 14, 0, &lv_font_montserrat_20, C_AMBER, "");
        s.name[r] = up_text(p, 50, 4, 310, &lv_font_montserrat_20, C_TEXT, "");
        s.what[r] = up_text(p, 50, 29, 310, &lv_font_montserrat_14, C_MUTED, "");
        up_button(p, 364, 5, 92, 40, "FORGET", &s.forget_l[r], on_forget, (void *)(intptr_t)r);
    }
    ui_devices_refresh();
}

#endif
/* ---- the question about a new phone ---- */
static lv_obj_t *s_ask;
static uint8_t   s_who[6];

static void on_answer(lv_event_t *e)
{
    td_answer_t a = { .yes = lv_event_get_user_data(e) != NULL };
    memcpy(a.bda, s_who, 6);
    td_post(TD_EVT_UI_PHONE, &a, sizeof a);
    ui_devices_ask(NULL);
}

static void answer(lv_obj_t *note, int x, lv_color_t c, const char *t, void *yes)
{
    lv_obj_t *l, *b = up_button(note, x, 134, 178, 46, t, &l, on_answer, yes);
    lv_obj_set_style_bg_color(b, c, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_text_color(l, C_NOTE, 0);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
}

void ui_devices_ask(const td_peer_t *p)
{
    if (s_ask) { lv_obj_delete_async(s_ask); s_ask = NULL; }
    if (!p) return;
    memcpy(s_who, p->bda, 6);
    s_ask = up_box(lv_layer_top(), 0, 0, lv_display_get_horizontal_resolution(NULL), lv_display_get_vertical_resolution(NULL), lv_color_black(), 0);      /* over the upright one, too */
    lv_obj_move_to_index(s_ask, 0);                                     /* under the dark screen */
    lv_obj_set_style_bg_opa(s_ask, LV_OPA_60, 0);
    lv_obj_set_clickable(s_ask, true);
    lv_obj_t *note = up_box(s_ask, 0, 0, 420, 200, C_NOTE, 4);
    lv_obj_center(note);
    char b[96];
    snprintf(b, sizeof b, "Record from %.64s?", p->name[0] ? p->name : "this phone");
    lv_obj_set_style_text_align(up_text(note, 20, 26, 380, &lv_font_montserrat_20, C_NOTE_INK, b), LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *t = up_text(note, 20, 66, 380, &lv_font_montserrat_14, lv_color_hex(0x5E5747),
                          "If you allow it, it can connect by itself from now on,\nand its music starts the tape.");
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(t, LV_SIZE_CONTENT);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    answer(note, 24, lv_color_hex(0xB3231D), "NO", NULL);
    answer(note, 218, C_NOTE_INK, "ALLOW", (void *)1);
}

#ifndef TD_FEW_SETTINGS
/* ---- what drops from the deck's top bar ---- */
#define PICKS (KNOWN_EACH + 2)
#define ROW   50
static struct { lv_obj_t *over, *aut, *aut_l, *fader; bool source; td_peer_t p[PICKS]; } s_pick IN_PSRAM;

static void pick_away(void)
{
    if (s_pick.over) lv_obj_delete_async(s_pick.over);
    s_pick.over = NULL;
    s_pick.source = false;
    s_pick.fader = NULL;
}
static void on_beside(lv_event_t *e) { (void)e; pick_away(); }

#define DROP_Y (60 + 44 + 4)                 /* below their buttons, see ui.c */
#define RIGHT_X (UI_UP_W - 8 - 304)
/* the deck darkened, and a card on it with room for that many rows and one below; the rows go into what this returns */
static lv_obj_t *drop(lv_obj_t *screen, int x, int rows, lv_obj_t **card)
{
    s_pick.over = up_box(screen, 0, 0, UI_UP_W, UI_UP_H, C_FACE, 0);
    lv_obj_set_style_bg_opa(s_pick.over, LV_OPA_50, 0);
    lv_obj_set_clickable(s_pick.over, true);
    lv_obj_add_event_cb(s_pick.over, on_beside, LV_EVENT_CLICKED, NULL);
    if (rows > 6) rows = 6;                                             /* more: it scrolls */
    *card = up_box(s_pick.over, x, DROP_Y, 304, rows * ROW + 62, C_BAR, 8);
    lv_obj_set_clickable(*card, true);
    lv_obj_set_style_border_width(*card, 1, 0);
    lv_obj_set_style_border_color(*card, C_AMBER3, 0);
    lv_obj_t *list = up_box(*card, 0, 6, 302, rows * ROW, C_BAR, 0);
    lv_obj_set_scrollable(list, true);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    return list;
}

/* icon: how it is connected; NULL: it is part of the deck */
static void drop_row(lv_obj_t *list, int i, const char *icon, const char *name, bool lit, lv_event_cb_t cb)
{
    lv_obj_t *l, *b = up_button(list, 8, i * ROW, 286, 44, "", &l, cb, (void *)(intptr_t)i);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 36, 0);
    lv_obj_set_size(l, 240, 17);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    ui_label(l, name);
    up_lit(b, l, lit);
    if (icon) lv_obj_align(up_text(b, 0, 0, 0, &lv_font_montserrat_14, lit ? C_FACE : C_AMBER, icon), LV_ALIGN_LEFT_MID, 12, 0);
}

static void on_find(lv_event_t *e)   { (void)e; pick_away(); td_post(TD_EVT_UI_FIND_SPEAKER, NULL, 0); }
static void on_pick(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    pick_away();
    td_post(TD_EVT_UI_CONNECT_SPEAKER, &s_pick.p[i], sizeof s_pick.p[i]);
}

void ui_devices_pick(lv_obj_t *screen, const td_peer_t *p, int n, const char *now)
{
    pick_away();
    if (!screen) return;
    if (n > PICKS) n = PICKS;
    memcpy(s_pick.p, p, (size_t)n * sizeof *p);
    lv_obj_t *card, *list = drop(screen, RIGHT_X, n, &card);
    for (int i = 0; i < n; i++) {
        const bool board = !memcmp(p[i].bda, (uint8_t[6]){ 0 }, 6), usb = !memcmp(p[i].bda, (uint8_t[6]){ 0, 0, 0, 0, 0, 1 }, 6);
        drop_row(list, i, board ? BOARD_ICON(&p[i]) : usb ? LV_SYMBOL_USB : LV_SYMBOL_BLUETOOTH, p[i].name, now && !strcmp(p[i].name, now), on_pick);
    }
    up_button(card, 8, (n > 6 ? 6 : n) * ROW + 10, 286, 44, FIND, NULL, on_find, NULL);
}

static void set(td_setting_t which, int32_t v)
{
    const td_setting_change_t c = { which, v };
    td_post(TD_EVT_UI_SETTING, &c, sizeof c);
}
#ifdef TD_ON_A_MAC
static void on_input(lv_event_t *e) { mac_input_pick((int)(intptr_t)lv_event_get_user_data(e)); set(TD_SET_REC_SOURCE, REC_SRC_MIC); }
static void on_bluetooth(lv_event_t *e) { (void)e; pick_away(); mac_bluetooth_settings(); }
#else
/* a microphone leaves the list open: how it is recorded comes up under it */
static void on_source(lv_event_t *e)
{
    const int v = (int)(intptr_t)lv_event_get_user_data(e);
    if (v == REC_SRC_PHONE) pick_away();
    set(TD_SET_REC_SOURCE, v);
}
#endif
static void on_type(lv_event_t *e)   { set(TD_SET_MIC_WAV, (int)(intptr_t)lv_event_get_user_data(e)); }
static void on_kbps(lv_event_t *e)   { set(TD_SET_OPUS_KBPS, (int)(intptr_t)lv_event_get_user_data(e)); }
static void on_khz(lv_event_t *e)    { set(TD_SET_USB_KHZ, (int)(intptr_t)lv_event_get_user_data(e)); }
static void on_voice(lv_event_t *e)  { (void)e; set(TD_SET_MIC_VOICE, !app_mic_voice()); }

typedef struct { const char *name; int v; } choice_t;

/* n buttons side by side, the one that is set lit */
static void choices(lv_obj_t *card, int y, const choice_t *c, int n, int now, lv_event_cb_t cb)
{
    const int step = 292 / n;
    for (int i = 0; i < n; i++) {
        lv_obj_t *l, *b = up_button(card, 8 + i * step, y, step - 6, 44, c[i].name, &l, cb, (void *)(intptr_t)c[i].v);
        up_lit(b, l, now == c[i].v);
    }
}

/* Everything about a recording is chosen here; below it what that leaves on the card. */
void ui_devices_source(lv_obj_t *screen)
{
    static const choice_t kbps[] = { { "96", 96 }, { "128", 128 }, { "160", 160 }, { "192", 192 }, { "256", 256 } };
    static const choice_t khz[] = { { "48 kHz", 48 }, { "96 kHz", 96 }, { "192 kHz", 192 } };
    static const choice_t to[] = { { "OPUS", MIC_TO_OPUS }, { "FLAC", MIC_TO_FLAC }, { "WAV", MIC_TO_WAV } };
    const deck_settings_t *c = app_settings();
    lv_obj_t *card, *l, *b, *list;
    pick_away();
    if (ui_radio_plays()) {                                  /* recorded as it comes */
        char name[48] = "Record radio";
        ui_radio_rate(name + strlen(name), sizeof name - strlen(name));
        list = drop(screen, 8, 1, &card);
        s_pick.source = true;
        drop_row(list, 0, LV_SYMBOL_WIFI, name, true, on_beside);
        lv_obj_set_height(card, ROW + 10);
        return;
    }
#ifdef TD_ON_A_MAC                                           /* its microphones, for the board's and those on USB and Bluetooth */
    const char *input[MAC_INPUTS];
    int in_use;
    const int inputs = mac_inputs(input, &in_use), rows = inputs + MORE_INPUTS, n = rows > 6 ? 6 : rows;
    list = drop(screen, 8, rows, &card);
    s_pick.source = true;
    for (int i = 0; i < inputs; i++) drop_row(list, i, mac_icon(true, i), input[i], c->rec_source == REC_SRC_MIC && i == in_use, on_input);
    if (MORE_INPUTS) drop_row(list, inputs, LV_SYMBOL_BLUETOOTH, "Bluetooth settings", false, on_bluetooth);      /* no phone can play to it */
#else
    const struct { const char *icon, *name; } src[] = {
        [REC_SRC_PHONE] = { LV_SYMBOL_BLUETOOTH, "Wait for Bluetooth" }, [REC_SRC_MIC] = { NULL, "Microphones" },
        [REC_SRC_USB] = { LV_SYMBOL_USB, "USB microphone" }, [REC_SRC_BT] = { LV_SYMBOL_BLUETOOTH, ui_headset() },
    };
    const int n = ui_headset()[0] ? 4 : 3;                   /* the headset is the last */
    list = drop(screen, 8, n, &card);
    s_pick.source = true;
    for (int i = 0; i < n; i++) drop_row(list, i, src[i].icon, src[i].name, c->rec_source == i, on_source);
#endif
    const bool phone = c->rec_source == REC_SRC_PHONE;
    int y = n * ROW + 10;
    if (phone && !ui_phone_to_opus()) { lv_obj_set_height(card, y); return; }        /* its AAC is kept as it comes */
    if (!phone) {
        b = up_button(card, 8, y, 286, 44, "VOICE MODE", &l, on_voice, NULL);
        up_lit(b, l, app_mic_voice());
        choices(card, y + ROW, to, 3, c->mic_to, on_type);
        y += 2 * ROW;
    }
    /* voice mode has a rate of its own */
    if (app_mic_raw()) { choices(card, y, khz, 3, c->usb_khz ? c->usb_khz : 48, on_khz); y += ROW; }
    else if (!app_mic_wav() && !app_mic_voice()) { choices(card, y, kbps, 5, c->opus_bitrate_kbps, on_kbps); y += ROW; }
    char left[48];
    ui_tape_left(left, sizeof left);
    lv_obj_set_style_text_align(up_text(card, 8, y + 2, 286, &lv_font_montserrat_14, C_AMBER3, left), LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_height(card, y + 28);
}

static void on_auto(lv_event_t *e)   { (void)e; set(TD_SET_MIC_AUTO, !app_settings()->mic_auto); }
static void on_level(lv_event_t *e)
{
    (void)e;
    const int v = lv_slider_get_value(s_pick.fader);
    if (v != app_settings()->mic_level || app_settings()->mic_auto) set(TD_SET_MIC_LEVEL, v);
}

void ui_devices_levels(lv_obj_t *screen)
{
    lv_obj_t *card;
    pick_away();
    drop(screen, RIGHT_X / 2, 0, &card);
    lv_obj_set_style_bg_opa(s_pick.over, LV_OPA_TRANSP, 0);              /* the meter is what one looks at */
    s_pick.aut = up_button(card, 8, 8, 84, 44, "AUTO", &s_pick.aut_l, on_auto, NULL);
    s_pick.fader = up_fader(card, 112, 27, 170, 0, MIC_LEVELS - 1, on_level, NULL);
    ui_devices_drop_refresh();
}

void ui_devices_drop_refresh(void)
{
    if (!s_pick.over) return;
    if (s_pick.source) { ui_devices_source(lv_obj_get_parent(s_pick.over)); return; }
    if (!s_pick.fader) return;
    up_lit(s_pick.aut, s_pick.aut_l, app_settings()->mic_auto);
    if (!lv_obj_has_state(s_pick.fader, LV_STATE_PRESSED)) lv_slider_set_value(s_pick.fader, app_settings()->mic_level, LV_ANIM_OFF);
}

#endif
