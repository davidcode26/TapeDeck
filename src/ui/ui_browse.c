#include "ui/ui_browse.h"
#include "lib/library.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define C_FACE   lv_color_hex(0x1A191D)
#define C_BAR    lv_color_hex(0x242328)
#define C_ROW    lv_color_hex(0x141317)
#define C_ROW2   lv_color_hex(0x18171C)
#define C_LINE   lv_color_hex(0x34333A)
#define C_TEXT   lv_color_hex(0xE9E4DA)
#define C_MUTED  lv_color_hex(0xA8A4AE)
#define C_AMBER  lv_color_hex(0xFFB547)
#define C_AMBER3 lv_color_hex(0xB98535)

#define ROW_H    56
#define POOL     12          /* rows on screen + margin */
#define LIST_W   520
#define BROWSE_H   424
#define MAX_SPK  12

typedef struct { lv_obj_t *row, *title, *sub, *dur; uint32_t pos; } row_t;

static struct {
    lv_obj_t *scr, *list, *spacer, *empty, *count;
    lv_obj_t *tab_songs, *tab_genres, *glist;
    bool      genres_view;
    row_t     rows[POOL];
    lv_obj_t *shuffle, *shuffle_l, *repeat, *repeat_l;
    lv_obj_t *spk_list, *spk_state, *scan_btn;
    lv_obj_t *dial, *needle;
    td_peer_t spk[MAX_SPK];
    lv_obj_t *spk_btn[MAX_SPK], *spk_mark[MAX_SPK];
    bool      scanning;
    int       nspk;
    char      spk_name[64];
    bool      spk_connected;
    uint32_t  playing_id;
    uint32_t  count_n;
} b;

static lv_obj_t *mk_label(lv_obj_t *p, int x, int y, int w, const lv_font_t *f, lv_color_t c, const char *s)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_pos(l, x, y);
    if (w) { lv_obj_set_width(l, w); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS); }
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_label_set_text(l, s);
    return l;
}

static lv_obj_t *mk_box(lv_obj_t *p, int x, int y, int w, int h, lv_color_t bg)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(o, false);
    return o;
}

