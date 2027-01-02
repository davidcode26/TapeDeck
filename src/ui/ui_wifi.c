#include "ui/ui_wifi.h"
#include "app/psram.h"
#include "ui/ui_dial.h"
#include "ui/ui_name.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "ui/ui.h"
#include "app/app_events.h"
#include "app/clock.h"
#include "net/net_wifi.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <string.h>

#define MARKS 12                             /* the saved ones in range, then the strongest: more would be a mess */
typedef struct { char ssid[NET_SSID]; uint8_t chan; uint16_t at; lv_obj_t *o; } mark_t;

static struct {
    lv_obj_t   *over, *sw[3], *sw_l[3], *head, *sub;
    ui_dial_t   dial;
    mark_t      mark[MARKS];
    int         needle;                      /* the station it is at; -1: sweeping */
    lv_obj_t   *icon[UL_ROWS], *name[UL_ROWS], *what[UL_ROWS], *forget[UL_ROWS], *forget_l[UL_ROWS];
    up_list_t   list;
    lv_timer_t *timer;
    net_hold_t *hold;
    char        asked[NET_SSID];             /* the one the user picked */
    bool        until_online;                /* any other will do as well */
    bool        done;                        /* and it worked: the page may close */
    uint32_t    done_at;
    char        sure[NET_SSID];              /* forget this one? asked once */
} w IN_PSRAM;
static net_info_t *s_i;                      /* what is shown; there while the page is */

static void ask(int what, const char *ssid)
{
    td_wifi_req_t r = { .what = what };
    if (ssid) snprintf(r.ssid, sizeof r.ssid, "%s", ssid);
    td_post(TD_EVT_UI_WIFI, &r, sizeof r);
}

static const char *trouble(net_trouble_t t)
{
    switch (t) {
    case NET_WRONG_PASSWORD: return "wrong password, or too far away";
    case NET_NOT_FOUND:      return "not found";
    case NET_NO_ADDRESS:     return "it didn't answer";
    case NET_UNSAFE:         return "its security is too old";
    default:                 return "it didn't work";
    }
}

/* ---- the dial ---- */
static mark_t *mark_of(const char *ssid)
{
    for (int i = 0; i < MARKS; i++) if (w.mark[i].o && !strcmp(w.mark[i].ssid, ssid)) return &w.mark[i];
    return NULL;
}

static void pick(const char *ssid);
static void on_mark(lv_event_t *e) { pick(w.mark[(int)(intptr_t)lv_event_get_user_data(e)].ssid); }

static uint16_t mhz(uint8_t chan) { return chan == 14 ? 2484 : 2407 + 5 * chan; }

/* where its channel is, or as near to it as there is room: most share theirs with others */
static uint16_t free_station(uint8_t chan)
{
    for (int k = 0; k < 2 * (DIAL_HI - DIAL_LO); k++) {
        const int at = mhz(chan) + (k & 1 ? (k + 1) / 2 : -k / 2);
        bool ok = at >= DIAL_LO + 1 && at < DIAL_HI;
        for (int i = 0; i < MARKS && ok; i++) ok = !w.mark[i].o || LV_ABS(at - w.mark[i].at) >= 2;
        if (ok) return (uint16_t)at;
    }
    return mhz(chan);
}

/* those that are gone go, the others stay where they are, and new ones come on one after the other */
static void tune(void)
{
    for (int i = 0; i < MARKS; i++) {
        mark_t *m = &w.mark[i];
        bool there = false;
        for (int k = 0; m->o && k < s_i->n && !there; k++) there = s_i->net[k].near && s_i->net[k].chan == m->chan && !strcmp(s_i->net[k].ssid, m->ssid);
        if (m->o && !there) { lv_obj_delete_async(m->o); m->o = NULL; }
    }
    for (int k = 0, i = 0, came = 0; k < s_i->n; k++) {
        const net_t *t = &s_i->net[k];
        if (!t->near || mark_of(t->ssid)) continue;
        while (i < MARKS && w.mark[i].o) i++;
        if (i == MARKS) break;
        mark_t *m = &w.mark[i];
        m->at = free_station(t->chan);
        m->chan = t->chan;
        memcpy(m->ssid, t->ssid, sizeof m->ssid);
        m->o = ui_dial_mark(&w.dial, m->at, on_mark, (void *)(intptr_t)i);
        lv_obj_fade_in(m->o, 200, (uint32_t)came++ * 90);
    }
    /* it sweeps for as long as it scans: always, but for the one being joined */
    int to = -1;
    if (s_i->state == NET_JOINING || w.done) { const mark_t *m = mark_of(s_i->ssid); to = m ? m->at : 0; }
    if (s_i->mode == NET_PROHIBIT || s_i->wired) to = 0;
    if (to == w.needle) return;
    w.needle = to;
    if (to < 0) ui_dial_sweep(&w.dial, true); else ui_dial_park(&w.dial, (uint16_t)to);
}

