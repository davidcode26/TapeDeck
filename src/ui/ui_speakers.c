#include "ui/ui_speakers.h"
#include "app/psram.h"
#include "ui/ui.h"
#include "ui/ui_dial.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_state.h"
#include <stdio.h>
#include <string.h>

#define MOST 12
static struct {
    lv_obj_t   *over, *list, *state;
    ui_dial_t   dial;
    td_peer_t   p[MOST];
    lv_obj_t   *btn[MOST], *mark[MOST];
    uint8_t     missed[MOST];                /* scans in a row it wasn't in */
    int         n;
    bool        scanning, sweeping, tuned;   /* tuned: the needle is at the one just picked */
    bool        picked;
    uint32_t    asked_at, scan_at, done_at;
    const char *cant;                        /* why none can be looked for; NULL: they can */
    const char *say;                         /* while no speaker is there */
    char        name[64];
    bool        connected;
} s IN_PSRAM;

static void show(bool on) { lv_obj_set_hidden(s.over, !on); if (on) lv_obj_move_foreground(s.over); }
bool ui_speakers_shown(void) { return s.over && !lv_obj_is_hidden(s.over); }
static void on_back(lv_event_t *e) { (void)e; show(false); }
void ui_speakers_on(lv_obj_t *screen) { if (s.over && screen && lv_obj_get_parent(s.over) != screen) { const bool on = ui_speakers_shown(); lv_obj_set_parent(s.over, screen); show(on); } }

/* the deck's own speaker and a USB one: no Bluetooth, no station */
static bool wired(const td_peer_t *p)
{
    static const uint8_t none[5];
    return !memcmp(p->bda, none, sizeof none);
}
static uint16_t station(const td_peer_t *p) { return wired(p) ? 0 : ui_dial_station(p->bda, sizeof p->bda); }

static void on_speaker(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= s.n) return;
    ui_dial_park(&s.dial, station(&s.p[i]));
    s.sweeping = false;
    s.tuned = s.picked = true;
    td_post(TD_EVT_UI_CONNECT_SPEAKER, &s.p[i], sizeof s.p[i]);
}

static void state_text(void)
{
    char t[120], more[160];
    const uint8_t out = app_settings()->output;
    const char *icon = out == OUT_USB ? LV_SYMBOL_USB : out == OUT_BOARD ? LV_SYMBOL_VOLUME_MAX : s.connected ? LV_SYMBOL_BLUETOOTH : LV_SYMBOL_REFRESH;
    if (s.cant) snprintf(t, sizeof t, "%s", s.cant);
    else if (s.name[0]) snprintf(t, sizeof t, "%s %s%s", icon, s.name, s.connected ? "" : out == OUT_USB ? "  unplugged" : "  tuning in…");
    else snprintf(t, sizeof t, "%s", s.say ? s.say : "No speaker yet");
    const bool busy = s.connected && out == OUT_BT && app_state_get() == DECK_PLAYING;
    snprintf(more, sizeof more, "%s%s", t, busy ? "\nPause the tape to look for others" : "");
    ui_label(s.state, more);
}

/* It scans for as long as the dial is there to be seen */
static void on_timer(lv_timer_t *t)
{
    (void)t;
    const bool open = ui_speakers_shown() && lv_screen_active() == lv_obj_get_parent(s.over) && !ui_is_dark();
    if (s.scanning && lv_tick_elaps(s.scan_at) > 15000) ui_speakers_scanned();                    /* nobody said so */
    if (open != s.scanning && lv_tick_elaps(s.asked_at) > 1000 && (!open || lv_tick_elaps(s.done_at) > 1000)) {
        s.asked_at = lv_tick_get();
        td_post(TD_EVT_UI_SCAN, &open, sizeof open);
    }
    const bool sweep = !s.tuned && (s.scanning || (open && s.sweeping && lv_tick_elaps(s.done_at) < 1500));
    if (sweep != s.sweeping) {
        s.sweeping = sweep;
        if (sweep) ui_dial_sweep(&s.dial, true);
        else if (!s.tuned) {
            int at = -1;
            for (int i = 0; i < s.n; i++) if (s.name[0] && !strcmp(s.p[i].name, s.name)) at = i;
            ui_dial_park(&s.dial, at >= 0 ? station(&s.p[at]) : 0);
        }
    }
    if (open) state_text();
}

void ui_speakers_show(void)
{
    if (!s.over) return;
    state_text();
    show(true);
}

void ui_speakers_scan(void)
{
    s.scanning = true;
    s.tuned = false;
    s.scan_at = lv_tick_get();
    s.cant = NULL;
    if (!s.n) s.say = "Scanning the dial…";
}

static void clear(void)
{
    for (int i = 0; i < s.n; i++) { lv_obj_delete(s.btn[i]); if (s.mark[i]) lv_obj_delete(s.mark[i]); }
    s.n = 0;
}

void ui_speakers_wipe(bool scanning)
{
    if (!s.over) return;
    clear();
    if (scanning) ui_speakers_scan();
    state_text();
}

/* 0..4 bars from RSSI (dBm; 0 = unknown, e.g. a remembered speaker) */
static int bars(int8_t rssi)
{
    if (rssi == 0 || rssi == -127) return 2;
    return rssi > -55 ? 4 : rssi > -67 ? 3 : rssi > -78 ? 2 : 1;
}

