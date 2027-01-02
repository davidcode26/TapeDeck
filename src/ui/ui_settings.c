#include "ui/ui_width.h"
#include "ui/ui_settings.h"
#include "app/psram.h"
#include "ui/ui_find.h"
#include "work/listener.h"
#include "work/twins.h"
#include "work/slicer.h"
#include "ui/ui_about.h"
#include "app/called.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "ui/ui_history.h"
#include "ui/ui_wifi.h"
#include "ui/ui_zone.h"
#include "ui/ui_group.h"
#include "ui/ui_server.h"
#include "server/server.h"
#include "ui/ui_devices.h"
#include "net/net_wifi.h"
#include "net/group.h"
#include "app/clock.h"
#include "app/app_state.h"
#include "app/update.h"
#include <stdio.h>
#include <string.h>

#define C_FACE   lv_color_hex(0x1A191D)
#define C_BAR    lv_color_hex(0x242328)
#define C_ROW    lv_color_hex(0x141317)
#define C_LINE   lv_color_hex(0x34333A)
#define C_TEXT   lv_color_hex(0xE9E4DA)
#define C_MUTED  lv_color_hex(0xA8A4AE)
#define C_AMBER  lv_color_hex(0xFFB547)
#define C_AMBER3 lv_color_hex(0xB98535)
#define C_DYMO   lv_color_hex(0x15151A)

#define C_NOTE     lv_color_hex(0xF7F1E1)      /* a paper note, as in the history */
#define C_NOTE_INK lv_color_hex(0x2B2A33)

typedef struct {
    const char  *group;                 /* non-NULL: a Dymo-tape header above this row */
    const char  *name;
    td_setting_t which;
    int          n;                     /* number of choices */
    const char  *names[6];
    int32_t      values[6];
} item_t;

#define ROW  62                         /* a row, and what a group's name takes */
#define HEAD 46

#define ERASE ((td_setting_t)0xFF)      /* no setting: asks, then erases */

/* choices in display order; the value sent is values[i] */
static const item_t k_items[] = {
#ifdef TD_STORE                             /* only the library, with its radio: nothing to record with, no music server, no history to look at */
    { "SYNC", "Tape Deck group", TD_SET_GROUP, 0, { 0 }, { 0 } },
#elif defined(TD_FEW_SETTINGS)              /* the boards: the group, Wi-Fi and the clock. What is played is always written down */
    { "NETWORK", "Wi-Fi", TD_SET_WIFI, 0, { 0 }, { 0 } },    /* which one: also reached over the one the deck makes itself when it finds none */
    { "CONNECTIONS", "Tape Deck group", TD_SET_GROUP, 0, { 0 }, { 0 } },
    { "CLOCK", "Clock", TD_SET_CLOCK, 0, { 0 }, { 0 } },
    { NULL, "Time zone", TD_SET_ZONE, 0, { 0 }, { 0 } },
#else
    { "RECORDING", "Microphones start the tape", TD_SET_PREREC, 2, { "When I press PAUSE", "5 s before PAUSE" }, { 0, 5 } },
    { NULL, "Split on track change", TD_SET_AUTO_SPLIT, 2, { "Off", "On" }, { 0, 1 } },
    { NULL, "Keep partial songs", TD_SET_KEEP_PARTIAL, 2, { "Off", "On" }, { 0, 1 } },
    { "PLAYING", "Karaoke voice", TD_SET_SING_LEVEL, 4, { "Soft", "Normal", "Loud", "Very loud" }, { 35, 50, 70, 100 } },
    { NULL, "Reverb on the voice", TD_SET_SING_ECHO, 2, { "Off", "On" }, { 0, 1 } },
    { NULL, "REC lamp on the board LED", TD_SET_LED_MIRROR, 2, { "Off", "On" }, { 0, 1 } },
#ifndef TD_NET                              /* the apps use the network that is there */
    { "NETWORK", "Wi-Fi", TD_SET_WIFI, 0, { 0 }, { 0 } },
#endif
    { "CONNECTIONS", "Phones and speakers", TD_SET_DEVICES, 0, { 0 }, { 0 } },
    { NULL, "Music server", TD_SET_SERVER, 0, { 0 }, { 0 } },
    { NULL, "Tape Deck group", TD_SET_GROUP, 0, { 0 }, { 0 } },
    { NULL, "Only my group can play my songs", TD_SET_GROUP_ONLY, 2, { "Off", "On" }, { 0, 1 } },
    { NULL, "Keep the server songs I play", TD_SET_KEEP_SERVED, 2, { "Off", "On" }, { 0, 1 } },
    { "HISTORY", "Write down what I listen to", TD_SET_HISTORY, 2, { "Off", "On" }, { 0, 1 } },
    { NULL, "Clock", TD_SET_CLOCK, 0, { 0 }, { 0 } },
    { NULL, "Time zone", TD_SET_ZONE, 0, { 0 }, { 0 } },
    { NULL, "Erase all history", ERASE, 0, { 0 }, { 0 } },
#endif
};
#define N_ITEMS (sizeof k_items / sizeof k_items[0])