/* ---- the list ---- */
/* a network can be called anything, line breaks included */
const char *ui_wifi_plain(char out[NET_SSID], const char *ssid)
{
    int i = 0;
    for (; ssid[i] && i < NET_SSID - 1; i++) out[i] = (unsigned char)ssid[i] < ' ' ? ' ' : ssid[i];
    out[i] = 0;
    return out;
}

static void fill(int r, uint32_t i)
{
    char s[64];
    lv_obj_set_width(w.name[r], i < (uint32_t)s_i->n && s_i->net[i].saved ? 306 : 402);
    if (i >= (uint32_t)s_i->n) {
        ui_label(w.icon[r], LV_SYMBOL_PLUS);
        lv_obj_set_style_opa(w.icon[r], LV_OPA_COVER, 0);
        ui_label(w.name[r], "Another network");
        ui_label(w.what[r], "One that hides its name");
        lv_obj_set_style_text_color(w.name[r], C_TEXT, 0);
        lv_obj_set_hidden(w.forget[r], true);
        return;
    }
    const net_t *t = &s_i->net[i];
    const bool here = s_i->state == NET_ONLINE && !strcmp(t->ssid, s_i->ssid), trying = s_i->state == NET_JOINING && !strcmp(t->ssid, s_i->ssid);
    ui_label(w.icon[r], LV_SYMBOL_WIFI);
    lv_obj_set_style_opa(w.icon[r], !t->near ? LV_OPA_20 : t->rssi > -60 ? LV_OPA_COVER : t->rssi > -72 ? LV_OPA_70 : LV_OPA_40, 0);
    char name[NET_SSID];
    ui_label(w.name[r], ui_wifi_plain(name, t->ssid));
    lv_obj_set_style_text_color(w.name[r], here ? C_AMBER : t->lock == NET_CANT || !t->near ? C_MUTED : C_TEXT, 0);
    const char *what = here ? "Connected" : trying ? "Joining..." : t->saved ? t->near ? "Saved" : "Saved, not here"
                      : t->lock == NET_CANT ? "Can't be used" : t->lock == NET_OPEN ? "Open: not private" : "Password";
    if (t->near) snprintf(s, sizeof s, "%u  \xE2\x80\xA2  %s", mhz(t->chan), what);
    ui_label(w.what[r], t->near ? s : what);
    lv_obj_set_hidden(w.forget[r], !t->saved);
    ui_label(w.forget_l[r], strcmp(w.sure, t->ssid) ? "FORGET" : "SURE?");
}