static lv_obj_t *mk_btn(lv_obj_t *p, int x, int y, int w, int h, const char *text, lv_obj_t **lbl,
                        lv_event_cb_t cb, void *arg)
{
    lv_obj_t *bt = lv_button_create(p);
    lv_obj_set_pos(bt, x, y);
    lv_obj_set_size(bt, w, h);
    lv_obj_set_style_bg_color(bt, C_FACE, 0);
    lv_obj_set_style_bg_color(bt, C_LINE, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(bt, lv_color_hex(0x3B2E17), LV_STATE_CHECKED);
    lv_obj_set_style_border_width(bt, 1, 0);
    lv_obj_set_style_border_color(bt, C_AMBER3, 0);
    lv_obj_set_style_radius(bt, 4, 0);
    lv_obj_set_style_shadow_width(bt, 0, 0);
    lv_obj_add_event_cb(bt, cb, LV_EVENT_CLICKED, arg);
    lv_obj_t *l = mk_label(bt, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, text);
    lv_obj_center(l);
    if (lbl) *lbl = l;
    return bt;
}

static void fmt_dur(char *o, size_t n, uint32_t ms)
{
    uint32_t s = (ms + 500) / 1000;
    snprintf(o, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static void fill_genres(void);

/* ---- library list (virtualised) ----------------------------------------------------- */
static void fill_row(row_t *r, uint32_t pos)
{
    lib_track_t t;
    r->pos = pos;
    if (!library_at(pos, &t)) { lv_obj_set_hidden(r->row, true); return; }
    lv_obj_set_hidden(r->row, false);
    lv_obj_set_y(r->row, (int32_t)(pos * ROW_H));
    lv_obj_set_style_bg_color(r->row, pos & 1 ? C_ROW2 : C_ROW, 0);
    bool now = t.id == b.playing_id;
    char title[160], sub[280], d[16];
    snprintf(title, sizeof title, "%s%s%s", now ? LV_SYMBOL_PLAY " " : "", t.title, t.partial ? "  (partial)" : "");
    snprintf(sub, sizeof sub, "%s%s%s", t.artist, t.album[0] ? "  ·  " : "", t.album);
    fmt_dur(d, sizeof d, t.duration_ms);
    lv_label_set_text(r->title, title);
    lv_label_set_text(r->sub, sub);
    lv_label_set_text(r->dur, d);
    lv_obj_set_style_text_color(r->title, now ? C_AMBER : C_TEXT, 0);
}

static void refresh_rows(void)
{
    int32_t y = lv_obj_get_scroll_y(b.list);
    uint32_t first = y > 0 ? (uint32_t)(y / ROW_H) : 0;
    if (first > 0) first--;
    for (int i = 0; i < POOL; i++) fill_row(&b.rows[i], first + (uint32_t)i);
}

static void on_scroll(lv_event_t *e) { (void)e; refresh_rows(); }

static void on_row(lv_event_t *e)
{
    row_t *r = lv_event_get_user_data(e);
    lib_track_t t;
    if (library_at(r->pos, &t)) td_post(TD_EVT_UI_PLAY_TRACK, &t.id, sizeof t.id);
}

void ui_browse_reload(void)
{
    if (!b.scr) return;
    b.count_n = library_count();
    if (b.genres_view) fill_genres();
    lv_obj_set_height(b.spacer, (int32_t)(b.count_n * ROW_H) + 8);
    lv_obj_set_hidden(b.empty, b.count_n != 0);
    char c[48];
    snprintf(c, sizeof c, "%u SONGS", (unsigned)b.count_n);
    lv_label_set_text(b.count, c);
    refresh_rows();
}

void ui_browse_mark_playing(uint32_t id)
{
    b.playing_id = id;
    if (!b.scr) return;
    refresh_rows();
    uint32_t pos = library_pos_of(id);
    if (pos != LIB_NONE) {                                 /* keep the playing row in view */
        int32_t y = (int32_t)(pos * ROW_H), top = lv_obj_get_scroll_y(b.list);
        if (y < top || y + ROW_H > top + BROWSE_H) lv_obj_scroll_to_y(b.list, y > ROW_H ? y - ROW_H : 0, LV_ANIM_ON);
    }
}

/* ---- genres: tick any number, then play or shuffle them together ---------------------------- */
#define MAX_GENRES 48
#define GBAR_H     56
static lib_genre_t s_genres[MAX_GENRES];
static uint32_t    s_ngenres;
static char        s_picked[TD_MAX_GENRES][64];      /* kept by name across library changes */
static uint32_t    s_npicked;
static lv_obj_t   *s_gbar_text, *s_gplay, *s_gshuf, *s_gclear;

static int picked_at(const char *name)
{
    for (uint32_t i = 0; i < s_npicked; i++) if (!strcasecmp(s_picked[i], name)) return (int)i;
    return -1;
}

static void gbar_refresh(void)
{
    uint32_t songs = 0;
    for (uint32_t i = 0; i < s_ngenres; i++) if (picked_at(s_genres[i].name) >= 0) songs += s_genres[i].count;
    char t[64];
    if (!s_npicked) snprintf(t, sizeof t, "Tap genres to pick them");
    else snprintf(t, sizeof t, "%u genre%s · %u song%s", (unsigned)s_npicked, s_npicked == 1 ? "" : "s",
                  (unsigned)songs, songs == 1 ? "" : "s");
    lv_label_set_text(s_gbar_text, t);
    lv_obj_set_state(s_gplay, LV_STATE_DISABLED, !s_npicked);
    lv_obj_set_state(s_gshuf, LV_STATE_DISABLED, !s_npicked);
    lv_obj_set_state(s_gclear, LV_STATE_DISABLED, !s_npicked);
}

static void style_row(lv_obj_t *row, uint32_t i, bool on)
{
    lv_obj_set_style_border_width(row, on ? 2 : 0, 0);
    lv_obj_set_style_border_color(row, C_AMBER, 0);
    lv_obj_t *tick = lv_obj_get_child(row, 0);
    lv_label_set_text(tick, on ? LV_SYMBOL_OK : "");
    lv_obj_set_style_text_color(lv_obj_get_child(row, 1), on ? C_AMBER : C_TEXT, 0);
    (void)i;
}

static void on_genre_row(lv_event_t *e)
{
    uint32_t i = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    if (i >= s_ngenres) return;
    int at = picked_at(s_genres[i].name);
    if (at >= 0) {                                               /* untick */
        memmove(s_picked[at], s_picked[at + 1], (s_npicked - (uint32_t)at - 1) * sizeof s_picked[0]);
        s_npicked--;
    } else if (s_npicked < TD_MAX_GENRES) {
        snprintf(s_picked[s_npicked++], sizeof s_picked[0], "%s", s_genres[i].name);
    }
    style_row(lv_event_get_current_target(e), i, at < 0 && picked_at(s_genres[i].name) >= 0);
    gbar_refresh();
}

static void on_genre_go(lv_event_t *e)
{
    td_genre_req_t r = { .shuffle = (bool)(uintptr_t)lv_event_get_user_data(e) };
    for (uint32_t i = 0; i < s_npicked && i < TD_MAX_GENRES; i++) snprintf(r.genre[r.n++], sizeof r.genre[0], "%s", s_picked[i]);
    if (r.n) td_post(TD_EVT_UI_PLAY_GENRE, &r, sizeof r);
}

static void on_genre_clear(lv_event_t *e)
{
    (void)e;
    s_npicked = 0;
    for (uint32_t i = 0; i < s_ngenres; i++) style_row(lv_obj_get_child(b.glist, (int32_t)i), i, false);
    gbar_refresh();
}

static void fill_genres(void)
{
    lv_obj_clean(b.glist);
    s_ngenres = library_genres(s_genres, MAX_GENRES);
    if (s_ngenres > MAX_GENRES) s_ngenres = MAX_GENRES;
    /* forget picks whose genre is gone */
    for (uint32_t k = 0; k < s_npicked;) {
        bool there = false;
        for (uint32_t i = 0; i < s_ngenres; i++) if (!strcasecmp(s_genres[i].name, s_picked[k])) there = true;
        if (there) { k++; continue; }
        memmove(s_picked[k], s_picked[k + 1], (s_npicked - k - 1) * sizeof s_picked[0]);
        s_npicked--;
    }
    for (uint32_t i = 0; i < s_ngenres; i++) {
        lv_obj_t *row = mk_box(b.glist, 0, (int32_t)(i * ROW_H), LIST_W - 8, ROW_H - 2, i & 1 ? C_ROW2 : C_ROW);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_clickable(row, true);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x2A2830), LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, on_genre_row, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        mk_label(row, 14, 16, 24, &lv_font_montserrat_20, C_AMBER, "");                         /* child 0: tick */
        mk_label(row, 44, 7, 360, &lv_font_montserrat_20, C_TEXT,                               /* child 1: name */
                 s_genres[i].name[0] ? s_genres[i].name : "No genre");
        char c[32];
        snprintf(c, sizeof c, "%u song%s", (unsigned)s_genres[i].count, s_genres[i].count == 1 ? "" : "s");
        mk_label(row, 44, 33, 360, &lv_font_montserrat_14, C_MUTED, c);
        style_row(row, i, picked_at(s_genres[i].name) >= 0);
    }
    if (!s_ngenres) mk_label(b.glist, 24, 40, 470, &lv_font_montserrat_20, C_MUTED, "No songs yet.");
    lv_obj_t *pad = mk_box(b.glist, 0, (int32_t)(s_ngenres * ROW_H) + 8, 1, 1, C_ROW);
    lv_obj_set_style_bg_opa(pad, LV_OPA_TRANSP, 0);
    gbar_refresh();
}

static lv_obj_t *s_gbar;

static void build_genres(void)
{
    b.glist = mk_box(b.scr, 8, 52, LIST_W, BROWSE_H - GBAR_H, C_ROW);
    lv_obj_set_scrollable(b.glist, true);
    lv_obj_set_scroll_dir(b.glist, LV_DIR_VER);
    s_gbar = mk_box(b.scr, 8, 52 + BROWSE_H - GBAR_H, LIST_W, GBAR_H, C_BAR);
    s_gbar_text = mk_label(s_gbar, 12, 19, 190, &lv_font_montserrat_14, C_AMBER, "");
    s_gplay = mk_btn(s_gbar, 206, 8, 100, 40, LV_SYMBOL_PLAY "  PLAY", NULL, on_genre_go, (void *)0);
    s_gshuf = mk_btn(s_gbar, 312, 8, 110, 40, LV_SYMBOL_SHUFFLE "  SHUFFLE", NULL, on_genre_go, (void *)1);
    s_gclear = mk_btn(s_gbar, 428, 8, 84, 40, "CLEAR", NULL, on_genre_clear, NULL);
}

static void show_view(bool genres)
{
    b.genres_view = genres;
    lv_obj_set_hidden(b.list, genres);
    lv_obj_set_hidden(b.glist, !genres);
    lv_obj_set_hidden(s_gbar, !genres);
    lv_obj_set_state(b.tab_songs, LV_STATE_CHECKED, !genres);
    lv_obj_set_state(b.tab_genres, LV_STATE_CHECKED, genres);
    if (genres) fill_genres();
}

static void on_tab(lv_event_t *e) { show_view((bool)(uintptr_t)lv_event_get_user_data(e)); }

/* ---- modes ------------------------------------------------------------------------------ */
static bool    s_shuffle;
static uint8_t s_repeat;

static void on_shuffle(lv_event_t *e) { (void)e; bool v = !s_shuffle; td_post(TD_EVT_UI_SHUFFLE, &v, sizeof v); }
static void on_repeat(lv_event_t *e)  { (void)e; uint8_t v = (uint8_t)((s_repeat + 1) % 3); td_post(TD_EVT_UI_REPEAT, &v, sizeof v); }
static void on_deck(lv_event_t *e)    { (void)e; td_post(TD_EVT_UI_DECK, NULL, 0); }

void ui_browse_set_modes(bool shuffle, uint8_t repeat)
{
    s_shuffle = shuffle;
    s_repeat = repeat;
    if (!b.scr) return;
    lv_obj_set_state(b.shuffle, LV_STATE_CHECKED, shuffle);
    lv_label_set_text(b.shuffle_l, shuffle ? LV_SYMBOL_SHUFFLE "  SHUFFLE ON" : LV_SYMBOL_SHUFFLE "  SHUFFLE");
    lv_obj_set_state(b.repeat, LV_STATE_CHECKED, repeat != 0);
    lv_label_set_text(b.repeat_l, repeat == 2 ? LV_SYMBOL_LOOP "  REPEAT ONE" : repeat == 1 ? LV_SYMBOL_LOOP "  REPEAT ALL"
                                                                                             : LV_SYMBOL_LOOP "  REPEAT");
}

/* ---- speakers: an FM tuning dial ------------------------------------------------------------ */
#define DIAL_W   232
#define DIAL_H   78
#define DIAL_X0  10                    /* x of 88 MHz inside the dial */
#define DIAL_X1  (DIAL_W - 10)         /* x of 108 MHz */
#define C_DIAL   lv_color_hex(0x2B1F0E)
#define C_NEEDLE lv_color_hex(0xFF3B30)

/* every speaker gets a station of its own, stable across scans: 88.1 … 107.9 MHz, odd tenths */
static uint16_t station_tenths(const uint8_t bda[6])
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < 6; i++) h = (h ^ bda[i]) * 16777619u;
    return (uint16_t)(881 + 2 * (h % 100));
}

