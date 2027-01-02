#include "ui/ui_group.h"
#include "app/psram.h"
#include "ui/ui_name.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include "lib/names.h"
#include "net/group.h"
#include "net/near.h"
#include "net/net_wifi.h"
#include "net/share.h"
#include "server/own.h"
#include <stdio.h>
#include <string.h>

static struct { lv_obj_t *over, *say, *code_l, *code, *hint, *who, *other, *start, *join, *scan, *qr, *now, *leave, *leave_l, *pair, *more; lv_timer_t *t; bool sure; } g;

/* The page over it. A board: wants to join a group; its own Wi-Fi. An app: adds a board */
typedef enum { M_PAIR, M_WIFI, M_ADD } more_t;
static struct { lv_obj_t *over, *say, *qr, *scan, *one, *one_l, *two; more_t what; bool shown; char qr_is[NET_QR]; } m;
static _Atomic int s_make;                   /* an app had a board make a network: 1 asking, 2 it does, 3 none did */
static void more_open(more_t what);

static void on_back(lv_event_t *e)
{
    (void)e;
    if (near_board()) near_pair(false); else near_look(false);
    if (g.t) lv_timer_delete(g.t);
    if (g.over) lv_obj_delete_async(g.over);
    memset(&g, 0, sizeof g);
    memset(&m, 0, sizeof m);
}
static void post(const char *s) { td_post(TD_EVT_UI_GROUP, s, strlen(s) + 1); }
static void typed(const char *s) { if (s[0]) post(s); }
static void on_start(lv_event_t *e) { (void)e; post(""); }
static void on_join(lv_event_t *e) { (void)e; ui_name_group(typed); }
static void on_scan(lv_event_t *e) { (void)e; group_scan(); }
static void on_now(lv_event_t *e) { (void)e; post("!"); }
static void on_pair(lv_event_t *e) { (void)e; near_pair(true); more_open(M_PAIR); }
static void on_more(lv_event_t *e) { (void)e; if (!near_board()) { s_make = 0; near_look(true); } more_open(near_board() ? M_WIFI : M_ADD); }
static void on_leave(lv_event_t *e)
{
    (void)e;
    if (g.sure) post("-");
    g.sure = !g.sure;
    ui_group_changed();
}

static const char *ago(char *b, size_t n, uint32_t s)
{
    if (s == UINT32_MAX) return "";
    if (s < 90) return "Up to date";
    snprintf(b, n, s < 5400 ? "Up to date %u minutes ago" : "Up to date %u hours ago", (unsigned)(s < 5400 ? (s + 30) / 60 : (s + 1800) / 3600));
    return b;
}

/* those that are here are alike, but not all are here */
static const char *waits(char *b, size_t n, const group_info_t *i)
{
    char of[NAMES_TEXT + 8];
    names_of(i->waits_name, of, sizeof of);
    if (i->waits == 1) snprintf(b, n, "%s doesn't have the newest yet", of);
    else snprintf(b, n, "%d others don't have the newest yet", i->waits);
    return b;
}

const char *ui_group_line(void)
{
    static char b[40];
    group_info_t i;
    group_info(&i);
    if (i.state == GROUP_NONE) return "Off";
    if (i.state == GROUP_NO_WIFI) return "Waiting for Wi-Fi";
    if (!i.n) return "Nobody else here";
    snprintf(b, sizeof b, i.n == 1 ? "1 other here" : "%d others here", i.n);
    return b;
}

/* ---- the page over it ---- */
static void more_back(lv_event_t *e)
{
    (void)e;
    if (m.what == M_PAIR) near_pair(false);
    if (m.what == M_ADD) near_look(false);
    if (m.over) lv_obj_delete_async(m.over);
    memset(&m, 0, sizeof m);
}
static void show_qr(const char *s)           /* NULL: none */
{
    lv_obj_set_hidden(m.qr, !s);
    if (!s || !strcmp(s, m.qr_is)) return;
    snprintf(m.qr_is, sizeof m.qr_is, "%s", s);
    lv_qrcode_update(lv_obj_get_child(m.qr, 0), s, (uint32_t)strlen(s));
}
static void made(bool yes) { s_make = yes ? 2 : 3; td_post(TD_EVT_GROUP, &(uint8_t){ 0 }, 1); }
static void on_one(lv_event_t *e)
{
    (void)e;
    if (m.what == M_PAIR) { near_pair(true); }
    else if (m.what == M_ADD) { if (s_make != 1) { s_make = 1; near_ask(WAKE_MAKE, 10, false, made); } }
    else {
        bool own;
        net_is_on(&own);
        group_awake(600);
        net_own(!own, true);
    }
    ui_group_changed();
}
static void on_two(lv_event_t *e) { (void)e; m.shown = !m.shown; ui_group_changed(); }