static void refresh(void)
{
    static char b[160];
    char name[NET_SSID];
    net_info(s_i);
    if (s_i->state == NET_JOINING && s_i->asked) { memcpy(w.asked, s_i->ssid, sizeof w.asked); w.done = false; }
    else if (s_i->state == NET_ONLINE && !w.done && (w.until_online || (w.asked[0] && !strcmp(w.asked, s_i->ssid)))) { w.done = true; w.done_at = lv_tick_get(); w.asked[0] = 0; }
    else if (s_i->state != NET_ONLINE) w.done = false;
    tune();
    for (int i = 0; i < 3; i++) if (w.sw[i]) up_lit(w.sw[i], w.sw_l[i], s_i->mode == (net_mode_t)i);
    const bool on = s_i->mode != NET_PROHIBIT, always = s_i->mode == NET_ALWAYS;
    switch (s_i->state) {
    case NET_OFF:     ui_label(w.head, "Wi-Fi is prohibited"); break;
    case NET_JOINING: snprintf(b, sizeof b, "Joining %s...", ui_wifi_plain(name, s_i->ssid)); ui_label(w.head, b); break;
    case NET_ONLINE:  snprintf(b, sizeof b, "Connected to %s", ui_wifi_plain(name, s_i->ssid)); ui_label(w.head, b); break;
    case NET_LOOKING:
    case NET_IDLE:    ui_label(w.head, s_i->trouble == NET_NO_MEMORY ? "Wi-Fi didn't start" : s_i->n ? "Pick a network" : "Looking for networks..."); break;
    }
    if (s_i->wired) ui_label(w.head, s_i->state == NET_ONLINE ? "Connected by cable" : "The network cable is in");
    const bool bad = !s_i->wired && on && s_i->trouble && s_i->trouble != NET_NO_MEMORY;
    if (bad) snprintf(b, sizeof b, "%s: %s", ui_wifi_plain(name, s_i->trouble_with), trouble(s_i->trouble));
    else if (s_i->wired) {
        const char *then = on ? "Wi-Fi is off while the cable is in, and comes back without it." : "Wi-Fi is prohibited, also for when the cable is out.";
        if (s_i->state == NET_ONLINE) snprintf(b, sizeof b, "Address %s. %s", s_i->ip, then);
        else snprintf(b, sizeof b, "It has no address there yet. %s", then);
    }
    else if (!on) snprintf(b, sizeof b, "It never comes on, also not when another Tape Deck asks for it.");
    else if (s_i->trouble) snprintf(b, sizeof b, "There may not be enough memory just now. Stop the tape, then open this page again.");
    else if (!clock_zone_known()) snprintf(b, sizeof b, "Pick your time zone in the settings. From then on the internet keeps the clock right.");
    else if (s_i->own) snprintf(b, sizeof b, "Address %s. This one makes the network itself.", s_i->ip);
    else if (always && s_i->state == NET_ONLINE) snprintf(b, sizeof b, "Address %s. It stays connected.", s_i->ip);
    else if (always) snprintf(b, sizeof b, "It stays on. Where it can join no saved network, it makes one itself.");
    else if (s_i->state == NET_ONLINE) snprintf(b, sizeof b, "Address %s. It disconnects when you leave this page and nothing else needs it.", s_i->ip);
    else snprintf(b, sizeof b, "It connects only when something needs it, to the strongest saved network.");
    ui_label(w.sub, b);
    lv_obj_set_style_text_color(w.sub, bad ? C_RED : C_MUTED, 0);
    lv_obj_set_hidden(w.dial.box, !on || s_i->wired);
    lv_obj_set_hidden(w.list.box, !on || s_i->wired);
    up_list_set(&w.list, (uint32_t)s_i->n + 1);
}

void ui_wifi_changed(void) { if (w.over) refresh(); }

void ui_wifi_close(void)
{
    if (!w.over) return;
    net_release(w.hold);
    w.hold = NULL;
    lv_timer_delete(w.timer);
    lv_obj_delete_async(w.over);
    w.over = NULL;
    heap_caps_free(s_i);
    s_i = NULL;
}

static void on_back(lv_event_t *e) { (void)e; ui_wifi_close(); }

/* Left open with the screen dark, it lets go: the deck may want to sleep. No callback: TD_EVT_WIFI brings the details. */
static void on_timer(lv_timer_t *t)
{
    (void)t;
    /* what it was opened for is done: a moment to see that, and back to where it was opened from */
    if (w.done && lv_tick_elaps(w.done_at) > 1000 && !ui_name_open()) { ui_wifi_close(); return; }
    const bool want = !ui_is_dark() && lv_screen_active() == lv_obj_get_parent(w.over);
    if (want && !w.hold) w.hold = net_acquire_list(NULL, NULL);
    if (!want && w.hold) { net_release(w.hold); w.hold = NULL; }
}

__attribute__((unused)) static void on_switch(lv_event_t *e) { ask((int)(intptr_t)lv_event_get_user_data(e), NULL); }