static int32_t station_x(uint16_t tenths) { return DIAL_X0 + (int32_t)(tenths - 880) * (DIAL_X1 - DIAL_X0) / 200; }

static void needle_x(void *obj, int32_t x) { lv_obj_set_x(obj, x); }

static void needle_park(int32_t x)
{
    lv_anim_delete(b.needle, needle_x);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, b.needle);
    lv_anim_set_exec_cb(&a, needle_x);
    lv_anim_set_values(&a, lv_obj_get_x(b.needle), x - 1);
    lv_anim_set_duration(&a, 450);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void needle_sweep(bool on)
{
    lv_anim_delete(b.needle, needle_x);
    if (!on) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, b.needle);
    lv_anim_set_exec_cb(&a, needle_x);
    lv_anim_set_values(&a, DIAL_X0 - 1, DIAL_X1 - 1);
    lv_anim_set_duration(&a, 2400);
    lv_anim_set_reverse_duration(&a, 2400);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void build_dial(lv_obj_t *p, int x, int y)
{
    b.dial = mk_box(p, x, y, DIAL_W, DIAL_H, C_DIAL);
    lv_obj_set_style_radius(b.dial, 6, 0);
    lv_obj_set_style_border_width(b.dial, 1, 0);
    lv_obj_set_style_border_color(b.dial, lv_color_hex(0x4A3518), 0);
    lv_obj_set_style_shadow_width(b.dial, 14, 0);                  /* warm backlight glow */
    lv_obj_set_style_shadow_color(b.dial, lv_color_hex(0xFFB547), 0);
    lv_obj_set_style_shadow_opa(b.dial, LV_OPA_20, 0);
    mk_label(b.dial, 6, 4, 0, &lv_font_montserrat_14, C_AMBER3, "FM");
    lv_obj_t *mhz = mk_label(b.dial, DIAL_W - 40, 4, 34, &lv_font_montserrat_14, C_AMBER3, "MHz");
    lv_obj_set_style_text_align(mhz, LV_TEXT_ALIGN_RIGHT, 0);
    for (int f = 88; f <= 108; f++) {
        int32_t tx = station_x((uint16_t)(f * 10));
        bool major = (f % 4) == 0;
        lv_obj_t *t = mk_box(b.dial, tx, major ? 40 : 46, 1, major ? 14 : 8, C_AMBER3);
        (void)t;
        if (major) {
            char n[8];
            snprintf(n, sizeof n, "%d", f);
            lv_obj_t *l = mk_label(b.dial, tx - 14, 56, 28, &lv_font_montserrat_14, C_AMBER, n);
            lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        }
    }
    b.needle = mk_box(b.dial, DIAL_X0 - 1, 6, 3, DIAL_H - 12, C_NEEDLE);
    lv_obj_set_style_shadow_width(b.needle, 6, 0);
    lv_obj_set_style_shadow_color(b.needle, C_NEEDLE, 0);
}

