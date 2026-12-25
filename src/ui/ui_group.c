#include "ui/ui_group.h"
#include "ui/ui_name.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include "net/group.h"
#include "net/net_wifi.h"
#include "server/own.h"
#include <stdio.h>
#include <string.h>

static struct { lv_obj_t *over, *say, *code_l, *code, *hint, *who, *other, *start, *join, *scan, *qr, *now, *leave, *leave_l; lv_timer_t *t; bool sure; } g;

static void on_back(lv_event_t *e)
{
    (void)e;
    if (g.t) lv_timer_delete(g.t);
    if (g.over) lv_obj_delete_async(g.over);
    memset(&g, 0, sizeof g);
}
static void post(const char *s) { td_post(TD_EVT_UI_GROUP, s, strlen(s) + 1); }
static void typed(const char *s) { if (s[0]) post(s); }
static void on_start(lv_event_t *e) { (void)e; post(""); }
static void on_join(lv_event_t *e) { (void)e; ui_name_group(typed); }
static void on_scan(lv_event_t *e) { (void)e; group_scan(); }
static void on_now(lv_event_t *e) { (void)e; post("!"); }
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

void ui_group_changed(void)
{
    if (!g.over) return;
    group_info_t i;
    char b[420], t[60];
    group_info(&i);
    const bool in = i.state != GROUP_NONE;
    ui_label(g.say, in ? "The Tape Decks with this code share tapes, history, play counts, covers and lyrics, and play each other's songs, whenever they are on the same Wi-Fi."
                       : "Your Tape Decks can share tapes, history, play counts, covers and lyrics, and play each other's songs. Start a group on one of them, then type its code on the others.");
    lv_obj_set_hidden(g.start, in);
    lv_obj_set_hidden(g.join, in);
    lv_obj_set_hidden(g.scan, in || !group_can_scan());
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
    size_t n = (size_t)snprintf(b, sizeof b, "This one is %s\n", i.me);
    if (i.state == GROUP_NO_WIFI) n += (size_t)snprintf(b + n, sizeof b - n, "Waiting for Wi-Fi: see Settings");
    else if (i.state == GROUP_BUSY && !i.n) n += (size_t)snprintf(b + n, sizeof b - n, "Looking for the others");
    else if (!i.n) n += (size_t)snprintf(b + n, sizeof b - n, "None of the others is on this Wi-Fi now, with Tape Deck open");
    else {
        n += (size_t)snprintf(b + n, sizeof b - n, "Here now: ");
        for (int k = 0; k < i.n && n < sizeof b; k++) n += (size_t)snprintf(b + n, sizeof b - n, "%s%s", k ? ", " : "", i.name[k]);
    }
    if (n < sizeof b) snprintf(b + n, sizeof b - n, "\n%s", i.state == GROUP_TROUBLE ? "They don't answer properly. It is tried again" : i.state == GROUP_BUSY && i.n ? "Asking what is new" : ago(t, sizeof t, i.ago_s));
    ui_label(g.who, b);
    static net_info_t net;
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
    g.over = up_box(screen, 0, 0, UI_W, 480, C_FACE, 0);
    lv_obj_set_clickable(g.over, true);
    lv_obj_t *bar = up_box(g.over, 0, 0, UI_W, 48, C_BAR, 0);
    up_button(bar, 8, 8, 108, 32, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    up_text(bar, 132, 12, 0, &lv_font_montserrat_20, C_TEXT, "TAPE DECK GROUP");
    g.say = up_text(g.over, 24, 66, 752 + UI_MORE, &lv_font_montserrat_20, C_TEXT, "");
    lv_label_set_long_mode(g.say, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(g.say, LV_SIZE_CONTENT);
    g.start = up_button(g.over, 24, 180, 240, 52, "START A GROUP", NULL, on_start, NULL);
    g.join = up_button(g.over, 280, 180, 240, 52, "JOIN WITH A CODE", NULL, on_join, NULL);
    g.scan = up_button(g.over, 536, 180, 240, 52, "SCAN ITS QR CODE", NULL, on_scan, NULL);
    g.code_l = up_text(g.over, 24, 146, 0, &lv_font_montserrat_14, C_MUTED, "THE GROUP'S CODE");
    g.code = up_text(g.over, 24, 168, 752 + UI_MORE, &lv_font_montserrat_40, C_AMBER, "");
    g.hint = up_text(g.over, 24, 218, 752 + UI_MORE, &lv_font_montserrat_14, C_MUTED, "Type or scan it on the others: Settings, Tape Deck group. Whoever knows it can join.");
    g.qr = up_box(g.over, UI_W - 224, 256, 200, 200, lv_color_white(), 4);
    lv_obj_t *q = lv_qrcode_create(g.qr);
    lv_qrcode_set_size(q, 176);
    lv_obj_center(q);
    g.who = up_text(g.over, 24, 262, 530 + UI_MORE, &lv_font_montserrat_20, C_TEXT, "");
    lv_label_set_long_mode(g.who, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(g.who, LV_SIZE_CONTENT);
    g.other = up_text(g.over, 24, 372, 530 + UI_MORE, &lv_font_montserrat_14, C_MUTED, "");
    lv_label_set_long_mode(g.other, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(g.other, LV_SIZE_CONTENT);
    g.now = up_button(g.over, 24, 412, 200, 48, LV_SYMBOL_REFRESH "  SYNC NOW", NULL, on_now, NULL);
    g.leave = up_button(g.over, 240, 412, 240, 48, "LEAVE THE GROUP", &g.leave_l, on_leave, NULL);
    g.t = lv_timer_create(tick, 5000, NULL);
    ui_group_changed();
}