void ui_speakers_add(const td_peer_t *p)
{
    if (!s.over) return;
    char name[110], dev[72];
    for (int i = 0; i < s.n; i++) if (!memcmp(s.p[i].bda, p->bda, 6)) {
        s.missed[i] = 0;
        if (s.p[i].name[0] || !p->name[0]) return;
        snprintf(s.p[i].name, sizeof s.p[i].name, "%s", p->name);          /* the name came later */
        snprintf(name, sizeof name, "%u  %s", station(p), p->name);
        ui_label(lv_obj_get_child(s.btn[i], 0), name);
        return;
    }
    if (s.n >= MOST) return;
    const int i = s.n++;
    s.p[i] = *p;
    s.missed[i] = 0;
    const uint16_t st = station(p);
    if (p->name[0]) snprintf(dev, sizeof dev, "%s", p->name);
    else snprintf(dev, sizeof dev, "%02X:%02X:%02X:%02X:%02X:%02X", p->bda[0], p->bda[1], p->bda[2], p->bda[3], p->bda[4], p->bda[5]);
    if (st) snprintf(name, sizeof name, "%u  %s", st, dev);
    else snprintf(name, sizeof name, "%s", dev);
    s.mark[i] = !st ? NULL : ui_dial_mark(&s.dial, st, on_speaker, (void *)(intptr_t)i);          /* a tap on that does it, too */

    lv_obj_t *l, *b = s.btn[i] = up_button(s.list, 0, i * 54, 464, 48, "", &l, on_speaker, (void *)(intptr_t)i);
    lv_obj_set_style_border_color(b, C_LINE, 0);
    ui_label(l, name);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
    lv_obj_set_size(l, 390, lv_font_get_line_height(&lv_font_montserrat_20));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 14, 0);
    const int n = bars(p->rssi);
    for (int k = 0; k < 4; k++) lv_obj_align(up_box(b, 0, 0, 5, 6 + k * 5, k < n ? C_AMBER : C_LINE, 0), LV_ALIGN_BOTTOM_RIGHT, -14 - (3 - k) * 8, -13);
}

static bool stays(int i) { return wired(&s.p[i]) || (s.name[0] && !strcmp(s.p[i].name, s.name)) || s.missed[i] < 3; }

void ui_speakers_scanned(void)
{
    if (!s.over || !s.scanning) return;
    s.scanning = false;
    s.done_at = lv_tick_get();
    if (lv_tick_elaps(s.scan_at) > 8000) {                  /* a whole one: who wasn't in this one and the ones before has gone */
        const int n = s.n;
        uint32_t keep = 0;
        for (int i = 0; i < n; i++) { s.missed[i]++; if (stays(i)) keep |= 1u << i; }
        if (keep != (1u << n) - 1) {
            clear();
            for (int i = 0; i < n; i++) {
                if (!(keep & 1u << i)) continue;
                const td_peer_t p = s.p[i];
                const uint8_t missed = s.missed[i];
                ui_speakers_add(&p);
                s.missed[s.n - 1] = missed;
            }
        }
    }
    s.say = s.n ? "Tap a station to tune in" : "Nothing on the dial: is the speaker in pairing mode?";
    state_text();
}

void ui_speakers_trouble(const char *why) { s.cant = why; if (s.over) state_text(); }

void ui_speakers_set(const char *name, bool connected)
{
    const bool was = s.connected;
    snprintf(s.name, sizeof s.name, "%s", name ? name : "");
    s.connected = connected && name;
    if (!s.over) return;
    if (s.connected && (!was || s.picked)) show(false);     /* tuned in: back to the deck */
    if (s.connected || !name) s.picked = s.tuned = false;
    state_text();
    for (int i = 0; i < s.n; i++) lv_obj_set_style_border_color(s.btn[i], name && !strcmp(s.p[i].name, name) ? C_AMBER : C_LINE, 0);
}

void ui_speakers_create(lv_obj_t *deck)
{
    s.over = up_box(deck, 0, 0, UI_UP_W, UI_UP_H, C_FACE, 0);
    lv_obj_set_clickable(s.over, true);                     /* nothing gets through to the deck */
    up_box(s.over, 0, 0, UI_UP_W, 48, C_BAR, 0);
    up_button(s.over, 8, 8, 98, 32, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    up_text(s.over, 124, 12, 0, &lv_font_montserrat_20, C_TEXT, "FIND A SPEAKER");
    s.state = up_text(s.over, 16, 60, 448, &lv_font_montserrat_14, C_AMBER, "");
    lv_label_set_long_mode(s.state, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(s.state, 36);
    lv_obj_set_style_text_line_space(s.state, 2, 0);
    ui_dial_build(&s.dial, s.over, 8, 104, 464, "Bluetooth");
    s.list = up_box(s.over, 8, 196, 464, UI_UP_H - 196, C_FACE, 0);
    lv_obj_set_scrollable(s.list, true);
    lv_obj_set_scroll_dir(s.list, LV_DIR_VER);
    lv_obj_set_clickable(s.list, true);
    show(false);
    state_text();
    lv_timer_create(on_timer, 150, NULL);
}