static void on_scan(lv_event_t *e) { (void)e; td_post(TD_EVT_UI_SCAN, NULL, 0); }

static void on_speaker(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= b.nspk) return;
    needle_park(station_x(station_tenths(b.spk[i].bda)));
    td_post(TD_EVT_UI_CONNECT_SPEAKER, &b.spk[i], sizeof b.spk[i]);
}

static void spk_state_text(const char *extra)
{
    char s[120];
    if (b.spk_name[0]) snprintf(s, sizeof s, "%s %s%s", b.spk_connected ? LV_SYMBOL_BLUETOOTH : LV_SYMBOL_REFRESH,
                                b.spk_name, b.spk_connected ? "" : "  tuning in…");
    else snprintf(s, sizeof s, "%s", extra ? extra : "No speaker yet");
    lv_label_set_text(b.spk_state, s);
}

void ui_browse_speakers_clear(bool scanning)
{
    if (!b.scr) return;
    for (int i = 0; i < b.nspk; i++) { lv_obj_delete(b.spk_btn[i]); lv_obj_delete(b.spk_mark[i]); }
    b.nspk = 0;
    b.scanning = scanning;
    lv_obj_set_state(b.scan_btn, LV_STATE_DISABLED, scanning);
    needle_sweep(scanning);
    if (!b.spk_connected) spk_state_text(scanning ? "Scanning the dial…" : NULL);
}

