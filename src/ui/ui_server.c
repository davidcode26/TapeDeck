#ifndef TD_FEW_SETTINGS                     /* no music server page on the boards: see the header */
#include "ui/ui_server.h"
#include "app/psram.h"
#include "ui/ui_name.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "ui/ui_wifi.h"
#include "ui/ui.h"
#include "net/net_wifi.h"
#include "server/server.h"
#include "lib/library.h"
#include <stdio.h>
#include <string.h>

#define LOOK_MS 10000                        /* it looks around again and again while nothing is chosen */
#define DOT "  \xE2\x80\xA2  "

typedef enum { SEE_SERVERS, SEE_ALBUMS, SEE_SONGS } see_t;

static struct {
    lv_obj_t   *over, *back_l, *head, *sub;
    lv_obj_t   *tab[3], *tab_l[3], *other, *other_l, *sort, *sort_l;
    lv_obj_t   *say, *wifi;
    lv_obj_t   *copy, *copy_l, *copy_what, *bar, *stop, *stop_l;             /* what is being copied, at the bottom */
    lv_obj_t   *name[UL_ROWS], *about[UL_ROWS], *get[UL_ROWS], *get_l[UL_ROWS];
    up_list_t   list;
    lv_timer_t *timer;
    see_t       see;
    sv_list_t   what, order;                 /* order: of the albums, also while something else is shown */
    char        words[40];
    sub_album_t open;                        /* SEE_SONGS */
    uint32_t    from;                        /* where the albums were, for the way back */
    char        name_new[64];                /* the server being logged in to */
    sub_server_t to;
    bool        trying, sure, told, was_yet;       /* told: how the last copying went has been shown long enough */
    uint32_t    looked;
} m IN_PSRAM;
static sub_album_t  s_a;                     /* under the display lock */
static sub_song_t   s_s IN_PSRAM;
static sv_found_t   s_f IN_PSRAM;

static bool no_wifi_yet(void) { return !net_on() || !net_known(); }

static const char *why(sv_state_t s)
{
    switch (s) {
    case SV_NO_WIFI:     return !net_on() ? "Wi-Fi is prohibited in the settings." : !net_known() ? "No Wi-Fi network is saved yet." : "The deck can't get online. Is a Wi-Fi network in reach?";
    case SV_NO_ANSWER:   return "The server doesn't answer. Is it running, and on the same network?";
    case SV_NO_SERVER:   return "Something answers there, but not as a music server.";
    case SV_WRONG_LOGIN: return "The server doesn't know that name and password.";
    case SV_NO_TOKEN:    return "This server only takes passwords in the open, and the deck doesn't send them.";
    case SV_NO_MEMORY:   return "There isn't enough memory just now.";
    default:             return "";
    }
}

/* ---- the servers: the one in use on top, whether it can be seen or not, then the others that announce themselves ---- */
#define THE_ONE   -1
#define ANOTHER   -2                         /* by its address */

static bool in_use(const sv_found_t *f)
{
    static sub_server_t use;
    return sv_server(NULL, 0, &use) && (use.udn[0] || f->s.udn[0] ? !strcmp(use.udn, f->s.udn) : f->s.url[0] && !strcmp(f->s.url, use.url));
}

/* row i: THE_ONE, ANOTHER or a sv_found one. n, if there: how many rows */
static int server_at(uint32_t i, int *n)
{
    uint32_t at = sv_server(NULL, 0, NULL);
    int is = i < at ? THE_ONE : ANOTHER;
    for (int k = 0; k < sv_found_count(); k++) {
        if (!sv_found(k, &s_f) || in_use(&s_f)) continue;
        if (at++ == i) is = k;
    }
    if (n) *n = (int)at + 1;
    return is;
}

