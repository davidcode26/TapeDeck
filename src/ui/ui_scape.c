#include "app/psram.h"
#include "ui/ui_scape.h"
#include "ui/ui_name.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { CELLS = 9, FULL = 1000 };
typedef struct { int c; const char *what; float lo, hi; const char *unit; } dial_t;       /* unit NULL: 0 to 100 */
static const dial_t k_dials[SCENES][CELLS] = {
    [SCENE_SURF] = { { SURF_SIZE, "HOW BIG", 0.05f, 1, NULL }, { SURF_PERIOD, "BETWEEN WAVES", 6, 25, "%.0f s" }, { SURF_FAR, "HOW FAR OUT", 0, 1, NULL },
                     { SURF_STRAIGHT, "ALL AT ONCE", 0, 1, NULL }, { SURF_BOOM, "RUMBLE", 0, 2, NULL }, { SURF_FOAM, "FOAM", 0, 2, NULL },
                     { SURF_WIND, "WIND", 0, 1, NULL }, { SURF_OPEN, "HIGHS", 0, 1, NULL }, { 0 } },
    [SCENE_RAIN] = { { RAIN_RAIN, "HOW HARD", 0, 1, NULL }, { RAIN_CHANGES, "COMES AND GOES", 0, 1, NULL }, { RAIN_WIND, "WIND", 0, 1, NULL },
                     { RAIN_LEAVES, "ON LEAVES", 0, 1, NULL }, { RAIN_GROUND, "ON THE GROUND", 0, 1, NULL }, { RAIN_ROOF, "ON A TIN ROOF", 0, 1, NULL },
                     { RAIN_PUDDLES, "PUDDLES", 0, 1, NULL }, { RAIN_THUNDER, "THUNDER", 0, 1, NULL }, { RAIN_DISTANCE, "LIGHTNING AT", 0.3f, 20, "%.1f km" } },
    [SCENE_BROOK] = { { BROOK_FLOW, "HOW MUCH WATER", 0, 1, NULL }, { BROOK_BUBBLES, "BUBBLES", 0, 2, NULL }, { BROOK_DEEP, "HOW DEEP", 0, 1, NULL },
                      { BROOK_GURGLE, "GURGLING", 0, 1, NULL }, { BROOK_FALL, "A LITTLE FALL", 0, 1, NULL }, { BROOK_CHANGES, "COMES AND GOES", 0, 1, NULL },
                      { BROOK_HIGHS, "HIGHS", 0, 1, NULL }, { 0 }, { 0 } },
};
static const struct { const char *name, *title; scape_scene_t scene; float v[CELLS]; } k_kinds[] = {          /* v: as in k_dials */
    { "WAVES",        "Waves",             SCENE_SURF, { 0.55f, 12.5f, 0.3f, 0.25f, 1, 1, 0.15f, 1 } },
    { "STORMY SEA",   "Stormy sea",        SCENE_SURF, { 0.95f, 9, 0.35f, 0.5f, 1.3f, 1.5f, 0.8f, 0.8f } },
    { "BROOK",        "Brook",             SCENE_BROOK, { 0.45f, 1, 0.4f, 0.4f, 0, 0.4f, 0.3f } },
    { "LITTLE FALL",  "Little waterfall",  SCENE_BROOK, { 0.65f, 0.9f, 0.45f, 0.3f, 0.7f, 0.3f, 0.3f } },
    { "LIGHT RAIN",   "Light rain",        SCENE_RAIN, { 0.25f, 0.4f, 0.1f, 0.8f, 0.4f, 0, 0.1f, 0, 4 } },
    { "STEADY RAIN",  "Steady rain",       SCENE_RAIN, { 0.5f, 0.3f, 0.2f, 0.6f, 0.7f, 0, 0.15f, 0, 4 } },
    { "TIN ROOF",     "Rain on a tin roof", SCENE_RAIN, { 0.45f, 0.4f, 0.1f, 0.2f, 0.15f, 1, 0, 0, 4 } },
    { "THUNDER",      "Thunderstorm",      SCENE_RAIN, { 0.65f, 0.6f, 0.4f, 0.7f, 0.6f, 0, 0.1f, 0.5f, 3 } },
};
#define END  UI_UP_H
#define GROW (UI_UP_H - 800)
enum { KINDS = sizeof k_kinds / sizeof *k_kinds };
static const uint32_t k_long[] = { 15, 60, 240, 480, 1440, 7 * 1440, 30 * 1440, 49 * 1440 };                               /* minutes */
enum { LONGS = sizeof k_long / sizeof *k_long, LEAST = 5, MOST = SCAPE_LONGEST / 60 };