/* 0..4 bars from RSSI (dBm; 0 = unknown, e.g. a remembered speaker) */
static int bars(int8_t rssi)
{
    if (rssi == 0 || rssi == -127) return 2;
    return rssi > -55 ? 4 : rssi > -67 ? 3 : rssi > -78 ? 2 : 1;
}

void ui_browse_speaker_found(const td_peer_t *p)
{
    if (!b.scr) return;
    for (int i = 0; i < b.nspk; i++) if (!memcmp(b.spk[i].bda, p->bda, 6)) return;
    if (b.nspk >= MAX_SPK) return;
    int i = b.nspk++;
    b.spk[i] = *p;
    uint16_t st = station_tenths(p->bda);
    char name[110], dev[72];
    if (p->name[0]) snprintf(dev, sizeof dev, "%s", p->name);
    else snprintf(dev, sizeof dev, "%02X:%02X:%02X:%02X:%02X:%02X", p->bda[0], p->bda[1], p->bda[2], p->bda[3], p->bda[4], p->bda[5]);
    snprintf(name, sizeof name, "%u.%u  %s", st / 10, st % 10, dev);

    /* station marker on the dial (tap it, too) */
    lv_obj_t *m = mk_box(b.dial, station_x(st) - 5, 22, 11, 14, C_AMBER);
    lv_obj_set_style_radius(m, 2, 0);
    lv_obj_set_clickable(m, true);
    lv_obj_set_ext_click_area(m, 8);
    lv_obj_add_event_cb(m, on_speaker, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    lv_obj_move_foreground(b.needle);
    b.spk_mark[i] = m;

    /* list row: station + name, signal bars on the right */
    lv_obj_t *bt = mk_btn(b.spk_list, 0, i * 50, 232, 44, "", NULL, on_speaker, (void *)(intptr_t)i);
    lv_obj_set_style_border_color(bt, C_LINE, 0);
    lv_obj_t *l = lv_obj_get_child(bt, 0);
    lv_label_set_text(l, name);
    lv_obj_set_width(l, 176);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 4, 0);
    int n = bars(p->rssi);
    for (int k = 0; k < 4; k++) {
        lv_obj_t *bar = mk_box(bt, 0, 0, 5, 6 + k * 5, k < n ? C_AMBER : C_LINE);
        lv_obj_align(bar, LV_ALIGN_BOTTOM_RIGHT, -4 - (3 - k) * 8, -8);
    }
    b.spk_btn[i] = bt;
}