/* ---- the list ---- */
static void get_button(int row, get_state_t st, bool here)
{
    ui_label(m.get_l[row], here || st == GET_DONE ? LV_SYMBOL_OK "  HERE" : st == GET_WAITING ? "WAITING" : st == GET_RUNNING ? "COPYING" : st == GET_FAILED ? LV_SYMBOL_REFRESH "  AGAIN" : LV_SYMBOL_DOWNLOAD "  COPY");
    up_lit(m.get[row], m.get_l[row], here || st == GET_DONE);
}

static void fill(int row, uint32_t i)
{
    char b[200];
    int k = 0;
    const int w = m.see == SEE_SERVERS ? 118 : 101;
    lv_obj_set_hidden(m.get[row], false);
    lv_obj_set_pos(m.get[row], 456 - w, 5);
    lv_obj_set_width(m.get[row], w);
    lv_obj_set_width(m.name[row], 436 - w);
    lv_obj_set_width(m.about[row], 436 - w);
    lv_obj_set_style_text_color(m.name[row], C_TEXT, 0);
    ui_label(m.about[row], "");
    ui_label(m.name[row], "");
    b[0] = 0;
    if (m.see == SEE_SERVERS) {
        const int is = server_at(i, NULL);
        if (is == THE_ONE) {
            char name[64];
            const bool on = sv_connected();
            const sv_state_t st = sv_state(SV_LIBRARY);
            sv_server(name, sizeof name, NULL);
            snprintf(b, sizeof b, "%s%s", on ? LV_SYMBOL_WIFI "  " : "", name);
            ui_label(m.name[row], b);
            if (on) lv_obj_set_style_text_color(m.name[row], C_AMBER, 0);
            const unsigned songs = (unsigned)library_served_count();
            if (!on) snprintf(b, sizeof b, "Not connected");
            else if (st == SV_BUSY) snprintf(b, sizeof b, songs ? "%u songs so far..." : "Asking for its songs...", songs);
            else if (st == SV_FINE) snprintf(b, sizeof b, "Connected" DOT "%u %s", songs, songs == 1 ? "song" : "songs");
            else snprintf(b, sizeof b, "%s", st == SV_NO_WIFI ? "Waits for the Wi-Fi" : st == SV_NO_ANSWER ? "No answer: tries again" : st == SV_WRONG_LOGIN || st == SV_NO_TOKEN ? "Wants another login" : st == SV_NO_MEMORY ? "Too many songs: not all fit" : "Something else answers");
            ui_label(m.about[row], b);
            ui_label(m.get_l[row], on ? "DISCONNECT" : "CONNECT");
            up_lit(m.get[row], m.get_l[row], on);
            return;
        }
        if (is == ANOTHER || !sv_found(is, &s_f)) {
            lv_obj_set_hidden(m.get[row], true);
            lv_obj_set_width(m.about[row], 440);
            ui_label(m.name[row], LV_SYMBOL_PLUS "  Another address");
            ui_label(m.about[row], "For one that doesn't announce itself");
            return;
        }
        ui_label(m.name[row], s_f.name);
        ui_label(m.about[row], s_f.where);
        ui_label(m.get_l[row], "CONNECT");
        up_lit(m.get[row], m.get_l[row], false);
    } else if (m.see == SEE_ALBUMS) {
        if (!sv_album((int)i, &s_a)) { lv_obj_set_hidden(m.get[row], true); return; }
        ui_label(m.name[row], s_a.name[0] ? s_a.name : "No name");
        if (s_a.song[0]) k = snprintf(b, sizeof b, "has \"%s\"" DOT, s_a.song);
        k += snprintf(b + k, sizeof b - (size_t)k, "%s", s_a.artist[0] ? s_a.artist : s_a.list ? "Playlist" : "Unknown artist");
        if (s_a.songs) k += snprintf(b + k, sizeof b - (size_t)k, DOT "%u %s", s_a.songs, s_a.songs == 1 ? "song" : "songs");
        if (s_a.year) snprintf(b + k, sizeof b - (size_t)k, DOT "%u", s_a.year);
        ui_label(m.about[row], b);
        get_button(row, sv_get_state(&s_a, NULL), false);
    } else {
        bool here;
        if (!sv_song((int)i, &s_s, &here)) { lv_obj_set_hidden(m.get[row], true); return; }
        if (m.open.list) k = snprintf(b, sizeof b, "%u.  ", (unsigned)i + 1); else if (s_s.track) k = snprintf(b, sizeof b, "%u.  ", s_s.track);
        snprintf(b + k, sizeof b - (size_t)k, "%s", s_s.title);
        ui_label(m.name[row], b);
        k = snprintf(b, sizeof b, "%u:%02u", (unsigned)(s_s.seconds / 60), (unsigned)(s_s.seconds % 60));
        for (char *c = s_s.suffix; *c; c++) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
        if (s_s.suffix[0]) k += snprintf(b + k, sizeof b - (size_t)k, DOT "%s", s_s.suffix);
        if (s_s.size) k += snprintf(b + k, sizeof b - (size_t)k, DOT "%.1f MB", (double)s_s.size / 1e6);
        if (s_s.artist[0] && strcmp(s_s.artist, m.open.artist)) snprintf(b + k, sizeof b - (size_t)k, DOT "%s", s_s.artist);
        ui_label(m.about[row], b);
        get_button(row, sv_get_state(&m.open, s_s.id), here);
    }
}