static struct {
    lv_obj_t *over, *menu, *kind_l, *cell[CELLS], *what[CELLS], *val[CELLS], *fader[CELLS], *tide, *tide_l, *time_l, *name_l, *len[LONGS], *len_l[LONGS];
    /* stays as it was for the next one */
    int      at; bool again, live; uint32_t minutes; float v[CELLS]; char name[TD_LABEL_NAME];
} m IN_PSRAM;

static const dial_t *dial(int i) { return &k_dials[k_kinds[m.at].scene][i]; }
/* the sea by the clock: size, distance, rhythm and wind come from the tide and the hour */
static bool live(void) { return m.live && k_kinds[m.at].scene == SCENE_SURF; }
static bool by_clock(int i) { const int c = dial(i)->c; return live() && c != SURF_BOOM && c != SURF_FOAM && c != SURF_OPEN; }

static void how_long(char *b, size_t n)
{
    const unsigned h = (unsigned)m.minutes / 60, r = (unsigned)m.minutes % 60;
    if (h >= 48) snprintf(b, n, "%u days", h / 24); else if (!h) snprintf(b, n, "%u min", r); else if (r) snprintf(b, n, "%u h %02u min", h, r); else snprintf(b, n, "%u h", h);
}
static void title(char *b, size_t n)                       /* its own name, or one that says what it is */
{
    char t[24];
    how_long(t, sizeof t);
    if (m.name[0]) snprintf(b, n, "%s", m.name); else snprintf(b, n, "%s%s, %s", k_kinds[m.at].title, live() ? " by the tide" : "", t);
}

static void show(void)
{
    char b[TD_LABEL_NAME + 8], t[TD_LABEL_NAME];
    const bool sea = k_kinds[m.at].scene == SCENE_SURF;
    ui_label(m.kind_l, k_kinds[m.at].name);
    for (int i = 0; i < CELLS; i++) {
        const dial_t *d = dial(i);
        lv_obj_set_hidden(m.cell[i], !d->what);
        if (!d->what) continue;
        ui_label(m.what[i], d->what);
        if (by_clock(i)) snprintf(b, sizeof b, "AUTO");
        else if (d->unit) snprintf(b, sizeof b, d->unit, (double)m.v[i]);
        else snprintf(b, sizeof b, "%d", (int)lrintf(100.f * (m.v[i] - d->lo) / (d->hi - d->lo)));
        ui_label(m.val[i], b);
        lv_obj_set_hidden(m.fader[i], by_clock(i));
        if (!lv_obj_has_state(m.fader[i], LV_STATE_PRESSED)) lv_slider_set_value(m.fader[i], (int32_t)lrintf(FULL * (m.v[i] - d->lo) / (d->hi - d->lo)), LV_ANIM_OFF);
    }
    lv_obj_set_hidden(m.tide, !sea);
    up_lit(m.tide, m.tide_l, live());
    how_long(b, sizeof b);
    ui_label(m.time_l, b);
    for (int i = 0; i < LONGS; i++) up_lit(m.len[i], m.len_l[i], m.minutes == k_long[i]);
    title(t, sizeof t);
    snprintf(b, sizeof b, LV_SYMBOL_EDIT "  %s", t);
    ui_label(m.name_l, b);
}

static void pick(int k) { m.at = k; memcpy(m.v, k_kinds[k].v, sizeof m.v); }

