#include "ui/ui_name.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include "lib/labels.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "net/net_brain.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define C_PAPER lv_color_hex(0xF2E8D0)
#define C_INK   lv_color_hex(0x1F2A5C)
#define C_PENCIL lv_color_hex(0x8A7C64)

static struct {
    lv_obj_t *over, *field[2], *picks, *pick[LABEL_PICKS], *pick_l[LABEL_PICKS], *keys;
    int       at;                            /* the field being filled in */
    char      was[2][TD_LABEL_NAME];         /* as they were shown when it opened */
    char      real[TD_LABEL_NAME];           /* the title with the letters the font hasn't got */
    td_label_t l;
    bool      wifi;                          /* a password: the last field; before it perhaps the network's name */
    char      ssid[33];
    lv_obj_t *say, *show_l, *save_l, *what[2];
    void    (*found)(const char *text);      /* words to search for */
    bool      kinds;                         /* … with kinds of music to pick from */
    void    (*login)(const char *user, const char *pass);     /* wifi is set as well: it has a secret */
} n;

bool ui_name_can(uint32_t id)
{
    static lib_track_t t;                    /* under the display lock */
    return id != LIB_NONE && library_get(id, &t) && t.ours;
}

/* a title the recorder made up: "2026-12-22 19.30.05", "Track 07" */
static bool made_up(const char *s)
{
    if (!strncmp(s, "Track ", 6)) return s[6] && !s[6 + strspn(s + 6, "0123456789")];
    static const char like[] = "0000-00-00 00.00.00";
    size_t i = 0;
    for (; like[i] && s[i]; i++) if (like[i] == '0' ? !isdigit((unsigned char)s[i]) : s[i] != like[i]) return false;
    return !like[i] && (!s[i] || s[i] == ' ');         /* perhaps with " (2)" */
}

static const char *const k_kinds[] = { "Rock", "Jazz", "Classical", "News", "Country", "Pop", "80s", "Blues", "Oldies", "Talk", "Electronic", "Folk" };
#define KINDS (sizeof k_kinds / sizeof *k_kinds < LABEL_PICKS ? sizeof k_kinds / sizeof *k_kinds : LABEL_PICKS)

static void show_picks(void)
{
    if (n.found && !n.kinds) { lv_obj_set_hidden(n.picks, true); return; }
    if (n.found) {
        for (uint32_t i = 0; i < LABEL_PICKS; i++) { lv_obj_set_hidden(n.pick[i], i >= KINDS); if (i < KINDS) ui_label(n.pick_l[i], k_kinds[i]); }
        return;
    }
    label_t p[LABEL_PICKS];
    const uint32_t m = labels_list(n.at ? LABEL_PLACE : LABEL_NAME, p);
    for (uint32_t i = 0; i < LABEL_PICKS; i++) {
        lv_obj_set_hidden(n.pick[i], i >= m);
        if (i < m) ui_label(n.pick_l[i], p[i].text);
    }
    lv_obj_scroll_to_x(n.picks, 0, LV_ANIM_OFF);
}

static void capital(void)                    /* a capital to begin with, small letters after that */
{
    const lv_keyboard_mode_t m = lv_keyboard_get_mode(n.keys);
    const size_t l = strlen(lv_textarea_get_text(n.field[n.at]));
    if (n.wifi || n.found) return;
    if (!l && m == LV_KEYBOARD_MODE_TEXT_LOWER) lv_keyboard_set_mode(n.keys, LV_KEYBOARD_MODE_TEXT_UPPER);
    if (l == 1 && m == LV_KEYBOARD_MODE_TEXT_UPPER) lv_keyboard_set_mode(n.keys, LV_KEYBOARD_MODE_TEXT_LOWER);
}