/* ---- what is being copied, or how it went ---- */
static bool copying(void)
{
    static const char *const bad[] = { [GET_FINE] = "", [GET_NO_WIFI] = "no Wi-Fi", [GET_NO_ANSWER] = "the server stopped answering", [GET_LOGIN] = "the server wants another login",
                                       [GET_CARD] = "the card can't be written", [GET_FULL] = "the card is full", [GET_NOT_GIVEN] = "the server didn't give them in a form the deck plays" };
    get_info_t g;
    char b[220];
    int k;
    sv_get_info(&g);
    const bool show = g.busy || ((g.got || g.had || g.failed) && !m.told);
    lv_obj_set_hidden(m.copy, !show);
    if (!show) return false;
    if (g.busy) {
        k = g.of > 1 ? snprintf(b, sizeof b, "%u of %u:  %s", g.no, g.of, g.title) : snprintf(b, sizeof b, "%s", g.title);
        ui_label(m.copy_l, b);
        k = snprintf(b, sizeof b, "%s", g.hold == GET_HOLD_REC ? "Waits until the recording is over" : g.hold == GET_HOLD_PLAY ? "Makes way for the music" : g.hold == GET_HOLD_WIFI ? "Waits for the Wi-Fi" : "Copying");
        if (g.waiting) snprintf(b + k, sizeof b - (size_t)k, DOT "%u more after this", g.waiting);
    } else {
        k = snprintf(b, sizeof b, "%u %s copied", g.got, g.got == 1 ? "song" : "songs");
        if (g.had) k += snprintf(b + k, sizeof b - (size_t)k, ", %u already here", g.had);
        if (g.failed) snprintf(b + k, sizeof b - (size_t)k, ", %u failed", g.failed);
        ui_label(m.copy_l, b);
        snprintf(b, sizeof b, "%s%s", g.failed ? "Why: " : "In the library now", g.failed ? bad[g.trouble] : "");
    }
    ui_label(m.copy_what, b);
    lv_obj_set_hidden(m.bar, !g.busy);
    lv_obj_set_width(m.bar, 464 * g.permille / 1000 + 1);
    ui_label(m.stop_l, g.busy ? "STOP" : "OK");
    return true;
}