static void menu_shut(void) { if (m.menu) lv_obj_delete_async(m.menu); m.menu = NULL; }
static void shut(void) { if (m.over) lv_obj_delete_async(m.over); m.over = m.menu = NULL; }
static void on_cancel(lv_event_t *e) { (void)e; shut(); }
static void on_away(lv_event_t *e) { (void)e; menu_shut(); }
static void on_kind(lv_event_t *e) { pick((int)(intptr_t)lv_event_get_user_data(e)); menu_shut(); show(); }
static void on_kinds(lv_event_t *e)                        /* the list drops down, in two columns; a tap beside it shuts it */
{
    (void)e;
    if (m.menu) return;
    enum { TALL = (KINDS + 1) / 2, W = 218 };
    m.menu = up_box(m.over, 0, 0, UI_UP_W, UI_UP_H, C_BAR, 0);
    lv_obj_set_style_bg_opa(m.menu, LV_OPA_50, 0);
    lv_obj_set_clickable(m.menu, true);
    lv_obj_add_event_cb(m.menu, on_away, LV_EVENT_CLICKED, NULL);
    lv_obj_t *c = up_box(m.menu, 9, 102, 2 * W + 24, TALL * 54 + 8, C_BAR, 8);
    lv_obj_set_clickable(c, true);
    lv_obj_set_style_border_width(c, 1, 0); lv_obj_set_style_border_color(c, C_AMBER3, 0);
    for (int i = 0; i < KINDS; i++) {
        lv_obj_t *l, *b = up_button(c, 7 + i / TALL * (W + 8), 7 + i % TALL * 54, W, 46, k_kinds[i].name, &l, on_kind, (void *)(intptr_t)i);
        up_lit(b, l, i == m.at);
    }
}
static void on_tide(lv_event_t *e) { (void)e; m.live = !m.live; show(); }
static void on_long(lv_event_t *e) { m.minutes = k_long[(intptr_t)lv_event_get_user_data(e)]; show(); }
static void on_step(lv_event_t *e)                         /* held, it goes on */
{
    const lv_event_code_t c = lv_event_get_code(e);
    if (c != LV_EVENT_SHORT_CLICKED && c != LV_EVENT_LONG_PRESSED_REPEAT) return;
    const bool up = lv_event_get_user_data(e) != NULL;
    const uint32_t from = up ? m.minutes : m.minutes - 1, by = from < 60 ? 5 : from < 240 ? 15 : from < 1440 ? 30 : 1440;
    m.minutes = up ? (m.minutes / by + 1) * by : from / by * by;
    if (m.minutes < LEAST) m.minutes = LEAST;
    if (m.minutes > MOST) m.minutes = MOST;
    show();
}
static void on_fader(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e); const dial_t *d = dial(i);
    m.v[i] = d->lo + (d->hi - d->lo) * (float)lv_slider_get_value(m.fader[i]) / FULL;
    show();
}
static void named(const char *t) { if (!m.over) return; snprintf(m.name, sizeof m.name, "%s", t); show(); }       /* emptied: the made-up one again */
static void on_name(lv_event_t *e) { (void)e; ui_name_scape(m.name, named); }

static void on_save(lv_event_t *e)
{
    td_scape_t s = { .play = lv_event_get_user_data(e) != NULL, .sc = { .scene = k_kinds[m.at].scene, .seconds = m.minutes * 60, .fade = m.minutes >= 60 ? 15 : 5 } };
    title(s.sc.title, sizeof s.sc.title);
    s.sc.clock = s.sc.now = live();
    for (int i = 0; i < CELLS; i++) if (dial(i)->what && !by_clock(i)) { const int c = dial(i)->c; s.sc.given |= 1u << c; s.sc.from[c] = s.sc.to[c] = m.v[i]; }
    if (td_post(TD_EVT_UI_SCAPE, &s, sizeof s) != ESP_OK) return;
    m.name[0] = 0;
    shut();
}