static void go_to(int f)
{
    n.at = f;
    for (int i = 0; i < 2; i++) {
        if (!n.field[i]) continue;
        lv_obj_set_state(n.field[i], LV_STATE_FOCUSED, i == f);
        lv_obj_set_style_border_color(n.field[i], i == f ? C_AMBER : C_LINE, 0);
    }
    lv_keyboard_set_textarea(n.keys, n.field[f]);
    lv_keyboard_set_mode(n.keys, LV_KEYBOARD_MODE_TEXT_LOWER);
    capital();
    if (!n.wifi) show_picks();
}

bool ui_name_open(void) { return n.over != NULL; }
static void shut(void) { if (n.over) lv_obj_delete_async(n.over); n.over = NULL; }

static void trimmed(char *out, size_t cap, const char *s)
{
    s += strspn(s, " ");
    size_t l = strlen(s);
    while (l && s[l - 1] == ' ') l--;
    snprintf(out, cap, "%.*s", (int)l, s);
}

/* ---- a Wi-Fi password ---- */
static lv_obj_t *secret(void) { return n.field[n.ssid[0] && !n.login ? 0 : 1]; }

static void join(void)
{
    td_wifi_req_t r = { .what = TD_WIFI_JOIN, .hidden = !n.ssid[0] };
    snprintf(r.ssid, sizeof r.ssid, "%s", n.ssid[0] ? n.ssid : lv_textarea_get_text(n.field[0]));
    snprintf(r.pass, sizeof r.pass, "%s", lv_textarea_get_text(secret()));
    const bool open = !n.ssid[0] && !r.pass[0];
    if (!r.ssid[0]) ui_label(n.say, "What is it called?");
    else if (!open && !net_pass_ok(r.pass)) ui_label(n.say, "A Wi-Fi password has 8 characters or more");
    else { td_post(TD_EVT_UI_WIFI, &r, sizeof r); shut(); }
    memset(&r, 0, sizeof r);
}

static void log_in(void)
{
    char user[64], pass[64];
    trimmed(user, sizeof user, lv_textarea_get_text(n.field[0]));
    snprintf(pass, sizeof pass, "%s", lv_textarea_get_text(n.field[1]));
    if (!user[0] || !pass[0]) { ui_label(n.say, "It takes both: a name and a password"); return; }
    void (*done)(const char *, const char *) = n.login;
    shut();
    done(user, pass);
    memset(pass, 0, sizeof pass);
}

static void on_show(lv_event_t *e)
{
    (void)e;
    const bool hide = !lv_textarea_get_password_mode(secret());
    lv_textarea_set_password_mode(secret(), hide);
    ui_label(n.show_l, hide ? LV_SYMBOL_EYE_OPEN "  SHOW" : LV_SYMBOL_EYE_CLOSE "  HIDE");
}

static void save(void)
{
    if (!n.over) return;
    if (n.login) { log_in(); return; }
    if (n.wifi) { join(); return; }
    if (n.found) {
        char t[TD_LABEL_NAME];
        trimmed(t, sizeof t, lv_textarea_get_text(n.field[0]));
        void (*done)(const char *) = n.found;
        shut();
        done(t);
        return;
    }
    char v[2][TD_LABEL_NAME] = { "", "" };
    for (int i = 0; i < 2; i++) if (n.field[i]) trimmed(v[i], sizeof v[i], lv_textarea_get_text(n.field[i]));
    if (strcmp(v[0], n.was[0]) || strcmp(v[1], n.was[1])) {
        /* left alone or left empty: the title stays what it is */
        const bool keep = !n.l.tape && (!v[0][0] || !strcmp(v[0], n.was[0]));
        n.l.new_name = !keep;
        snprintf(n.l.name, sizeof n.l.name, "%s", keep ? n.real : v[0]);
        if (strcmp(v[1], n.was[1])) snprintf(n.l.place, sizeof n.l.place, "%.*s", (int)sizeof n.l.place - 1, v[1]);
        td_post(TD_EVT_UI_LABEL, &n.l, sizeof n.l);
    }
    shut();
}