static void show(void)
{
    char name[64], b[200];
    const bool use = sv_server(name, sizeof name, NULL);
    const sv_ask_t about = m.see == SEE_SERVERS ? m.trying ? SV_LOGIN : SV_FIND : m.see == SEE_ALBUMS ? SV_ALBUMS : SV_SONGS;
    const sv_state_t st = sv_state(about);
    const bool yet = no_wifi_yet(), busy = st == SV_BUSY, bad = !busy && st != SV_FINE;
    int rows = 0;
    if (m.see == SEE_SERVERS) server_at(0, &rows);
    const int have = m.see == SEE_SERVERS ? rows : m.see == SEE_ALBUMS ? sv_album_count() : sv_song_count();

    ui_label(m.back_l, m.see == SEE_SONGS ? LV_SYMBOL_LEFT "  ALBUMS" : m.see == SEE_ALBUMS ? LV_SYMBOL_LEFT "  SERVERS" : LV_SYMBOL_LEFT "  BACK");
    for (int i = 0; i < 3; i++) { lv_obj_set_hidden(m.tab[i], m.see != SEE_ALBUMS); up_lit(m.tab[i], m.tab_l[i], i == (m.what < SV_SORTS ? 0 : m.what == SV_PLAYLISTS ? 1 : 2)); }
    lv_obj_set_width(m.sub, m.see == SEE_ALBUMS && m.what < SV_SORTS ? 304 : 324);
    lv_obj_set_hidden(m.sort, m.see != SEE_ALBUMS || m.what >= SV_SORTS);
    lv_obj_set_hidden(m.other, m.see == SEE_ALBUMS || (m.see == SEE_SERVERS && !use));
    if (m.see == SEE_SERVERS) {
        ui_label(m.head, m.trying && busy ? "Connecting..." : sv_connected() ? "Connected" : "Not connected");
        lv_obj_set_width(m.sub, use ? 324 : 448);
        ui_label(m.sub, m.trying && bad ? why(st) : yet ? why(SV_NO_WIFI) : m.trying && busy ? m.name_new : sv_connected() ? "Its songs are in the library. Tap the server to copy some to the card." : "While one is connected its songs are in the library, and the Wi-Fi stays on.");
        ui_label(m.other_l, m.sure ? "SURE?" : "FORGET");
    } else if (m.see == SEE_ALBUMS) {
        if (m.what == SV_SEARCH) snprintf(b, sizeof b, "\"%s\" on %s", m.words, name); else snprintf(b, sizeof b, "%s", name);
        ui_label(m.head, b);
        static const char *const names[SV_SORTS] = { "NEWEST", "BY ARTIST", "BY TITLE", "MOST PLAYED", "LAST PLAYED", "STARRED", "RANDOM" };
        ui_label(m.sort_l, names[m.order]);
        if (!have) b[0] = 0;
        else if (m.what == SV_PLAYLISTS) snprintf(b, sizeof b, "%d %s", have, have == 1 ? "playlist" : "playlists");
        else if (have && busy) snprintf(b, sizeof b, "%d albums so far...", have);
        else if (have == SUB_ALBUMS) snprintf(b, sizeof b, "The first %d albums. SEARCH finds the others.", have);
        else if (have) snprintf(b, sizeof b, m.what == SV_NEWEST ? "The %d albums added last" : have == 1 ? "%d album" : "%d albums", have);
        else b[0] = 0;
        ui_label(m.sub, have && bad ? why(st) : b);
    } else {
        ui_label(m.head, m.open.name);
        snprintf(b, sizeof b, have ? "%s" DOT "%d %s" : "%s", m.open.artist, have, have == 1 ? "song" : "songs");
        ui_label(m.sub, b);
        const get_state_t g = sv_get_state(&m.open, NULL);
        ui_label(m.other_l, g == GET_WAITING ? "WAITING" : g == GET_RUNNING ? "COPYING" : g == GET_DONE ? LV_SYMBOL_OK "  HERE" : LV_SYMBOL_DOWNLOAD "  ALL");
    }
    lv_obj_set_style_text_color(m.sub, bad && (m.trying || have) && m.see != SEE_SERVERS ? C_RED : m.see == SEE_SERVERS && m.trying && bad ? C_RED : C_MUTED, 0);

    b[0] = 0;
    if (!have) snprintf(b, sizeof b, "%s", busy ? "Asking the server..." : bad ? why(yet ? SV_NO_WIFI : st) : m.what == SV_SEARCH && m.see == SEE_ALBUMS ? "Nothing found. Try fewer words." : "There is nothing here.");
    ui_label(m.say, b);
    lv_obj_set_hidden(m.say, !b[0]);
    const bool offline = yet || st == SV_NO_WIFI;
    lv_obj_set_hidden(m.wifi, !UI_WIFI || !offline || busy || (m.see != SEE_SERVERS && have));
    const int top = m.see == SEE_ALBUMS ? 162 : 118;
    const int h = UI_UP_H - top - (copying() ? 58 : 0);
    lv_obj_set_y(m.list.box, top);
    lv_obj_set_y(m.head, top - 64);
    lv_obj_set_y(m.sub, top - 40);
    lv_obj_set_y(m.sort, top - 62);
    lv_obj_set_height(m.list.box, h);
    lv_obj_set_hidden(m.list.box, !have);
    up_list_set(&m.list, (uint32_t)have);
}

