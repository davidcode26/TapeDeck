#include "ui/ui_radio.h"
#ifndef TD_NO_RADIO_PAGE                     /* see the header */
#include "app/psram.h"
#include "ui/ui_dial.h"
#include "ui/ui_name.h"
#include "ui/ui_parts.h"
#include "ui/ui_server.h"
#include "ui/ui_text.h"
#include "ui/ui_wifi.h"
#include "ui/ui.h"
#include "app/app_events.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include "radio/directory.h"
#include "radio/radio.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define MARKS 24
#define APART 4                              /* tenths of a MHz: closer together no finger could tell them apart */

typedef enum { SEE_SAVED, SEE_FOUND, SEE_COUNTRIES, SEE_STATES } see_t;

static struct {
    lv_obj_t   *over, *tab[2], *tab_l[2];
    lv_obj_t   *filters, *where[3], *where_l[3], *down[2];
    lv_obj_t   *say, *wifi, *strip, *why;
    ui_dial_t   dial;
    lv_obj_t   *mark[MARKS];
    uint16_t    mark_at[MARKS], mark_fm[MARKS];              /* the row it stands for, and where */
    int         marks, needle;               /* -1: sweeping */
    lv_obj_t   *name[UL_ROWS], *about[UL_ROWS], *keep[UL_ROWS], *keep_l[UL_ROWS];
    up_list_t   list;
    lv_timer_t *timer;
    net_hold_t *hold;
    see_t       see;
    int         was;                         /* the Wi-Fi as it was shown */
    int         sure;                        /* remove this one? asked once; -1: none */
} r IN_PSRAM;
static enum { NET_UNSURE, NET_THERE, NET_NOT_THERE } _Atomic s_net;    /* what the hold was told last */
static station_t s_st IN_PSRAM;                       /* under the display lock */

static dir_list_t shown_list(void) { return r.see == SEE_COUNTRIES ? DIR_COUNTRIES : r.see == SEE_STATES ? DIR_STATES : DIR_STATIONS; }
static bool areas(void) { return r.see == SEE_COUNTRIES || r.see == SEE_STATES; }
static bool get(int i, station_t *s) { return r.see == SEE_SAVED ? saved_get(i, s) : dir_station(i, s); }
static bool on_air(const station_t *s)
{
    static station_t now IN_PSRAM;
    if (radio_state() == RADIO_OFF || radio_is_song()) return false;
    radio_station(&now);
    return station_same(&now, s);
}

/* the user has to do something first: switch it on, or pick a network */
static bool no_wifi_yet(void) { return !net_on() || !net_known(); }
static void to_wifi(void) { ui_wifi_open(lv_obj_get_parent(r.over), true); }

static void play(int i)
{
    if (no_wifi_yet()) { to_wifi(); return; }
    if (get(i, &s_st)) td_post(TD_EVT_UI_TUNE, &s_st, sizeof s_st);     /* the page closes with it */
}

/* ---- the dial: those that say in their name where on FM they are ---- */
static void on_mark(lv_event_t *e) { play(r.mark_at[(int)(intptr_t)lv_event_get_user_data(e)]); }

static void dial(void)
{
    for (int i = 0; i < r.marks; i++) lv_obj_delete_async(r.mark[i]);
    r.marks = 0;
    const int n = areas() ? 0 : r.see == SEE_SAVED ? saved_count() : dir_count(DIR_STATIONS);
    for (int i = 0; i < n && r.marks < MARKS; i++) {
        if (!get(i, &s_st) || !s_st.fm) continue;
        bool room = true;
        for (int k = 0; k < r.marks && room; k++) room = LV_ABS((int)r.mark_fm[k] - s_st.fm) >= APART;
        if (!room) continue;                 /* the list has it: that begins with the most listened to */
        r.mark_at[r.marks] = (uint16_t)i;
        r.mark_fm[r.marks] = s_st.fm;
        r.mark[r.marks] = ui_dial_mark(&r.dial, s_st.fm, on_mark, (void *)(intptr_t)r.marks);
        r.marks++;
    }
}