static void on_row(lv_event_t *e)
{
    const uint32_t i = w.list.at[(int)(intptr_t)lv_event_get_user_data(e)];
    if (i > (uint32_t)s_i->n) return;
    if (i == (uint32_t)s_i->n) { ui_name_wifi(NULL); return; }
    pick(s_i->net[i].ssid);
}

static void pick(const char *ssid)
{
    int i = 0;
    while (i < s_i->n && strcmp(s_i->net[i].ssid, ssid)) i++;
    if (i == s_i->n) return;
    if (s_i->state == NET_ONLINE && !strcmp(ssid, s_i->ssid)) { ui_wifi_close(); return; }
    const net_t *t = &s_i->net[i];
    if (t->saved || t->lock == NET_OPEN) ask(TD_WIFI_JOIN, t->ssid);
    else if (t->lock == NET_LOCKED) ui_name_wifi(t->ssid);
}

static void on_forget(lv_event_t *e)
{
    const uint32_t i = w.list.at[(int)(intptr_t)lv_event_get_user_data(e)];
    if (i >= (uint32_t)s_i->n) return;
    const char *ssid = s_i->net[i].ssid;
    if (strcmp(w.sure, ssid)) snprintf(w.sure, sizeof w.sure, "%s", ssid);
    else { ask(TD_WIFI_FORGET, ssid); w.sure[0] = 0; }
    up_list_set(&w.list, (uint32_t)s_i->n + 1);
}

void ui_wifi_open(lv_obj_t *screen, bool until_online)
{
    if (w.over) return;
    s_i = heap_caps_calloc(1, sizeof *s_i, MALLOC_CAP_SPIRAM);
    if (!s_i) return;
    memset(&w, 0, sizeof w);
    w.until_online = until_online;
    w.over = up_box(screen, 0, 0, UI_UP_W, UI_UP_H, C_FACE, 0);
    lv_obj_set_clickable(w.over, true);                                 /* nothing gets through to what's behind */
    up_box(w.over, 0, 0, UI_UP_W, 48, C_BAR, 0);
    up_button(w.over, 8, 8, 98, 32, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    up_text(w.over, 124, 12, 0, &lv_font_montserrat_20, C_TEXT, "WI-FI");
#ifndef TD_HEADLESS                          /* there it is always on, as the page itself comes over it */
    static const struct { const char *name; int16_t x, w; } k[3] = { { "PROHIBIT", 194, 92 }, { "ALLOW", 290, 66 }, { "ALWAYS", 360, 76 } };      /* as net_mode_t, and TD_WIFI_...; right of them: the battery */
    for (int i = 0; i < 3; i++) w.sw[i] = up_button(w.over, k[i].x, 8, k[i].w, 32, k[i].name, &w.sw_l[i], on_switch, (void *)(intptr_t)i);
#endif
    w.head = up_text(w.over, 16, 58, 448, &lv_font_montserrat_20, C_TEXT, "");
    w.sub = up_text(w.over, 16, 86, 448, &lv_font_montserrat_14, C_MUTED, "");
    lv_label_set_long_mode(w.sub, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(w.sub, 2 * lv_font_get_line_height(&lv_font_montserrat_14));
    ui_dial_build(&w.dial, w.over, 8, 126, 464, "Wi-Fi");
    up_list_init(&w.list, w.over, 8, 216, 464, UI_UP_H - 216, 56, fill);
    for (int r = 0; r < UL_ROWS; r++) {
        lv_obj_t *p = w.list.row[r];
        lv_obj_set_clickable(p, true);
        lv_obj_set_style_bg_color(p, lv_color_hex(0x2A2830), LV_STATE_PRESSED);
        lv_obj_add_event_cb(p, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
        w.icon[r] = up_text(p, 12, 14, 0, &lv_font_montserrat_20, C_AMBER, LV_SYMBOL_WIFI);
        w.name[r] = up_text(p, 50, 4, 402, &lv_font_montserrat_20, C_TEXT, "");
        w.what[r] = up_text(p, 50, 29, 306, &lv_font_montserrat_14, C_MUTED, "");
        w.forget[r] = up_button(p, 364, 5, 92, 40, "FORGET", &w.forget_l[r], on_forget, (void *)(intptr_t)r);
    }
    w.timer = lv_timer_create(on_timer, 500, NULL);
    on_timer(NULL);
    refresh();
}