static void find(void) { m.looked = lv_tick_get(); if (!no_wifi_yet()) sv_find(); }

static void to_servers(void) { m.see = SEE_SERVERS; m.sure = m.trying = false; find(); show(); up_list_to(&m.list, 0); }

static sv_list_t next_sort(sv_list_t k) { do k = (sv_list_t)((k + 1) % SV_SORTS); while (!sv_has(k)); return k; }

static void to_albums(sv_list_t what)
{
    if (!sv_has(what)) what = SV_BY_ARTIST;
    m.see = SEE_ALBUMS;
    m.what = what;
    if (what < SV_SORTS) m.order = what;
    m.from = 0;
    sv_ask_albums(what, m.words);
    show();
    up_list_to(&m.list, 0);
}

void ui_server_refresh(void)
{
    if (!m.over) return;
    if (m.trying && sv_state(SV_LOGIN) == SV_FINE) {
        m.trying = false;
        memset(&m.to, 0, sizeof m.to);
    }
    show();
}

/* ---- what is tapped ---- */
static void on_login(const char *user, const char *pass)
{
    if (!m.over) return;
    snprintf(m.to.user, sizeof m.to.user, "%s", user);
    snprintf(m.to.pass, sizeof m.to.pass, "%s", pass);
    m.trying = true;
    sv_login(m.name_new, &m.to);
    show();
}

static void log_in(void)
{
    sub_server_t before = { 0 };
    sv_tried(NULL, 0, &before);
    if (!before.url[0]) sv_server(NULL, 0, &before);
    ui_name_login(m.name_new, before.url[0] && !strcmp(before.url, m.to.url) ? before.user : "", on_login);
}

static void on_address(const char *text)
{
    if (!m.over || !text[0]) return;
    memset(&m.to, 0, sizeof m.to);
    if (!sub_address(m.to.url, sizeof m.to.url, text)) { ui_label(m.sub, "That isn't an address"); lv_obj_set_style_text_color(m.sub, C_RED, 0); return; }
    const char *host = strstr(m.to.url, "://") + 3;
    snprintf(m.name_new, sizeof m.name_new, "%.*s", (int)strcspn(host, ":/"), host);
    log_in();
}

static void on_words(const char *text)
{
    if (!m.over || !text[0]) return;
    snprintf(m.words, sizeof m.words, "%s", text);
    to_albums(SV_SEARCH);
}

static void on_wifi(lv_event_t *e) { (void)e; ui_wifi_open(lv_obj_get_parent(m.over), true); }

static void connect_it(void)
{
    sv_connect();
    show();
    if (no_wifi_yet()) on_wifi(NULL);
}