static void needle(void)
{
    const radio_state_t rs = radio_is_song() ? RADIO_OFF : radio_state();
    int to = 0;
    if ((r.see != SEE_SAVED && dir_state(shown_list()) == DIR_BUSY) || rs == RADIO_TUNING || rs == RADIO_JOINING) to = -1;
    else if (rs != RADIO_OFF) { radio_station(&s_st); to = s_st.fm; }
    if (to == r.needle) return;
    r.needle = to;
    if (to < 0) ui_dial_sweep(&r.dial, true); else ui_dial_park(&r.dial, (uint16_t)to);
}

/* ---- the list ---- */
static void fill(int row, uint32_t i)
{
    char b[120];
    lv_obj_set_hidden(r.keep[row], areas());
    lv_obj_set_y(r.name[row], areas() && !i ? 15 : 7);
    lv_obj_set_width(r.name[row], areas() ? 440 : 376);
    lv_obj_set_style_text_color(r.name[row], C_TEXT, 0);
    if (areas()) {
        area_t a;
        dir_where_t w;
        dir_where(&w);
        ui_label(r.about[row], "");
        if (!i) { snprintf(b, sizeof b, r.see == SEE_COUNTRIES ? "Everywhere" : "All of %s", w.country); ui_label(r.name[row], b); return; }
        if (!dir_area(shown_list(), (int)i - 1, &a)) { ui_label(r.name[row], ""); return; }
        ui_label(r.name[row], a.name);
        snprintf(b, sizeof b, "%u %s", (unsigned)a.n, a.n == 1 ? "station" : "stations");
        ui_label(r.about[row], b);
        return;
    }
    if (!get((int)i, &s_st)) { ui_label(r.name[row], ""); ui_label(r.about[row], ""); lv_obj_set_hidden(r.keep[row], true); return; }
    const bool now = on_air(&s_st), saved = r.see == SEE_SAVED || saved_find(&s_st) >= 0;
    ui_label(r.name[row], s_st.name);
    if (now) lv_obj_set_style_text_color(r.name[row], C_AMBER, 0);
    int k = 0;
    b[0] = 0;
    if (now) k += snprintf(b + k, sizeof b - (size_t)k, "ON AIR");
    if (s_st.place[0]) k += snprintf(b + k, sizeof b - (size_t)k, "%s%s", k ? "  •  " : "", s_st.place);
    if (s_st.codec[0]) k += snprintf(b + k, sizeof b - (size_t)k, "%s%s", k ? "  •  " : "", s_st.codec);
    if (s_st.kbps) k += snprintf(b + k, sizeof b - (size_t)k, " %u", s_st.kbps);
    if (s_st.tags[0] && k < (int)sizeof b - 20) snprintf(b + k, sizeof b - (size_t)k, "%s%.50s", k ? "  •  " : "", s_st.tags);
    ui_label(r.about[row], b);
    ui_label(r.keep_l[row], r.see == SEE_SAVED ? (r.sure == (int)i ? "SURE?" : LV_SYMBOL_TRASH) : saved ? LV_SYMBOL_OK : LV_SYMBOL_PLUS);
    up_lit(r.keep[row], r.keep_l[row], r.see == SEE_FOUND && saved);
}