void ui_browse_scan_done(void)
{
    if (!b.scr) return;
    b.scanning = false;
    lv_obj_set_state(b.scan_btn, LV_STATE_DISABLED, false);
    needle_sweep(false);
    int at = -1;
    for (int i = 0; i < b.nspk; i++) if (b.spk_name[0] && !strcmp(b.spk[i].name, b.spk_name)) at = i;
    needle_park(at >= 0 ? station_x(station_tenths(b.spk[at].bda)) : DIAL_X0);
    if (!b.spk_connected) spk_state_text(b.nspk ? "Tap a station to tune in" : "Nothing on the dial: is the speaker in pairing mode?");
}

void ui_browse_set_speaker(const char *name, bool connected)
{
    snprintf(b.spk_name, sizeof b.spk_name, "%s", name ? name : "");
    b.spk_connected = connected && name;
    if (!b.scr) return;
    spk_state_text(NULL);
    for (int i = 0; i < b.nspk; i++)
        lv_obj_set_style_border_color(b.spk_btn[i], name && !strcmp(b.spk[i].name, name) ? C_AMBER : C_LINE, 0);
}

/* ---- build ------------------------------------------------------------------------------------ */
lv_obj_t *ui_browse_create(void)
{
    b.playing_id = LIB_NONE;
    b.scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(b.scr, C_FACE, 0);
    lv_obj_set_scrollable(b.scr, false);

    lv_obj_t *bar = mk_box(b.scr, 0, 0, 800, 48, C_BAR);
    mk_btn(bar, 8, 8, 108, 32, LV_SYMBOL_LEFT "  DECK", NULL, on_deck, NULL);
    b.tab_songs = mk_btn(bar, 124, 8, 82, 32, "SONGS", NULL, on_tab, (void *)0);
    b.tab_genres = mk_btn(bar, 210, 8, 82, 32, "GENRES", NULL, on_tab, (void *)1);
    b.count = mk_label(bar, 0, 0, 0, &lv_font_montserrat_14, C_MUTED, "");   /* song count: in Settings */
    lv_obj_set_hidden(b.count, true);
    b.shuffle = mk_btn(bar, 300, 8, 156, 32, "", &b.shuffle_l, on_shuffle, NULL);
    b.repeat = mk_btn(bar, 464, 8, 156, 32, "", &b.repeat_l, on_repeat, NULL);
    mk_label(bar, 636, 16, 150, &lv_font_montserrat_14, C_AMBER3, "SPEAKERS");

    /* library: a scrolling container of full height, rows recycled as it scrolls */
    b.list = mk_box(b.scr, 8, 52, LIST_W, BROWSE_H, C_ROW);
    lv_obj_set_scrollable(b.list, true);
    lv_obj_set_scroll_dir(b.list, LV_DIR_VER);
    lv_obj_add_event_cb(b.list, on_scroll, LV_EVENT_SCROLL, NULL);
    b.spacer = mk_box(b.list, 0, 0, 1, 1, C_ROW);
    lv_obj_set_style_bg_opa(b.spacer, LV_OPA_TRANSP, 0);
    for (int i = 0; i < POOL; i++) {
        row_t *r = &b.rows[i];
        r->row = mk_box(b.list, 0, 0, LIST_W - 8, ROW_H, C_ROW);
        lv_obj_set_clickable(r->row, true);
        lv_obj_set_style_bg_color(r->row, lv_color_hex(0x2A2830), LV_STATE_PRESSED);
        lv_obj_add_event_cb(r->row, on_row, LV_EVENT_CLICKED, r);
        r->title = mk_label(r->row, 14, 7, 420, &lv_font_montserrat_20, C_TEXT, "");
        r->sub = mk_label(r->row, 14, 33, 420, &lv_font_montserrat_14, C_MUTED, "");
        r->dur = mk_label(r->row, 440, 18, 64, &lv_font_montserrat_14, C_MUTED, "");
        lv_obj_set_style_text_align(r->dur, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_hidden(r->row, true);
    }
    b.empty = mk_label(b.list, 24, 40, 470, &lv_font_montserrat_20, C_MUTED,
                       "No songs yet.\nPress REC, connect your phone to \"Tape Deck\" and play something.");
    lv_label_set_long_mode(b.empty, LV_LABEL_LONG_MODE_WRAP);

    build_genres();

    /* speakers */
    lv_obj_t *side = mk_box(b.scr, 536, 52, 256, BROWSE_H, lv_color_hex(0x0B0A0C));
    lv_obj_set_style_radius(side, 8, 0);
    b.spk_state = mk_label(side, 12, 8, 232, &lv_font_montserrat_14, C_AMBER, "");
    lv_label_set_long_mode(b.spk_state, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(b.spk_state, 36);
    build_dial(side, 12, 48);
    b.spk_list = mk_box(side, 12, 136, 232, BROWSE_H - 136 - 58, lv_color_hex(0x0B0A0C));
    lv_obj_set_scrollable(b.spk_list, true);
    b.scan_btn = mk_btn(side, 12, BROWSE_H - 52, 232, 40, LV_SYMBOL_REFRESH "  SCAN THE DIAL", NULL, on_scan, NULL);

    ui_browse_set_modes(s_shuffle, s_repeat);
    show_view(false);
    spk_state_text(NULL);
    ui_browse_reload();
    return b.scr;
}