static struct {
    lv_obj_t *scr, *list;
    lv_obj_t *val[N_ITEMS];
    lv_obj_t *storage, *about;
    lv_obj_t *net, *mode[3], *mode_l[3];         /* the network it is on; the Wi-Fi's switch, as net_mode_t */
#ifdef TD_BACKUP
    lv_obj_t *backup, *backup_l;
#endif
    lv_obj_t *ask;                      /* "Erase all history?" */
    lv_obj_t *forget_l; bool forget_sure;       /* the key that forgets every Wi-Fi network: asked once */
    lv_obj_t *up_btn, *up_l, *up_say;
    lv_obj_t *up, *up_head, *up_text, *up_yes, *up_no;       /* new firmware: install it? */
} s;

static int32_t current(td_setting_t w)
{
    const deck_settings_t *c = app_settings();
    switch (w) {
    case TD_SET_AUTO_SPLIT:     return c->auto_split_tracks;
    case TD_SET_KEEP_PARTIAL:   return c->keep_partial_tracks;
    case TD_SET_SHUFFLE:        return c->shuffle;
    case TD_SET_REPEAT:         return c->repeat;
    case TD_SET_LED_MIRROR:     return c->led_mirror;
    case TD_SET_HISTORY:        return c->history;
    case TD_SET_PREREC:         return c->prerec_s;
    case TD_SET_SING_LEVEL:     return c->sing_level;
    case TD_SET_SING_ECHO:      return c->sing_echo;
    case TD_SET_KEEP_SERVED:    return c->keep_served;
    case TD_SET_GROUP_ONLY:     return !c->others_play;
    default:                    break;
    }
    return 0;
}

static int index_of(const item_t *it)
{
    int32_t v = current(it->which);
    for (int i = 0; i < it->n; i++) if (it->values[i] == v) return i;
    return -1;
}

static void on_item(lv_event_t *e)
{
    const item_t *it = lv_event_get_user_data(e);
    if (it->which == TD_SET_CLOCK) { ui_clock_open(s.scr); return; }
    if (it->which == TD_SET_ZONE) { ui_zone_open(s.scr); return; }
    if (it->which == TD_SET_GROUP) { ui_group_open(s.scr); return; }
    if (it->which == TD_SET_DEVICES) { ui_devices_open(s.scr); return; }
    if (it->which == TD_SET_WIFI) { ui_wifi_open(s.scr, false); return; }
    if (it->which == TD_SET_SERVER) { ui_server_open(s.scr); return; }
    if (it->which == ERASE) { lv_obj_set_hidden(s.ask, false); return; }
    int i = index_of(it);
    td_setting_change_t c = { it->which, it->values[(i + 1) % it->n] };
    td_post(TD_EVT_UI_SETTING, &c, sizeof c);
}