static void show(void)
{
    static const char *const what[] = { "", "stations", "countries", "states" };
    char b[120];
    dir_where_t w;
    dir_where(&w);
    const bool find = r.see != SEE_SAVED;
    for (int i = 0; i < 2; i++) up_lit(r.tab[i], r.tab_l[i], i == find);
    lv_obj_set_hidden(r.filters, !find);
    ui_label(r.where_l[0], w.q.code[0] ? w.country : "EVERYWHERE");
    ui_label(r.where_l[1], w.q.state[0] ? w.q.state : "ALL STATES");
    snprintf(b, sizeof b, "%s  %s", w.q.text[0] ? LV_SYMBOL_CLOSE : LV_SYMBOL_KEYBOARD, w.q.text[0] ? w.q.text : "SEARCH");
    ui_label(r.where_l[2], b);
    up_lit(r.where[0], r.where_l[0], r.see == SEE_COUNTRIES);
    up_lit(r.where[1], r.where_l[1], r.see == SEE_STATES);
    up_lit(r.where[2], r.where_l[2], w.q.text[0]);
    for (int i = 0; i < 2; i++) lv_obj_set_style_text_color(r.down[i], r.see == (i ? SEE_STATES : SEE_COUNTRIES) ? C_FACE : C_AMBER, 0);
    lv_obj_set_state(r.where[1], LV_STATE_DISABLED, !w.q.code[0]);

    const dir_state_t ds = find ? dir_state(shown_list()) : DIR_IDLE;
    const int have = find ? dir_count(shown_list()) : saved_count();
    const int n = areas() ? (have ? have + 1 : 0) : have;
    const bool yet = no_wifi_yet(), offline = yet || s_net == NET_NOT_THERE || ds == DIR_NO_WIFI;
    const char *why = !net_on() ? "The radio comes over Wi-Fi, and that is prohibited in the settings." : yet ? "The radio comes over Wi-Fi, and no network is saved yet."
                    : "The deck can't get online. Is a Wi-Fi network in reach?";
    b[0] = 0;
    if (!find) { if (!n) snprintf(b, sizeof b, "No stations saved yet. BROWSE has thousands, from all over the world."); }
    else if (yet && !n) snprintf(b, sizeof b, "%s", why);
    else if (ds == DIR_BUSY) { if (!n) snprintf(b, sizeof b, "Asking for %s...", what[r.see]); }
    else if (offline && !n) snprintf(b, sizeof b, "%s", why);
    else if (ds == DIR_FAILED) snprintf(b, sizeof b, "The station directory didn't answer. Tap BROWSE to ask again.");
    else if (!n) snprintf(b, sizeof b, r.see == SEE_STATES ? "The directory knows no states here." : "Nothing found. Try fewer words, or another place.");
    ui_label(r.say, b);
    lv_obj_set_hidden(r.say, !b[0]);
    lv_obj_set_hidden(r.wifi, !UI_WIFI || !b[0] || !offline || !find || (ds == DIR_BUSY && !yet));
    const bool strip = !find && n && offline;               /* above the saved ones, where BROWSE has its filters */
    if (strip) ui_label(r.why, why);
    lv_obj_set_hidden(r.strip, !strip);
    const int top = find ? 270 : strip ? 236 : 188;
    lv_obj_set_pos(r.list.box, 8, top);
    lv_obj_set_height(r.list.box, UI_UP_H - top);
    lv_obj_set_hidden(r.list.box, b[0] != 0);
    up_list_set(&r.list, (uint32_t)n);
    dial();
    needle();
}

void ui_radio_refresh(void) { if (r.over) show(); }

static void look_at(see_t what)
{
    const bool other = r.see != what;
    r.see = what;
    r.sure = -1;
    if (what != SEE_SAVED && dir_state(shown_list()) != DIR_BUSY && (!dir_count(shown_list()) || what == SEE_STATES)) dir_ask(shown_list());
    show();
    if (other) up_list_to(&r.list, 0);
}

static void search(const dir_where_t *w)
{
    dir_set_where(w);
    dir_ask(DIR_STATIONS);
    look_at(SEE_FOUND);
    up_list_to(&r.list, 0);
}