static void new_one(int found)
{
    if (!sv_found(found, &s_f) || !s_f.s.url[0]) return;
    m.to = s_f.s;
    snprintf(m.name_new, sizeof m.name_new, "%s", s_f.name);
    if (m.to.udn[0]) on_login("", ""); else log_in();
}

static void on_row(lv_event_t *e)
{
    const uint32_t i = m.list.at[(int)(intptr_t)lv_event_get_user_data(e)];
    if (i == UINT32_MAX) return;
    if (m.see == SEE_SERVERS) {
        const int is = server_at(i, NULL);
        if (is == THE_ONE) {
            if (!sv_connected()) { connect_it(); if (no_wifi_yet()) return; }
            to_albums(m.order);
        } else if (is == ANOTHER) { sub_server_t s = { 0 }; sv_tried(NULL, 0, &s); ui_name_server(s.url, on_address); }
        else new_one(is);
    } else if (m.see == SEE_ALBUMS && sv_album((int)i, &s_a)) {
        m.open = s_a;
        m.from = i;
        m.see = SEE_SONGS;
        sv_open(&s_a);
        show();
        up_list_to(&m.list, 0);
    }
}

static void get(const sub_album_t *a, const sub_song_t *s)
{
    m.told = false;
    if (!sv_get(a, s)) ui_label(m.sub, "The list is full: wait until some of it is copied");
}

static void on_get(lv_event_t *e)
{
    const uint32_t i = m.list.at[(int)(intptr_t)lv_event_get_user_data(e)];
    bool here;
    if (i == UINT32_MAX) return;
    if (m.see == SEE_SERVERS) {
        const int is = server_at(i, NULL);
        if (is >= 0) new_one(is);
        else if (is == THE_ONE && !sv_connected()) connect_it();
        else if (is == THE_ONE) { sv_disconnect(); show(); }
        return;
    }
    if (m.see == SEE_ALBUMS && sv_album((int)i, &s_a)) get(&s_a, NULL);
    if (m.see == SEE_SONGS && sv_song((int)i, &s_s, &here) && !here) get(&m.open, &s_s);
}

static void on_tab(lv_event_t *e)
{
    const int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k == 2) ui_name_album(m.words, on_words); else to_albums(k ? SV_PLAYLISTS : m.order);
}

static void on_sort(lv_event_t *e) { (void)e; to_albums(next_sort(m.order)); }

static void on_other(lv_event_t *e)
{
    (void)e;
    if (m.see == SEE_SONGS) get(&m.open, NULL);
    else if (!m.sure) { m.sure = true; show(); }
    else { m.sure = false; sv_forget(); to_servers(); }
}

static void on_stop(lv_event_t *e)
{
    (void)e;
    get_info_t g;
    sv_get_info(&g);
    if (g.busy) sv_get_stop();
    m.told = true;
    show();
}

void ui_server_close(void)
{
    if (!m.over) return;
    lv_timer_delete(m.timer);
    lv_obj_delete_async(m.over);
    memset(&m, 0, sizeof m);                 /* a password may be in it */
}

static void on_back(lv_event_t *e)
{
    (void)e;
    if (m.see == SEE_SONGS) { m.see = SEE_ALBUMS; show(); up_list_to(&m.list, m.from); return; }
    if (m.see == SEE_ALBUMS) { to_servers(); return; }
    ui_server_close();
}

static void on_timer(lv_timer_t *t)
{
    (void)t;
    if (ui_is_dark() || lv_screen_active() != lv_obj_get_parent(m.over)) return;
    const bool yet = no_wifi_yet();
    if (m.was_yet && !yet) { if (m.see == SEE_ALBUMS) sv_ask_albums(m.what, m.words); else if (m.see == SEE_SONGS) sv_open(&m.open); else find(); }      /* there is Wi-Fi now */
    if (m.was_yet != yet) { m.was_yet = yet; show(); }
    if (m.see == SEE_SERVERS && !m.trying && !ui_name_open() && sv_state(SV_FIND) != SV_BUSY && lv_tick_elaps(m.looked) > LOOK_MS) find();
}