static void on_cancel(lv_event_t *e) { (void)e; shut(); }
static void on_save(lv_event_t *e) { (void)e; save(); }
static void on_field(lv_event_t *e) { go_to((int)(intptr_t)lv_event_get_user_data(e)); }
static void on_typed(lv_event_t *e) { if (n.over && (int)(intptr_t)lv_event_get_user_data(e) == n.at) capital(); }
static void on_pick(lv_event_t *e)
{
    label_t p[LABEL_PICKS];
    const uint32_t i = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    if (n.found) { if (i < KINDS) { lv_textarea_set_text(n.field[0], k_kinds[i]); save(); } return; }
    if (i < labels_list(n.at ? LABEL_PLACE : LABEL_NAME, p)) lv_textarea_set_text(n.field[n.at], p[i].text);
}

static void field(int i, int x, int w, const char *what, const char *text, const char *hint, uint32_t max)
{
    n.what[i] = up_text(n.over, x + 2, 54, w, &lv_font_montserrat_14, C_MUTED, what);
    lv_obj_t *t = n.field[i] = lv_textarea_create(n.over);
    lv_textarea_set_one_line(t, true);
    lv_textarea_set_max_length(t, max);
    lv_obj_set_pos(t, x, 74);
    lv_obj_set_size(t, w, 46);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(t, C_INK, 0);
    lv_obj_set_style_bg_color(t, C_PAPER, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(t, 4, 0);
    lv_obj_set_style_border_width(t, 3, 0);
    lv_obj_set_style_pad_hor(t, 10, 0);
    lv_obj_set_style_pad_ver(t, 8, 0);
    lv_obj_set_style_text_color(t, C_PENCIL, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_color(t, C_INK, LV_PART_CURSOR | LV_STATE_FOCUSED);
    char b[TD_LABEL_NAME];
    ui_text(b, sizeof b, hint);
    lv_textarea_set_placeholder_text(t, b);
    ui_text(n.was[i], sizeof n.was[i], text);
    lv_textarea_set_text(t, n.was[i]);
    snprintf(n.was[i], sizeof n.was[i], "%s", lv_textarea_get_text(t));       /* it may have been too long */
    lv_obj_add_event_cb(t, on_field, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    lv_obj_add_event_cb(t, on_typed, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
}

/* with the four characters the usual one lacks: a password may have them */
static const char *const k_signs[] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
                                       "abc", "+", "&", "/", "*", "=", "%", "!", "?", "#", "<", ">", "^", "\n",
                                       "\\", "@", "$", "(", ")", "{", "}", "[", "]", ";", "\"", "'", "~", "\n",
                                       "`", "|", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, "" };
#define GREY LV_BUTTONMATRIX_CTRL_CHECKED
static const lv_buttonmatrix_ctrl_t k_signs_ctrl[] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, GREY | 2,
                                                       GREY | 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                                                       1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                                                       1, 1, GREY | 1, 6, GREY | 1, GREY | 2 };

static void (*s_search)(const char *);       /* for build */
static void build(const char *head, const char *about, const char *name, const char *hint, uint32_t max, const char *place)
{
    n.wifi = n.kinds = false;
    n.login = NULL;
    if (s_search) { n.found = s_search; s_search = NULL; } else n.found = NULL;
    n.over = up_box(lv_screen_active(), 0, 0, 800, 480, C_FACE, 0);
    lv_obj_set_clickable(n.over, true);                                 /* nothing gets through to what's behind */
    up_box(n.over, 0, 0, 800, 48, C_BAR, 0);
    up_button(n.over, 8, 8, 98, 32, LV_SYMBOL_CLOSE "  CANCEL", NULL, on_cancel, NULL);
    lv_obj_t *t = up_text(n.over, 124, 6, 460, &lv_font_montserrat_20, C_TEXT, head);
    (void)t;
    up_text(n.over, 124, 29, 460, &lv_font_montserrat_14, C_MUTED, about);
    lv_obj_t *l, *b = up_button(n.over, 598, 8, 100, 32, LV_SYMBOL_OK "  SAVE", &l, on_save, NULL);   /* right of it: the battery */
    up_lit(b, l, true);
    n.field[1] = n.what[1] = NULL;
    n.save_l = l;
    n.was[1][0] = 0;
    field(0, 16, place ? 500 : 768, "NAME", name, hint, max);
    if (place) field(1, 528, 256, "PLACE", place, "Where, if you like", TD_LABEL_PLACE - 1);
    n.picks = up_box(n.over, 12, 126, 776, 46, C_FACE, 0);
    lv_obj_set_scrollable(n.picks, true);
    lv_obj_set_clickable(n.picks, true);
    lv_obj_set_scroll_dir(n.picks, LV_DIR_HOR);
    lv_obj_set_flex_flow(n.picks, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(n.picks, 8, 0);
    lv_obj_set_style_pad_all(n.picks, 4, 0);
    for (int i = 0; i < LABEL_PICKS; i++) {
        n.pick[i] = up_button(n.picks, 0, 0, 10, 38, "", &n.pick_l[i], on_pick, (void *)(uintptr_t)i);
        lv_obj_set_width(n.pick[i], LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(n.pick[i], 14, 0);
        lv_obj_set_style_radius(n.pick[i], 19, 0);
    }
    lv_obj_t *k = n.keys = lv_keyboard_create(n.over);
    lv_obj_set_align(k, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(k, 0, 178);
    lv_obj_set_size(k, 800, 302);
    lv_obj_set_style_bg_color(k, C_BAR, 0);
    lv_obj_set_style_bg_opa(k, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(k, 8, 0);
    lv_obj_set_style_pad_gap(k, 6, 0);
    lv_obj_set_style_text_font(k, &lv_font_montserrat_20, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(k, C_KEY, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(k, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_text_color(k, C_FACE, LV_PART_ITEMS);
    lv_obj_set_style_radius(k, 5, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(k, 0, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(k, C_MUTED, LV_PART_ITEMS | LV_STATE_CHECKED);     /* shift, delete and the like */
    lv_obj_set_style_bg_color(k, C_AMBER, LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_keyboard_set_popovers(k, false);
    lv_obj_add_event_cb(k, on_save, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(k, on_cancel, LV_EVENT_CANCEL, NULL);
    go_to(0);
}

void ui_name_song(uint32_t id)
{
    static lib_track_t t;
    if (n.over || !library_get(id, &t) || !t.ours) return;
    memset(&n.l, 0, sizeof n.l);
    snprintf(n.l.path, sizeof n.l.path, "%s", t.path);
    snprintf(n.l.place, sizeof n.l.place, "%s", t.place);
    snprintf(n.real, sizeof n.real, "%s", t.title);
    char about[220];
    snprintf(about, sizeof about, "%s  •  %s  •  %u:%02u", t.artist, t.album, (unsigned)(t.duration_ms / 60000), (unsigned)(t.duration_ms / 1000 % 60));
    const bool blank = made_up(t.title);
    build("NAME THIS RECORDING", about, blank ? "" : t.title, blank ? t.title : "Name", TD_LABEL_NAME - 1, t.place);
}

void ui_name_tape(const char *list)
{
    if (n.over) return;
    memset(&n.l, 0, sizeof n.l);
    n.l.tape = true;
    snprintf(n.l.path, sizeof n.l.path, "%s", list);
    const char *label = playlist_title(list);
    const bool blank = label == list && !strncmp(list, "Tape ", 5);
    build("NAME THIS TAPE", list, blank ? "" : label, blank ? list : "Name", LABEL_MAX - 1, NULL);
}

void ui_name_search(const char *text, void (*done)(const char *))
{
    if (n.over) return;
    s_search = done;
    build("SEARCH FOR STATIONS", "By name, city or kind of music", text, "Part of a name, a city, or a kind of music", 39, NULL);
    n.kinds = true;
    lv_obj_set_hidden(n.picks, false);
    show_picks();
    ui_label(n.what[0], "WORDS");
    ui_label(n.save_l, LV_SYMBOL_OK "  SEARCH");
}

void ui_name_album(const char *text, void (*done)(const char *))
{
    if (n.over) return;
    s_search = done;
    build("SEARCH THE SERVER", "Albums, artists and songs", text, "Part of a name", 39, NULL);
    ui_label(n.what[0], "WORDS");
    ui_label(n.save_l, LV_SYMBOL_OK "  SEARCH");
}

void ui_name_server(const char *text, void (*done)(const char *))
{
    if (n.over) return;
    s_search = done;
    build("MUSIC SERVER", "Where it is, as you would open it in a browser", text, "macbook.local:4533, 192.168.1.20:4533 or https://music.example.com", 120, NULL);
    ui_label(n.what[0], "ADDRESS");
    ui_label(n.save_l, LV_SYMBOL_OK "  NEXT");
}

void ui_name_wifi(const char *ssid)
{
    if (n.over) return;
    snprintf(n.ssid, sizeof n.ssid, "%s", ssid ? ssid : "");
    /* the same page: the picks make room for a button to see the password, and what is wrong with it */
    build(ssid ? "WI-FI PASSWORD" : "ANOTHER NETWORK", ssid ? ssid : "One that hides its name", "", ssid ? "Password" : "Name of the network", ssid ? 64 : 32, ssid ? NULL : "");
    n.wifi = true;
    lv_obj_set_hidden(n.picks, true);
    ui_label(n.save_l, LV_SYMBOL_OK "  JOIN");
    for (int i = 0; i < 2; i++) if (n.what[i]) ui_label(n.what[i], ssid || i ? "PASSWORD" : "NAME");
    lv_obj_t *p = secret();
    lv_textarea_set_max_length(p, 64);
    lv_textarea_set_placeholder_text(p, "Password");
    lv_textarea_set_password_mode(p, true);
    up_button(n.over, 16, 130, 110, 38, LV_SYMBOL_EYE_OPEN "  SHOW", &n.show_l, on_show, NULL);
    n.say = up_text(n.over, 144, 140, 640, &lv_font_montserrat_14, C_MUTED, ssid ? "Capitals count. It is kept on the deck, for next time." : "Without a password, leave that empty");
    lv_keyboard_set_map(n.keys, LV_KEYBOARD_MODE_SPECIAL, k_signs, k_signs_ctrl);
    go_to(0);
}

void ui_name_login(const char *server, const char *user, void (*done)(const char *, const char *))
{
    if (n.over) return;
    build("LOG IN", server, user, "Name", 60, "");
    n.wifi = true;                           /* a password: the same button to see it */
    n.login = done;
    lv_obj_set_hidden(n.picks, true);
    ui_label(n.save_l, LV_SYMBOL_OK "  LOG IN");
    ui_label(n.what[1], "PASSWORD");
    lv_obj_t *p = secret();
    lv_textarea_set_max_length(p, 60);
    lv_textarea_set_placeholder_text(p, "Password");
    lv_textarea_set_password_mode(p, true);
    up_button(n.over, 16, 130, 110, 38, LV_SYMBOL_EYE_OPEN "  SHOW", &n.show_l, on_show, NULL);
    n.say = up_text(n.over, 144, 140, 640, &lv_font_montserrat_14, C_MUTED, "As on the server. Capitals count. It is kept on the deck, for next time.");
    lv_keyboard_set_map(n.keys, LV_KEYBOARD_MODE_SPECIAL, k_signs, k_signs_ctrl);
    go_to(user[0] ? 1 : 0);
}