/* ---- what is tapped ---- */
static void on_row(lv_event_t *e)
{
    const uint32_t i = r.list.at[(int)(intptr_t)lv_event_get_user_data(e)];
    if (i == UINT32_MAX) return;
    if (!areas()) { play((int)i); return; }
    dir_where_t w;
    area_t a = { 0 };
    dir_where(&w);
    if (i && !dir_area(shown_list(), (int)i - 1, &a)) return;
    if (r.see == SEE_STATES) snprintf(w.q.state, sizeof w.q.state, "%s", a.name);
    else {
        snprintf(w.q.code, sizeof w.q.code, "%s", a.code);
        snprintf(w.country, sizeof w.country, "%s", a.name);
        w.q.state[0] = 0;
    }
    w.q.text[0] = 0;                         /* all there is at that place: a word from before would hide most of it */
    search(&w);
}

static void on_keep(lv_event_t *e)
{
    const uint32_t i = r.list.at[(int)(intptr_t)lv_event_get_user_data(e)];
    if (i == UINT32_MAX || areas()) return;
    if (r.see == SEE_SAVED && r.sure != (int)i) { r.sure = (int)i; up_list_set(&r.list, r.list.n); return; }
    r.sure = -1;
    if (get((int)i, &s_st)) td_post(TD_EVT_UI_SAVE_STATION, &s_st, sizeof s_st);
}

static void searched(const char *text)
{
    dir_where_t w;
    dir_where(&w);
    snprintf(w.q.text, sizeof w.q.text, "%s", text);
    if (r.over) search(&w);
}

static void find(void)                       /* the first time it asks where the user is */
{
    dir_where_t w;
    dir_where(&w);
    if (dir_state(DIR_STATIONS) == DIR_FAILED || dir_state(DIR_STATIONS) == DIR_NO_WIFI) dir_ask(DIR_STATIONS);
    look_at(!w.q.code[0] && !w.q.text[0] && !dir_count(DIR_STATIONS) ? SEE_COUNTRIES : SEE_FOUND);
}

static void on_tab(lv_event_t *e) { if (lv_event_get_user_data(e)) find(); else look_at(SEE_SAVED); }

static void on_where(lv_event_t *e)
{
    const int k = (int)(intptr_t)lv_event_get_user_data(e);
    dir_where_t w;
    dir_where(&w);
    if (k == 2 && w.q.text[0]) { w.q.text[0] = 0; search(&w); }          /* the cross: without the word again */
    else if (k == 2) ui_name_search("", searched);
    else { const see_t to = k ? SEE_STATES : SEE_COUNTRIES; look_at(r.see == to ? SEE_FOUND : to); }
}

static void on_wifi(lv_event_t *e) { (void)e; to_wifi(); }
static void on_servers(lv_event_t *e) { (void)e; ui_server_open(lv_obj_get_parent(r.over)); }

void ui_radio_close(void)
{
    if (!r.over) return;
    ui_wifi_close();                         /* these were opened from here */
    ui_server_close();
    net_release(r.hold);
    r.hold = NULL;
    lv_timer_delete(r.timer);
    lv_obj_delete_async(r.over);
    r.over = NULL;
}
static void on_back(lv_event_t *e) { (void)e; ui_radio_close(); }

static void on_net(bool available, void *arg) { (void)arg; s_net = available ? NET_THERE : NET_NOT_THERE; }

/* while it is open and lit the network stays: the next answer comes at once */
static void on_timer(lv_timer_t *t)
{
    (void)t;
    const bool lit = !ui_is_dark() && lv_screen_active() == lv_obj_get_parent(r.over), net = net_on();
    if (lit && net && !r.hold) { s_net = NET_UNSURE; r.hold = net_acquire(on_net, NULL); }
    if ((!lit || !net) && r.hold) { net_release(r.hold); r.hold = NULL; s_net = NET_UNSURE; }
    /* online now: what couldn't be asked before */
    if (s_net == NET_THERE && r.see != SEE_SAVED && dir_state(shown_list()) == DIR_NO_WIFI) dir_ask(shown_list());
    const int now = s_net | no_wifi_yet() << 4;
    if (now != r.was) { r.was = now; show(); }
}