void ui_server_open(lv_obj_t *screen)
{
    if (m.over) return;
    memset(&m, 0, sizeof m);
    m.over = up_box(screen, 0, 0, UI_UP_W, UI_UP_H, C_FACE, 0);
    lv_obj_set_clickable(m.over, true);                                 /* nothing gets through to what's behind */
    up_box(m.over, 0, 0, UI_UP_W, 48, C_BAR, 0);
    up_button(m.over, 8, 8, 108, 32, "", &m.back_l, on_back, NULL);
    up_text(m.over, 132, 12, 0, &lv_font_montserrat_20, C_TEXT, "MUSIC SERVERS");
    static const char *const tabs[] = { "ALBUMS", "PLAYLISTS", LV_SYMBOL_KEYBOARD "  SEARCH" };
    static const int16_t x[] = { 8, 164, 320 };
    for (int i = 0; i < 3; i++) m.tab[i] = up_button(m.over, x[i], 54, 152, 38, tabs[i], &m.tab_l[i], on_tab, (void *)(intptr_t)i);
    m.head = up_text(m.over, 16, 54, 304, &lv_font_montserrat_20, C_TEXT, "");
    m.sub = up_text(m.over, 16, 78, 324, &lv_font_montserrat_14, C_MUTED, "");
    lv_label_set_long_mode(m.sub, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(m.sub, 2 * lv_font_get_line_height(&lv_font_montserrat_14));
    m.other = up_button(m.over, 356, 58, 116, 40, "", &m.other_l, on_other, NULL);
    m.sort = up_button(m.over, 330, 100, 142, 40, "", &m.sort_l, on_sort, NULL);
    m.say = up_text(m.over, 24, 260, 432, &lv_font_montserrat_20, C_MUTED, "");
    lv_obj_set_style_text_align(m.say, LV_TEXT_ALIGN_CENTER, 0);
    up_list_init(&m.list, m.over, 8, 118, 464, UI_UP_H - 118, 56, fill);
    for (int i = 0; i < UL_ROWS; i++) {
        lv_obj_t *p = m.list.row[i];
        lv_obj_set_clickable(p, true);
        lv_obj_set_style_bg_color(p, lv_color_hex(0x2A2830), LV_STATE_PRESSED);
        lv_obj_add_event_cb(p, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        m.name[i] = up_text(p, 12, 4, 335, &lv_font_montserrat_20, C_TEXT, "");
        m.about[i] = up_text(p, 12, 29, 335, &lv_font_montserrat_14, C_MUTED, "");
        m.get[i] = up_button(p, 355, 5, 101, 40, "", &m.get_l[i], on_get, (void *)(intptr_t)i);
    }
    lv_label_set_long_mode(m.say, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(m.say, LV_SIZE_CONTENT);
    m.wifi = up_button(m.over, 150, 360, 180, 44, LV_SYMBOL_WIFI "  WI-FI", NULL, on_wifi, NULL);
    m.copy = up_box(m.over, 0, UI_UP_H - 56, UI_UP_W, 56, C_BAR, 0);
    m.bar = up_box(m.copy, 8, 0, 1, 3, C_AMBER, 0);
    m.copy_l = up_text(m.copy, 16, 7, 326, &lv_font_montserrat_20, C_TEXT, "");
    m.copy_what = up_text(m.copy, 16, 32, 326, &lv_font_montserrat_14, C_MUTED, "");
    m.stop = up_button(m.copy, 356, 9, 114, 38, "STOP", &m.stop_l, on_stop, NULL);
    m.was_yet = no_wifi_yet();
    m.timer = lv_timer_create(on_timer, 500, NULL);
    to_servers();
    if (m.was_yet) on_wifi(NULL);            /* over this: it is there when that closes */
}
#endif