static void on_keep(lv_event_t *e)    { (void)e; lv_obj_set_hidden(s.ask, true); }
static void on_erase(lv_event_t *e)   { on_keep(e); td_post(TD_EVT_UI_CLEAR_HISTORY, NULL, 0); }
static void on_back(lv_event_t *e)    { (void)e; td_post(TD_EVT_UI_DECK, NULL, 0); }
#if !defined(TD_STORE) && !defined(TD_NO_WORKBENCH)
static void on_bench(lv_event_t *e)   { (void)e; td_post(TD_EVT_UI_WORKBENCH, NULL, 0); }
#endif
#ifdef TD_ABOUT                         /* in the apps: opens the project's page */
void TD_ABOUT(void);
#ifdef TD_GUIDE
void TD_GUIDE(void);
#else
#define TD_GUIDE NULL
#endif
static void on_about(lv_event_t *e)   { (void)e; ui_about_open(s.scr, TD_ABOUT, TD_GUIDE); }
#endif
#ifdef TD_FEW_SETTINGS
/* every saved Wi-Fi network at once: a board that can join none then makes its own, and there a list of networks has nothing in it to forget one by one */
static void on_forget_nets(lv_event_t *e)
{
    (void)e;
    if (!s.forget_sure) { s.forget_sure = true; ui_label(s.forget_l, "SURE? TAP ONCE MORE"); return; }
    s.forget_sure = false;
    net_forget_all();
    ui_label(s.forget_l, net_known() ? LV_SYMBOL_TRASH "  FORGET WI-FI NETWORKS" : "NO NETWORK IS SAVED NOW");
}
#endif
#ifdef TD_BACKUP                            /* a device whose system makes backups of what is on it */
bool TD_BACKUP(void);
void TD_BACKUP_SET(bool in);
static void backup_says(void)
{
    const bool in = TD_BACKUP();
    ui_label(s.backup, in ? "Backups of this device have\nall your songs in them" : "Backups have only your recordings,\nnone of your other songs");
    ui_label(s.backup_l, in ? LV_SYMBOL_CLOSE "  LEAVE SONGS OUT OF BACKUPS" : LV_SYMBOL_SAVE "  PUT SONGS IN BACKUPS");
}
static void on_backup(lv_event_t *e) { (void)e; TD_BACKUP_SET(!TD_BACKUP()); backup_says(); }
#endif
static void on_rebuild(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_REBUILD_LIBRARY, NULL, 0); }
#ifdef TD_MUSIC                             /* a device that has a folder of music of its own, and can play from there */
bool TD_MUSIC(void);
void TD_MUSIC_SET(bool on);
static void music_says(lv_timer_t *t) { ui_label(lv_timer_get_user_data(t), TD_MUSIC() ? LV_SYMBOL_CLOSE "  LEAVE THE PHONE'S MUSIC OUT" : LV_SYMBOL_AUDIO "  PLAY THE PHONE'S MUSIC"); }
static void on_music(lv_event_t *e) { (void)e; TD_MUSIC_SET(!TD_MUSIC()); }
#endif
#ifdef TD_IMPORT                            /* a device that has other places with songs: it asks which folder, and copies it here */
void TD_IMPORT(void);
bool TD_IMPORTING(void);
/* The button stops one that goes on, also one that went on by itself when the app was opened: so it says which of the two it does */
static void import_says(lv_timer_t *t) { ui_label(lv_timer_get_user_data(t), TD_IMPORTING() ? LV_SYMBOL_STOP "  STOP THE IMPORT" : LV_SYMBOL_DOWNLOAD "  IMPORT A FOLDER"); }
static void on_import(lv_event_t *e) { (void)e; TD_IMPORT(); }
#ifdef TD_IMPORT_FILES                      /* single ones, too: not every place there lets one pick a folder */
void TD_IMPORT_FILES(void);
static void on_import_files(lv_event_t *e) { (void)e; TD_IMPORT_FILES(); }
static void files_says(lv_timer_t *t) { lv_obj_set_hidden(lv_obj_get_parent(lv_timer_get_user_data(t)), TD_IMPORTING()); }
#endif
#endif

#if !defined(TD_NET) && !defined(TD_STORE)
#define NETWORK 1                           /* a board: the apps have their device's */
/* The names other devices find this one's address by: as src/board/headless.c and net/group_find.c say them */
static void names(char *b, size_t cap)
{
#ifdef TD_HEADLESS
    snprintf(b, cap, "tapedeck-%s.local, tapedeck.local", deck_digits());
#else
    uint8_t key[SEAL_KEY];
    char me[40];
    if (group_key(key, me)) snprintf(b, cap, "%s.local", me);
    else snprintf(b, cap, "No Bonjour name without a group");
#endif
}
static void network(void)
{
    static net_info_t n IN_PSRAM;
    char b[200], name[64], ssid[NET_SSID];
    net_info(&n);
    ui_wifi_plain(ssid, n.ssid);
    names(name, sizeof name);
    if (n.state != NET_ONLINE) snprintf(b, sizeof b, "Inactive%s%s", n.wired ? ": the cable gives no address yet" : n.state == NET_JOINING ? ": joining " : "", !n.wired && n.state == NET_JOINING ? ssid : "");
    else snprintf(b, sizeof b, "%s%s\n%s\n%s", n.wired ? "Ethernet" : n.own ? "WiFi AP: " : "WiFi: ", n.wired ? "" : ssid, n.ip, name);
    ui_label(s.net, b);
#ifdef TD_HEADLESS
    ui_label(s.mode_l[0], "WiFi mode: Always");
#else
    for (int i = 0; i < 3; i++) up_lit(s.mode[i], s.mode_l[i], n.mode == (net_mode_t)i);
#endif
}
#ifndef TD_HEADLESS
static void on_mode(lv_event_t *e)
{
    td_wifi_req_t r = { .what = (int)(intptr_t)lv_event_get_user_data(e) };      /* TD_WIFI_PROHIBIT and so on are as net_mode_t */
    td_post(TD_EVT_UI_WIFI, &r, sizeof r);
}
#endif
#endif