static void more_changed(void)
{
    char b[420] = "", qr[NET_QR] = "", ssid[33] = "", pass[65] = "", me[40];
    uint8_t key[SEAL_KEY];
    const bool in = group_key(key, me);
    if (in) share_wifi(key, ssid, pass);
    if (m.what == M_PAIR) {
        const int s = near_pair_s();
        if (in) snprintf(b, sizeof b, "Done: this one is in the group.");
        else if (s) snprintf(b, sizeof b, "Scan this with a phone or Mac that is in the group: Settings, Tape Deck group, ADD A BOARD. An iPhone's Camera does it, too.\n\n%d:%02d left", s / 60, s % 60);
        else snprintf(b, sizeof b, "Nobody has added this one.");
        lv_obj_set_hidden(m.one, in || s > 0);
        lv_obj_set_hidden(m.two, true);
        if (!in && s) { char c[SHARE_CODE]; near_pair_code(c); snprintf(qr, sizeof qr, BOARD_QR "%s", c); }
        show_qr(qr[0] ? qr : NULL);
    } else if (m.what == M_WIFI) {
        bool own;
        char at[NET_SSID] = "";
        static net_info_t net IN_PSRAM;
        const bool on = net_is_on(&own), can = net_qr(qr, at);
        net_info(&net);
        if (net.wired) snprintf(b, sizeof b, "On a network cable, for syncing and for playing each other's songs. It makes no Wi-Fi of its own while the cable is in.");
        else if (net.mode == NET_PROHIBIT) snprintf(b, sizeof b, "Wi-Fi is prohibited in the settings, so this one can't make its own either.");
        else if (own) snprintf(b, sizeof b, "This one is a Wi-Fi network now, for your other Tape Decks. A phone or Mac joins it with this QR code, or by its name and password. It has no internet%s.\n\n%s\nPassword %s\n%u on it", net.mode == NET_ALWAYS ? "" : ", and goes off 10 minutes after the last one has left", ssid, pass, net.guests);
        else if (on) snprintf(b, sizeof b, "On %s.\n\nWithout a Wi-Fi around, this one can make its own, for syncing and for playing each other's songs. Meanwhile it has no internet: no radio, and no music server.", at);
        else snprintf(b, sizeof b, "Not on a Wi-Fi.\n\nThis one can make its own, for syncing and for playing each other's songs. It has no internet.");
        ui_label(m.one_l, own ? "TURN ITS WI-FI OFF" : "MAKE ITS OWN WI-FI");
        lv_obj_set_hidden(m.one, net.wired || net.mode == NET_PROHIBIT);
        lv_obj_set_hidden(m.two, own || !can);
        if (own || !can) m.shown = false;
        show_qr(can && (own || m.shown) ? qr : NULL);
    } else {
        const near_state_t st = near_state();
        const int mk = s_make;
        const char *add = st == NEAR_NO_BLUETOOTH ? "Bluetooth is off, or Tape Deck may not use it: see the settings of this device."
                        : st == NEAR_JOINING ? "Giving the board the group's code"
                        : st == NEAR_JOINED ? "Done: the board is in the group."
                        : st == NEAR_FAILED ? "That didn't work. Take the phone or Mac closer to the board, and scan the code it shows now."
                        : "On the board: Settings, Tape Deck group, PAIR WITH A QR CODE. Then scan what it shows.\n\nWithout a camera: type this group's code on the board.";
        if (mk == 2) snprintf(b, sizeof b, "A board makes a Wi-Fi network now. Join it in this device's Wi-Fi settings, or with this QR code. It has no internet.\n\n%s\nPassword %s", ssid, pass);
        else snprintf(b, sizeof b, "%s%s", add, mk == 1 ? "\n\nAsking a board to make a Wi-Fi" : mk == 3 ? "\n\nNo board of the group is near that could make a Wi-Fi." : "");
        if (mk == 2) snprintf(qr, sizeof qr, "WIFI:T:WPA;S:%s;P:%s;;", ssid, pass);
        lv_obj_set_hidden(m.scan, mk == 2 || st == NEAR_JOINING || !group_can_scan());
        ui_label(m.one_l, "USE A BOARD'S OWN WI-FI");
        lv_obj_set_hidden(m.one, mk == 1 || mk == 2 || !in);
        lv_obj_set_hidden(m.two, true);
        show_qr(mk == 2 ? qr : NULL);
    }
    if (m.what != M_ADD) lv_obj_set_hidden(m.scan, true);
    ui_label(m.say, b);
}
static void more_open(more_t what)
{
    if (m.over || !g.over) return;
    m.what = what;
    m.over = up_box(g.over, 0, 0, UI_UP_W, UI_UP_H, C_FACE, 0);
    lv_obj_set_clickable(m.over, true);
    lv_obj_t *bar = up_box(m.over, 0, 0, UI_UP_W, 48, C_BAR, 0);
    up_button(bar, 8, 8, 108, 32, LV_SYMBOL_LEFT "  BACK", NULL, more_back, NULL);
    up_text(bar, 132, 12, 0, &lv_font_montserrat_20, C_TEXT, what == M_PAIR ? "PAIR WITH A QR CODE" : what == M_WIFI ? "WI-FI FOR THE GROUP" : "ADD A BOARD");
    m.say = up_text(m.over, 24, 66, 432, &lv_font_montserrat_20, C_TEXT, "");
    lv_label_set_long_mode(m.say, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(m.say, LV_SIZE_CONTENT);
    m.qr = up_box(m.over, 140, UI_UP_H - 340, 200, 200, lv_color_white(), 4);
    lv_obj_t *q = lv_qrcode_create(m.qr);
    lv_qrcode_set_size(q, 176);
    lv_obj_center(q);
    m.scan = up_button(m.over, 24, 330, 432, 52, "SCAN ITS QR CODE", NULL, on_scan, NULL);
    m.one = up_button(m.over, 24, UI_UP_H - 126, 432, 48, "TRY AGAIN", &m.one_l, on_one, NULL);
    m.two = up_button(m.over, 24, UI_UP_H - 68, 432, 48, "SHOW ITS QR CODE", NULL, on_two, NULL);
    more_changed();
}

void ui_group_changed(void)
{
    if (!g.over) return;
    if (m.over) more_changed();
    group_info_t i;
    char b[420], t[60];
    group_info(&i);
    const bool in = i.state != GROUP_NONE;
    ui_label(g.say, in ? "The Tape Decks with this code share tapes, history, play counts, covers and lyrics, and play each other's songs, whenever they are on the same Wi-Fi."
                       : "Your Tape Decks can share tapes, history, play counts, covers and lyrics, and play each other's songs. Start a group on one of them, then type its code on the others.");
    lv_obj_set_hidden(g.start, in);
    lv_obj_set_hidden(g.join, in);
    lv_obj_set_hidden(g.scan, in || !group_can_scan());
    lv_obj_set_hidden(g.pair, in || !near_board());
    lv_obj_set_hidden(g.more, !in);
    lv_obj_set_hidden(g.qr, !in);
    lv_obj_set_hidden(g.code_l, !in);
    lv_obj_set_hidden(g.code, !in);
    lv_obj_set_hidden(g.hint, !in);
    lv_obj_set_hidden(g.who, !in);
    lv_obj_set_hidden(g.other, !in || !i.music);
    lv_obj_set_hidden(g.now, !in);
    lv_obj_set_hidden(g.leave, !in);
    if (!in) { g.sure = false; return; }
    if (strcmp(lv_label_get_text(g.code), i.code)) {
        ui_label(g.code, i.code);
        snprintf(b, sizeof b, GROUP_QR "%s", i.code);
        lv_qrcode_update(lv_obj_get_child(g.qr, 0), b, (uint32_t)strlen(b));
    }
    char of[NAMES_TEXT + 8];
    names_of(i.me, of, sizeof of);
    size_t n = (size_t)snprintf(b, sizeof b, "This one is %s\n", of);
    if (i.state == GROUP_NO_WIFI && group_naps()) n += (size_t)snprintf(b + n, sizeof b - n, "Its Wi-Fi is off to save the battery. SYNC NOW turns it on for a while");
    else if (i.state == GROUP_NO_WIFI) n += (size_t)snprintf(b + n, sizeof b - n, "Waiting for Wi-Fi: see Settings");
    else if (i.state == GROUP_BUSY && !i.n) n += (size_t)snprintf(b + n, sizeof b - n, "Looking for the others");
    else if (!i.n) n += (size_t)snprintf(b + n, sizeof b - n, "None of the others is on this Wi-Fi now, with Tape Deck open");
    else {
        n += (size_t)snprintf(b + n, sizeof b - n, "Here now: ");
        for (int k = 0; k < i.n && n < sizeof b; k++) { names_of(i.name[k], of, sizeof of); n += (size_t)snprintf(b + n, sizeof b - n, "%s%s", k ? ", " : "", of); }
    }
    if (n < sizeof b) snprintf(b + n, sizeof b - n, "\n%s", i.state == GROUP_TROUBLE ? "They don't answer properly. It is tried again" : i.state == GROUP_BUSY && i.n ? "Asking what is new" : i.waits ? waits(t, sizeof t, &i) : ago(t, sizeof t, i.ago_s));
    ui_label(g.who, b);
    static net_info_t net IN_PSRAM;
    net_info(&net);
    if (!i.pass[0]) snprintf(b, sizeof b, "Only this group can play its songs."
#ifndef TD_STORE
        " Settings can let other music players in, too."
#endif
        );
    else snprintf(b, sizeof b, "Other music players that speak Subsonic can play its songs, too:\nhttp://%s:%u, user " OWN_USER ", password %s", net.ip, i.music, i.pass);
    ui_label(g.other, b);
    ui_label(g.leave_l, g.sure ? "REALLY LEAVE?" : "LEAVE THE GROUP");
}
static void tick(lv_timer_t *t) { (void)t; ui_group_changed(); }

void ui_group_open(lv_obj_t *screen)
{
    if (g.over) return;
    g.over = up_box(screen, 0, 0, UI_UP_W, UI_UP_H, C_FACE, 0);
    lv_obj_set_clickable(g.over, true);
    lv_obj_t *bar = up_box(g.over, 0, 0, UI_UP_W, 48, C_BAR, 0);
    up_button(bar, 8, 8, 108, 32, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    up_text(bar, 132, 12, 0, &lv_font_montserrat_20, C_TEXT, "TAPE DECK GROUP");
    g.say = up_text(g.over, 24, 66, 432, &lv_font_montserrat_20, C_TEXT, "");
    lv_label_set_long_mode(g.say, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(g.say, LV_SIZE_CONTENT);
    g.start = up_button(g.over, 24, 260, 432, 52, "START A GROUP", NULL, on_start, NULL);
    g.join = up_button(g.over, 24, 324, 432, 52, "JOIN WITH A CODE", NULL, on_join, NULL);
    g.scan = up_button(g.over, 24, 388, 432, 52, "SCAN ITS QR CODE", NULL, on_scan, NULL);
    g.pair = up_button(g.over, 24, 388, 432, 52, "PAIR WITH A QR CODE", NULL, on_pair, NULL);
    g.code_l = up_text(g.over, 24, 196, 0, &lv_font_montserrat_14, C_MUTED, "THE GROUP'S CODE");
    g.code = up_text(g.over, 24, 222, 432, &lv_font_montserrat_28, C_AMBER, "");
    g.hint = up_text(g.over, 24, 264, 0, &lv_font_montserrat_14, C_MUTED, "Type or scan it on the others: Settings, Tape Deck group.\nWhoever knows it can join.");
    g.qr = up_box(g.over, 140, 312, 200, 200, lv_color_white(), 4);
    lv_obj_t *q = lv_qrcode_create(g.qr);
    lv_qrcode_set_size(q, 176);
    lv_obj_center(q);
    g.who = up_text(g.over, 24, 526, 432, &lv_font_montserrat_20, C_TEXT, "");
    lv_label_set_long_mode(g.who, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(g.who, LV_SIZE_CONTENT);
    g.other = up_text(g.over, 24, UI_UP_H - 146, 432, &lv_font_montserrat_14, C_MUTED, "");
    lv_label_set_long_mode(g.other, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(g.other, LV_SIZE_CONTENT);
    g.now = up_button(g.over, 8, UI_UP_H - 60, 140, 48, LV_SYMBOL_REFRESH "  SYNC NOW", NULL, on_now, NULL);
    g.more = up_button(g.over, 156, UI_UP_H - 60, 140, 48, near_board() ? "WI-FI" : "ADD A BOARD", NULL, on_more, NULL);
    g.leave = up_button(g.over, 304, UI_UP_H - 60, 168, 48, "LEAVE THE GROUP", &g.leave_l, on_leave, NULL);
    g.t = lv_timer_create(tick, 1000, NULL);
    ui_group_changed();
}