void ui_scape_make(void)
{
    if (m.over) return;
    if (!m.again) { m.again = true; m.minutes = 480; pick(0); }
    m.over = up_box(lv_screen_active(), 0, 0, UI_UP_W, UI_UP_H, C_FACE, 0);
    lv_obj_set_clickable(m.over, true);                    /* nothing gets through to what's behind */
    up_box(m.over, 0, 0, UI_UP_W, 48, C_BAR, 0);
    up_button(m.over, 8, 8, 98, 32, LV_SYMBOL_CLOSE "  CANCEL", NULL, on_cancel, NULL);
    up_text(m.over, 124, 12, 300, &lv_font_montserrat_20, C_TEXT, "NEW SOUNDSCAPE");
    lv_obj_t *l;
    up_button(m.over, 8, END - 60, 228, 48, LV_SYMBOL_PLAY "  SAVE & PLAY", NULL, on_save, m.over);
    lv_obj_t *b = up_button(m.over, 244, END - 60, 228, 48, LV_SYMBOL_OK "  SAVE", &l, on_save, NULL);
    up_lit(b, l, true);
    up_text(m.over, 16, 69, 0, &lv_font_montserrat_14, C_MUTED, "SOUND");
    lv_obj_t *k = up_button(m.over, 90, 56, 382, 44, "", &m.kind_l, on_kinds, NULL);
    lv_obj_align(up_text(k, 0, 0, 0, &lv_font_montserrat_14, C_AMBER, LV_SYMBOL_DOWN), LV_ALIGN_RIGHT_MID, -12, 0);
    const int cw = 228, ch = 69 + GROW / 5, step = ch + 7;      /* two columns; the tenth place has the tide */
    for (int i = 0; i < CELLS; i++) {
        lv_obj_t *c = m.cell[i] = up_box(m.over, 8 + i % 2 * (cw + 8), 109 + i / 2 * step, cw, ch, C_ROW, 6);
        m.what[i] = up_text(c, 14, 7, cw - 74, &lv_font_montserrat_14, C_MUTED, "");
        m.val[i] = up_text(c, cw - 104, 7, 90, &lv_font_montserrat_14, C_AMBER, "");
        lv_obj_set_style_text_align(m.val[i], LV_TEXT_ALIGN_RIGHT, 0);
        m.fader[i] = up_fader(c, 22, ch - 25, cw - 44, 0, FULL, on_fader, (void *)(intptr_t)i);
    }
    m.tide = up_button(m.over, 8 + cw + 8, 109 + 4 * step, cw, ch, "FOLLOW THE TIDE", &m.tide_l, on_tide, NULL);
    const int low = 109 + 5 * step + 8;
    up_text(m.over, 16, low + 13, 0, &lv_font_montserrat_14, C_MUTED, "LENGTH");
    for (int k = 0; k < 2; k++) {
        lv_obj_t *s = up_button(m.over, k ? 424 : 90, low, 48, 44, k ? LV_SYMBOL_PLUS : LV_SYMBOL_MINUS, NULL, on_step, k ? m.over : NULL);
        lv_obj_add_event_cb(s, on_step, LV_EVENT_SHORT_CLICKED, k ? m.over : NULL);
        lv_obj_add_event_cb(s, on_step, LV_EVENT_LONG_PRESSED_REPEAT, k ? m.over : NULL);
    }
    m.time_l = up_text(m.over, 142, low + 10, 278, &lv_font_montserrat_20, C_AMBER, "");
    lv_obj_set_style_text_align(m.time_l, LV_TEXT_ALIGN_CENTER, 0);
    up_text(m.over, 16, low + 171, 0, &lv_font_montserrat_14, C_MUTED, "NAME");
    up_button(m.over, 90, low + 158, 382, 44, "", &m.name_l, on_name, NULL);
    lv_obj_set_width(m.name_l, 354);
    lv_obj_set_height(m.name_l, 17);
    lv_label_set_long_mode(m.name_l, LV_LABEL_LONG_MODE_DOTS);
    static const char *const say[LONGS] = { "15 MIN", "1 H", "4 H", "8 H", "24 H", "7 DAYS", "30 DAYS", "49 DAYS" };
    const int lw = (464 - 3 * 8) / 4;
    for (int i = 0; i < LONGS; i++) m.len[i] = up_button(m.over, 8 + i % 4 * (lw + 8), low + 52 + i / 4 * 52, lw, 46, say[i], &m.len_l[i], on_long, (void *)(intptr_t)i);
    up_text(m.over, 16, END - 84, 448, &lv_font_montserrat_14, C_MUTED, "Made while it plays, so even 49 days take hardly any room");
    show();
}