void ui_settings_refresh(void)
{
    if (!s.scr) return;
#ifdef NETWORK
    network();
#endif
    for (size_t k = 0; k < N_ITEMS; k++) {
        int i = index_of(&k_items[k]);
        char b[40], server[22];
        if (k_items[k].which == TD_SET_CLOCK) clock_text(b, sizeof b);
        else if (k_items[k].which == TD_SET_GROUP) snprintf(b, sizeof b, "%s " LV_SYMBOL_RIGHT, ui_group_line());
        else if (k_items[k].which == TD_SET_ZONE) snprintf(b, sizeof b, "%s " LV_SYMBOL_RIGHT, clock_picked() ? clock_picked()->name : "Pick one");
        else if (k_items[k].which == TD_SET_WIFI) {
            static net_info_t net IN_PSRAM;
            net_info(&net);
            snprintf(b, sizeof b, "%s " LV_SYMBOL_RIGHT, net.wired ? "Off: cable" : net.mode == NET_PROHIBIT ? "Prohibited" : "Pick a network");
        }
        else if (k_items[k].which == TD_SET_SERVER) snprintf(b, sizeof b, "%s " LV_SYMBOL_RIGHT, !sv_server(server, sizeof server, NULL) ? "Stream or copy from it" : sv_connected() ? "Connected" : "Not connected");
        else if (k_items[k].which == TD_SET_DEVICES) snprintf(b, sizeof b, "Known to the deck " LV_SYMBOL_RIGHT);
        else if (k_items[k].which == ERASE) snprintf(b, sizeof b, "Every page " LV_SYMBOL_RIGHT);
        else if (i >= 0) snprintf(b, sizeof b, "%s", k_items[k].names[i]);
        else snprintf(b, sizeof b, "%ld", (long)current(k_items[k].which));
        ui_label(s.val[k], b);
    }
}

void ui_settings_set_info(const char *storage, const char *about)
{
    if (!s.scr) return;
    if (storage) ui_label(s.storage, storage);
    if (about) ui_label(s.about, about);
}

static lv_obj_t *txt(lv_obj_t *p, int x, int y, int w, const lv_font_t *f, lv_color_t c, const char *t)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_pos(l, x, y);
    if (w) { lv_obj_set_width(l, w); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP); }
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    ui_label(l, t);
    return l;
}