void ui_radio_open(lv_obj_t *screen)
{
    if (r.over) return;
    memset(&r, 0, sizeof r);
    r.sure = -1;
    r.over = up_box(screen, 0, 0, UI_UP_W, UI_UP_H, C_FACE, 0);
    lv_obj_set_clickable(r.over, true);
    up_box(r.over, 0, 0, UI_UP_W, 48, C_BAR, 0);
    { lv_obj_t *l; up_tape_icon(up_button(r.over, 8, 8, 98, 32, "DECK", &l, on_back, NULL), l); }
    up_text(r.over, 124, 12, 0, &lv_font_montserrat_20, C_TEXT, "RADIO");
    up_button(r.over, 254, 8, 182, 32, LV_SYMBOL_WIFI "  MUSIC SERVERS", NULL, on_servers, NULL);
    r.tab[0] = up_button(r.over, 8, 56, 228, 38, "MY STATIONS", &r.tab_l[0], on_tab, NULL);
    r.tab[1] = up_button(r.over, 244, 56, 228, 38, "BROWSE", &r.tab_l[1], on_tab, (void *)1);
    ui_dial_build_fm(&r.dial, r.over, 8, 102, 464);

    r.filters = up_box(r.over, 0, 186, UI_UP_W, 84, C_FACE, 0);
    for (int i = 0; i < 3; i++) {
        r.where[i] = up_button(r.filters, i == 1 ? 244 : 8, i == 2 ? 44 : 2, i == 2 ? 464 : 228, 38, "", &r.where_l[i], on_where, (void *)(intptr_t)i);
        lv_obj_set_width(r.where_l[i], i < 2 ? 172 : 444);
        if (i < 2) {
            r.down[i] = up_text(r.where[i], 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_DOWN);
            lv_obj_align(r.down[i], LV_ALIGN_RIGHT_MID, -8, 0);
        }
        lv_obj_set_height(r.where_l[i], lv_font_get_line_height(&lv_font_montserrat_14));
        lv_label_set_long_mode(r.where_l[i], LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(r.where_l[i], LV_TEXT_ALIGN_CENTER, 0);
    }
    r.say = up_text(r.over, 24, 300, 432, &lv_font_montserrat_20, C_MUTED, "");
    lv_obj_set_style_text_align(r.say, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(r.say, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(r.say, LV_SIZE_CONTENT);
    r.wifi = up_button(r.over, 150, 400, 180, 44, LV_SYMBOL_WIFI "  WI-FI", NULL, on_wifi, NULL);
    r.strip = up_box(r.over, 0, 186, UI_UP_W, 46, C_FACE, 0);
    r.why = up_text(r.strip, 16, 5, UI_WIFI ? 330 : 448, &lv_font_montserrat_14, C_MUTED, "");
    lv_label_set_long_mode(r.why, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(r.why, LV_SIZE_CONTENT);
    if (UI_WIFI) up_button(r.strip, 356, 2, 116, 38, LV_SYMBOL_WIFI "  WI-FI", NULL, on_wifi, NULL);
    up_list_init(&r.list, r.over, 8, 188, 464, UI_UP_H - 188, 56, fill);
    for (int i = 0; i < UL_ROWS; i++) {
        lv_obj_t *p = r.list.row[i];
        lv_obj_set_clickable(p, true);
        lv_obj_set_style_bg_color(p, lv_color_hex(0x2A2830), LV_STATE_PRESSED);
        lv_obj_add_event_cb(p, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        r.name[i] = up_text(p, 12, 7, 376, &lv_font_montserrat_20, C_TEXT, "");
        r.about[i] = up_text(p, 12, 32, 376, &lv_font_montserrat_14, C_MUTED, "");
        r.keep[i] = up_button(p, 398, 5, 60, 40, "", &r.keep_l[i], on_keep, (void *)(intptr_t)i);
    }
    r.timer = lv_timer_create(on_timer, 500, NULL);
    on_timer(NULL);
    if (saved_count()) look_at(SEE_SAVED); else find();
    if (no_wifi_yet()) to_wifi();            /* over the stations: they are there when it closes */
}
#endif