/* embossed label-maker tape: white caps on black, slightly tilted */
static void dymo(lv_obj_t *p, int y, const char *t)
{
    lv_obj_t *tape = lv_obj_create(p);
    lv_obj_remove_style_all(tape);
    lv_obj_set_pos(tape, 8, y);
    lv_obj_set_size(tape, LV_SIZE_CONTENT, 34);
    lv_obj_set_style_bg_color(tape, C_DYMO, 0);
    lv_obj_set_style_bg_opa(tape, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(tape, 12, 0);
    lv_obj_set_style_radius(tape, 2, 0);
    lv_obj_set_style_border_width(tape, 1, 0);
    lv_obj_set_style_border_color(tape, lv_color_hex(0x2A2A31), 0);
    lv_obj_set_style_transform_rotation(tape, -8, 0);         /* 0.8°, stuck on by hand */
    lv_obj_t *l = txt(tape, 0, 0, 0, &lv_font_montserrat_20, lv_color_hex(0xF4F4F4), t);
    lv_obj_set_style_text_letter_space(l, 3, 0);
    lv_obj_center(l);
}

static lv_obj_t *answer(lv_obj_t *note, int x, lv_color_t c, const char *t, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_button_create(note);
    lv_obj_set_pos(b, x, 134);
    lv_obj_set_size(b, 178, 46);
    lv_obj_set_style_bg_color(b, c, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_center(txt(b, 0, 0, 0, &lv_font_montserrat_20, C_NOTE, t));
    return b;
}

/* a paper note over the dimmed page */
static lv_obj_t *paper(lv_obj_t **over, const char *head, const char *text, lv_obj_t **head_l, lv_obj_t **text_l)
{
    *over = lv_obj_create(s.scr);
    lv_obj_remove_style_all(*over);
    lv_obj_set_size(*over, UI_UP_W, UI_UP_H);
    lv_obj_set_style_bg_color(*over, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(*over, LV_OPA_60, 0);
    lv_obj_set_clickable(*over, true);
    lv_obj_t *note = lv_obj_create(*over);
    lv_obj_remove_style_all(note);
    lv_obj_set_size(note, 420, 200);
    lv_obj_center(note);
    lv_obj_set_style_bg_color(note, C_NOTE, 0);
    lv_obj_set_style_bg_opa(note, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(note, 4, 0);
    lv_obj_set_scrollable(note, false);
    lv_obj_t *h = txt(note, 20, 24, 380, &lv_font_montserrat_28, C_NOTE_INK, head), *t = txt(note, 20, 68, 380, &lv_font_montserrat_14, lv_color_hex(0x5E5747), text);
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    if (head_l) *head_l = h;
    if (text_l) *text_l = t;
    lv_obj_set_hidden(*over, true);
    return note;
}

static void build_ask(void)
{
    lv_obj_t *note = paper(&s.ask, "Erase all history?", "Every page, for every year. This can't be undone.\nYour songs and tapes stay.", NULL, NULL);
    answer(note, 24, C_NOTE_INK, "KEEP IT", on_keep);
    answer(note, 218, lv_color_hex(0xB3231D), "ERASE", on_erase);
}

/* ---- new firmware ---- */
#if !defined(TD_STORE) && !defined(TD_NO_UPDATE)      /* nor on boards without https */
static void on_update(lv_event_t *e)
{
    (void)e;
    if (!net_on() || !net_known()) { ui_wifi_open(s.scr, true); return; }        /* first things first */
    td_post(TD_EVT_UI_UPDATE, &(bool){ false }, sizeof(bool));
}
#endif
static void on_later(lv_event_t *e)   { (void)e; lv_obj_set_hidden(s.up, true); }
static void on_install(lv_event_t *e) { (void)e; lv_obj_set_hidden(s.up, true); td_post(TD_EVT_UI_UPDATE, &(bool){ true }, sizeof(bool)); }

static void build_update(void)
{
    lv_obj_t *note = paper(&s.up, "", "", &s.up_head, &s.up_text);
    s.up_no = answer(note, 24, C_NOTE_INK, "NOT NOW", on_later);
    s.up_yes = answer(note, 218, C_NOTE_INK, "INSTALL", on_install);
}

void ui_settings_update(const char *why_not)
{
    static const char *const trouble[] = {
        [UP_FINE] = "", [UP_NO_WIFI] = "No Wi-Fi connection", [UP_NO_ANSWER] = "Couldn't get it from GitHub. Try again", [UP_NOT_OURS] = "GitHub has nothing for this board",
        [UP_DAMAGED] = "It arrived damaged. Try again", [UP_FLASH] = "Couldn't store it. The deck stays as it was", [UP_NO_MEMORY] = "Not enough memory. Restart the deck and try again" };
    if (!s.scr || !s.up_btn) return;
    up_info_t i;
    char b[200];
    update_info(&i);
    ui_label(s.up_l, i.state == UP_CHECKING ? "CHECKING…" : LV_SYMBOL_DOWNLOAD "  CHECK FOR UPDATE");
    lv_obj_set_state(s.up_btn, LV_STATE_DISABLED, i.state == UP_CHECKING);
    ui_label(s.up_say, why_not ? why_not : i.state == UP_NEWEST ? "This is the newest" : i.state == UP_FAILED ? trouble[i.trouble] : "");
    const bool ask = i.state == UP_THERE && !why_not, goes = i.state == UP_INSTALLING || i.state == UP_READY;
    lv_obj_set_hidden(s.up, !ask && !goes);                  /* it lies over the whole screen: nothing else can be touched */
    ui_find_rest(goes);
    lv_obj_set_hidden(s.up_yes, goes);
    lv_obj_set_hidden(s.up_no, goes);
    if (ask) {
        ui_label(s.up_head, "Install new firmware?");
        snprintf(b, sizeof b, "New: %s\nNow: %s\n%s", i.version, update_version(), i.again ? "This one didn't start last time." : "The deck restarts. Songs and settings stay.");
        ui_label(s.up_text, b);
    } else if (goes) {
        if (i.state == UP_READY) snprintf(b, sizeof b, "Restarting…");
        else snprintf(b, sizeof b, "Installing: %u %%", i.permille / 10u);
        ui_label(s.up_head, b);
        ui_label(s.up_text, "If the power goes now, nothing is lost:\nthe deck keeps the firmware it has.");
    }
}

/* below a text in the list */
static lv_obj_t *frame_button(int y, lv_event_cb_t cb, lv_obj_t **label)
{
    lv_obj_t *b = lv_button_create(s.list);
    lv_obj_set_pos(b, 8, y);
    lv_obj_set_size(b, 464, 50);
    lv_obj_set_style_bg_color(b, C_FACE, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, C_AMBER3, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    *label = txt(b, 0, 0, 0, &lv_font_montserrat_20, C_AMBER, "");
    lv_obj_center(*label);
    return b;
}

/* What the workbench does with the library when it has nothing else to do, and how far it is: first the prints (AudioPrints),
 * then what each song sounds like (CLAP) */
#ifndef TD_NO_PRINTS                        /* the boards make none and listen to none (src/CMakeLists.txt): nothing to show */
static lv_obj_t *s_doing, *s_done_bar, *s_done_all;
static void doing(lv_timer_t *t)
{
    (void)t;
    uint32_t done = 0, all = 0;
    const char *what = "Making AudioPrints of your songs";
    bool known = slicer_count(&done, &all);
    if (known && done >= all) {
        uint32_t heard = 0, of = 0;
        if (listener_count(&heard, &of)) {
            static char with[120];
            const uint32_t min = (listener_eta() + 59) / 60;
            what = "Listening to how your songs sound (CLAP)"; done = heard; all = of;
            if (min && done < all) {                         /* it only goes on while the device is plugged in */
                const uint32_t n = min < 90 ? min : min < 48 * 60 ? (min + 30) / 60 : (min + 12 * 60) / (24 * 60);
                snprintf(with, sizeof with, "%s\nAbout %u %s%s left, plugged in", what, (unsigned)n, min < 90 ? "minute" : min < 48 * 60 ? "hour" : "day", n == 1 ? "" : "s");
                what = with;
            }
        }
    }
    if (known && done >= all && twins_count(&done, &all)) what = "Looking for copies among your songs";
    if (!known || !all) { what = "Looking at your library"; done = 0; all = 1; }
    else if (done >= all) what = "All songs are done";
    ui_label(s_doing, what);
    lv_obj_update_layout(s_doing);                           /* the bar goes below the words, which may take two lines */
    const int below = lv_obj_get_y(s_doing) + lv_obj_get_height(s_doing) + 8;
    lv_obj_set_y(s_done_all, below);
    lv_obj_set_y(s_done_bar, below);
    lv_obj_set_width(s_done_bar, done >= all ? 432 : done ? 4 + (int)((uint64_t)428 * done / all) : 0);
}
#endif

lv_obj_t *ui_settings_create(void)
{
    s.scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s.scr, C_FACE, 0);
    lv_obj_set_scrollable(s.scr, false);

    lv_obj_t *bar = lv_obj_create(s.scr);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, UI_UP_W, 48);
    lv_obj_set_style_bg_color(bar, C_BAR, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_t *back = lv_button_create(bar);
    lv_obj_set_pos(back, 8, 8);
    lv_obj_set_size(back, 90, 32);
    lv_obj_set_style_bg_color(back, C_FACE, 0);
    lv_obj_set_style_border_width(back, 1, 0);
    lv_obj_set_style_border_color(back, C_AMBER3, 0);
    lv_obj_set_style_shadow_width(back, 0, 0);
    lv_obj_add_event_cb(back, on_back, LV_EVENT_CLICKED, NULL);
#if defined(TD_STORE) || defined(TD_NO_DECK)
    lv_obj_center(txt(back, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, "LIBRARY"));
#else
    { lv_obj_t *l = txt(back, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, "DECK"); lv_obj_center(l); up_tape_icon(back, l); }
#endif
    txt(bar, 108, 12, 0, &lv_font_montserrat_20, C_TEXT, "SETTINGS");

#if !defined(TD_STORE) && !defined(TD_NO_WORKBENCH)       /* the boards have no workbench (src/CMakeLists.txt) */
    lv_obj_t *wb = lv_button_create(bar);
    lv_obj_set_pos(wb, 290, 8);
    lv_obj_set_size(wb, 146, 32);
    lv_obj_set_style_bg_color(wb, C_FACE, 0);
    lv_obj_set_style_border_width(wb, 1, 0);
    lv_obj_set_style_border_color(wb, C_AMBER3, 0);
    lv_obj_set_style_shadow_width(wb, 0, 0);
    lv_obj_add_event_cb(wb, on_bench, LV_EVENT_CLICKED, NULL);
    lv_obj_center(txt(wb, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_EDIT "  WORKBENCH"));
#endif
#ifdef TD_ABOUT
    lv_obj_t *ab = up_button(bar, 212, 8, 72, 32, "ABOUT", NULL, on_about, NULL);
    lv_obj_set_style_radius(ab, lv_obj_get_style_radius(back, 0), 0);
#endif

    s.list = lv_obj_create(s.scr);
    lv_obj_remove_style_all(s.list);
    lv_obj_set_pos(s.list, 0, 48);
    lv_obj_set_size(s.list, UI_UP_W, UI_UP_H - 48);
    lv_obj_set_scroll_dir(s.list, LV_DIR_VER);

    int y = 10;
    if (*deck_digits()) {                                    /* not an app */
        dymo(s.list, y, "THIS TAPE DECK"); y += HEAD;
        txt(s.list, 24, y, 432, &lv_font_montserrat_20, C_TEXT, deck_called());
        y += 28;
        txt(s.list, 24, y, 432, &lv_font_montserrat_20, C_MUTED, "On the network and over Bluetooth");
        y += 44;
    }
#ifndef TD_NO_PRINTS
    dymo(s.list, y, "WORK ON THE LIBRARY"); y += HEAD;
    s_doing = txt(s.list, 24, y, 432, &lv_font_montserrat_20, C_TEXT, "");
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = lv_obj_create(s.list);
        lv_obj_remove_style_all(b);
        lv_obj_set_pos(b, 24, y + 34);
        lv_obj_set_size(b, i ? 0 : 432, 12);
        lv_obj_set_style_bg_color(b, i ? C_AMBER : C_LINE, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(b, 4, 0);
        if (i) s_done_bar = b; else s_done_all = b;
    }
    doing(NULL);
    lv_timer_create(doing, 1000, NULL);
    y += 92;                                                 /* room for two lines and the bar */
#endif
    for (size_t k = 0; k < N_ITEMS; k++) {
        const item_t *it = &k_items[k];
        if (it->group) { if (k) y += 10; dymo(s.list, y, it->group); y += HEAD; }
#ifdef NETWORK
        if (it->which == TD_SET_WIFI) {
            s.net = txt(s.list, 24, y, 432, &lv_font_montserrat_20, C_TEXT, "");
            y += 3 * lv_font_get_line_height(&lv_font_montserrat_20) + 10;
#ifdef TD_HEADLESS                           /* nothing to switch: its page comes over the network */
            s.mode_l[0] = txt(s.list, 24, y, 432, &lv_font_montserrat_20, C_MUTED, "");
            y += 36;
#else
            static const char *const k[3] = { "PROHIBIT", "ALLOW", "ALWAYS" };
            for (int i = 0; i < 3; i++) s.mode[i] = up_button(s.list, 8 + i * 156, y, 152, 44, k[i], &s.mode_l[i], on_mode, (void *)(intptr_t)i);
            y += 54;
#endif
        }
#endif
        lv_obj_t *row = lv_obj_create(s.list);
        lv_obj_remove_style_all(row);
        lv_obj_set_pos(row, 8, y);
        lv_obj_set_size(row, 464, ROW);
        lv_obj_set_style_bg_color(row, C_ROW, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x2A2830), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_clickable(row, true);
        lv_obj_set_scrollable(row, false);
        lv_obj_add_event_cb(row, on_item, LV_EVENT_CLICKED, (void *)it);
        lv_obj_t *name = txt(row, 16, 7, 0, &lv_font_montserrat_20, C_TEXT, it->name);
        if (it->which == TD_SET_HISTORY) {              /* it listens for that: to what plays in the room, too (audio/ear.h) */
            lv_obj_t *mic = up_mic(row, C_AMBER, C_ROW);
            lv_obj_update_layout(name);
            lv_obj_align_to(mic, name, LV_ALIGN_OUT_RIGHT_MID, 10, 0);
        }
        s.val[k] = txt(row, 16, 33, 0, &lv_font_montserrat_20, C_AMBER, "");       /* below it: "Wed Nov 25 2026, 10:00 AM" has room there */
        lv_obj_set_width(s.val[k], 432);
        y += ROW + 6;
    }

    y += 10; dymo(s.list, y, "STORAGE"); y += HEAD;
    s.storage = txt(s.list, 24, y, 432, &lv_font_montserrat_20, C_MUTED, "");
    y += 80;
    lv_obj_t *rb_l;
    frame_button(y, on_rebuild, &rb_l);
    ui_label(rb_l, LV_SYMBOL_REFRESH "  REBUILD LIBRARY");
    y += 66;
#ifdef TD_BACKUP
    s.backup = txt(s.list, 24, y, 432, &lv_font_montserrat_20, C_MUTED, "");
    y += 56;
    frame_button(y, on_backup, &s.backup_l);
    backup_says();
    y += 66;
#endif
#ifdef TD_FEW_SETTINGS
    frame_button(y, on_forget_nets, &s.forget_l);
    s.forget_sure = false;
    ui_label(s.forget_l, LV_SYMBOL_TRASH "  FORGET WI-FI NETWORKS");
    y += 66;
#endif
#ifdef TD_MUSIC
    txt(s.list, 24, y, 432, &lv_font_montserrat_20, C_MUTED, "Songs in the phone's Music folder can\nplay from there, without being copied");
    y += 56;
    lv_obj_t *mu_l;
    frame_button(y, on_music, &mu_l);
    music_says(lv_timer_create(music_says, 500, mu_l));
    y += 66;
#endif
#ifdef TD_IMPORT
    txt(s.list, 24, y, 432, &lv_font_montserrat_20, C_MUTED, 
#ifdef TD_IMPORT_FILES
        "Copy songs here from the phone or\nOneDrive: a folder, or single songs"
#else
        "Copy a folder of songs from the Files app:\niCloud, OneDrive, Google Drive, a drive"
#endif
        );
    y += 56;
    lv_obj_t *im_l;
    frame_button(y, on_import, &im_l);
    import_says(lv_timer_create(import_says, 500, im_l));
    y += 66;
#ifdef TD_IMPORT_FILES
    lv_obj_t *if_l;
    frame_button(y, on_import_files, &if_l);
    ui_label(if_l, LV_SYMBOL_AUDIO "  IMPORT SONGS");
    files_says(lv_timer_create(files_says, 500, if_l));
    y += 66;
#endif
#endif
    dymo(s.list, y, "ABOUT"); y += HEAD;
    s.about = txt(s.list, 24, y, 432, &lv_font_montserrat_20, C_MUTED, "");
    y += 112;
#if !defined(TD_STORE) && !defined(TD_NO_UPDATE)      /* the store brings its own updates; boards without https get theirs over USB */
    s.up_btn = frame_button(y, on_update, &s.up_l);
    s.up_say = txt(s.list, 24, y + 60, 432, &lv_font_montserrat_20, C_AMBER, "");
    lv_obj_set_style_text_align(s.up_say, LV_TEXT_ALIGN_CENTER, 0);
    y += 120;
#endif
    lv_obj_t *pad = lv_obj_create(s.list);          /* scroll room below the last line */
    lv_obj_remove_style_all(pad);
    lv_obj_set_pos(pad, 0, y);
    lv_obj_set_size(pad, 1, 1);

    build_ask();
    build_update();
    ui_settings_update(NULL);
    ui_settings_refresh();
    return s.scr;
}
