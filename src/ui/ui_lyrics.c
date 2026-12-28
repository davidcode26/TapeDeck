#include "ui/ui_lyrics.h"
#include "audio/ear.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include <stdio.h>
#include <string.h>

#define PREV 2                               /* one more than there is room for: it glides out */
#define NEXT 5                               /* down to the edge, so that they glide in from there */
#define LINES (PREV + 1 + NEXT)
#define APART 16
#define NOW_Y 56
#define NOW_H 138                            /* three rows of the large type */
#define GLIDE_MS 350
#define C_WAIT lv_color_hex(0x7D5E30)        /* amber, not lit yet */
#define GAP_MS 5000                          /* a pause this long gets a count-in */

/* the deck's, and the one in the window: `y` is the one at work */
typedef struct {
    lv_obj_t *box, *at[LINES], *now, *plain_box, *plain;     /* now: at[PREV], always at NOW_Y */
    int32_t   is[LINES];                     /* which line of the song each shows, -1: none */
    int32_t   top[LINES], off;               /* where they belong, and how far they still have to glide */
    lyrics_t  l;
    int32_t   shown;                         /* line, or -2: nothing drawn yet */
    int       dots;
    uint32_t  sung;                          /* bytes of the line */
} view_t;
static view_t s_view[2], *s_y = &s_view[0];
#define y (*s_y)

static lv_obj_t *line(const lv_font_t *f, lv_color_t c)
{
    lv_obj_t *l = up_text(y.box, 0, 0, 0, f, c, "");
    lv_obj_set_width(l, 436);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 0);
    return l;
}

/* ---- the lines glide up, when the next one is being sung ---- */
static void glide_cb(void *var, int32_t off)
{
    view_t *v = var;
    v->off = off;
    for (int k = 0; k < LINES; k++) lv_obj_set_y(v->at[k], v->top[k] + off);
}

static int32_t middle(int k) { return y.top[k] + lv_obj_get_height(y.at[k]) / 2; }

/* The line being sung in the largest type that has room for all of it */
static void fit(void)
{
    static const lv_font_t *const f[] = { &lv_font_montserrat_40, &lv_font_montserrat_28, &lv_font_montserrat_20 };
    for (int i = 0; i < 3; i++) {
        if (lv_obj_get_style_text_font(y.now, 0) != f[i]) lv_obj_set_style_text_font(y.now, f[i], 0);
        lv_obj_update_layout(y.box);
        if (lv_obj_get_height(y.now) <= NOW_H) return;
    }
}

/* Which lines are shown has changed. One that was there before starts from where it was; after a long jump there is none. */
static void arrange(const int32_t is[LINES])
{
    int32_t was[LINES], old[LINES];
    for (int k = 0; k < LINES; k++) { was[k] = y.is[k]; old[k] = middle(k) + y.off; y.is[k] = is[k]; }
    for (int k = 0; k < LINES; k++) if (k != PREV) ui_label(y.at[k], is[k] < 0 ? "" : y.l.line[is[k]].text);
    fit();
    y.top[PREV] = NOW_Y;
    for (int k = PREV - 1; k >= 0; k--) y.top[k] = y.top[k + 1] - APART - lv_obj_get_height(y.at[k]);
    for (int k = PREV + 1; k < LINES; k++) y.top[k] = y.top[k - 1] + lv_obj_get_height(y.at[k - 1]) + APART;
    int32_t from = 0;
    static const int by[] = { PREV, PREV - 1, PREV + 1 };          /* in a pause the one before or after it leads */
    for (int n = 0, found = 0; n < 3 && !found; n++)
        for (int k = 0; k < LINES && !found; k++)
            if (is[by[n]] >= 0 && was[k] == is[by[n]]) { from = old[k] - middle(by[n]); found = 1; }
    lv_anim_delete(s_y, glide_cb);
    glide_cb(s_y, from);
    if (!from) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_y);
    lv_anim_set_exec_cb(&a, glide_cb);
    lv_anim_set_values(&a, from, 0);
    lv_anim_set_duration(&a, GLIDE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

lv_obj_t *ui_lyrics_create(lv_obj_t *p)
{
    y.box = up_box(p, 0, 0, lv_pct(100), lv_pct(100), lv_color_hex(0x0E0D10), 12);
    for (int k = 0; k < PREV; k++) {
        y.at[k] = line(&lv_font_montserrat_20, lv_color_hex(0x6E6A75));
        lv_label_set_long_mode(y.at[k], LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(y.at[k], 24);
    }
    y.at[PREV] = y.now = line(&lv_font_montserrat_40, C_AMBER);
    lv_obj_set_style_text_color(y.now, C_AMBER, LV_PART_SELECTED);           /* what has been sung, of a line timed word by word */
    lv_obj_set_style_bg_color(y.now, lv_color_hex(0x0E0D10), LV_PART_SELECTED);
    for (int i = 0; i < NEXT; i++) y.at[PREV + 1 + i] = line(&lv_font_montserrat_20, i ? C_MUTED : C_TEXT);
    for (int k = 0; k < LINES; k++) y.is[k] = -1;
    y.plain_box = up_box(p, 0, 0, lv_pct(100), lv_pct(100), lv_color_hex(0x0E0D10), 12);
    lv_obj_set_scrollable(y.plain_box, true);
    lv_obj_set_clickable(y.plain_box, true);
    lv_obj_set_scroll_dir(y.plain_box, LV_DIR_VER);
    lv_obj_set_style_pad_all(y.plain_box, 16, 0);
    y.plain = up_text(y.plain_box, 0, 0, 0, &lv_font_montserrat_20, C_TEXT, "");
    lv_obj_set_width(y.plain, 428);
    lv_label_set_long_mode(y.plain, LV_LABEL_LONG_MODE_WRAP);
    y.shown = -2;
    return y.box;
}

bool ui_lyrics_have(void) { return y.l.n != 0; }
void ui_lyrics_room(int high) { lv_obj_set_height(y.plain_box, high); }
bool ui_lyrics_timed(void) { return y.l.n && y.l.timed; }

void ui_lyrics_set(lyrics_t *l)
{
    lyrics_free(&y.l);
    if (l) { y.l = *l; memset(l, 0, sizeof *l); }
    y.shown = -2;
    y.dots = 0;
    for (int k = 0; k < LINES; k++) y.is[k] = -1;                 /* the new words don't glide in from the old ones */
    bool plain = y.l.n && !y.l.timed;
    lv_obj_set_hidden(y.plain_box, !plain);
    if (!plain) { ui_label(y.plain, ""); return; }
    lv_label_set_text(y.plain, "");
    char b[256];
    size_t room = 16000;                               /* about 400 lines: a label this long is slow enough */
    for (uint32_t i = 0; i < y.l.n; i++) {
        ui_text(b, sizeof b, y.l.line[i].text);
        size_t n = strlen(b) + 1;
        if (n > room) break;
        room -= n;
        lv_label_ins_text(y.plain, LV_LABEL_POS_LAST, b);
        lv_label_ins_text(y.plain, LV_LABEL_POS_LAST, "\n");
    }
    lv_obj_scroll_to_y(y.plain_box, 0, LV_ANIM_OFF);
}

/* The first n bytes of the line light up, the rest waits. On the screen some characters are spelled with more or fewer. */
static void light(const lyric_t *l, uint32_t n)
{
    char all[512], b[512];
    snprintf(all, sizeof all, "%.*s", (int)n, l->text);
    ui_text(b, sizeof b, all);
    uint32_t chars = 0;
    for (const char *p = b; *p; p++) chars += (*p & 0xC0) != 0x80;
    lv_label_set_text_selection_start(y.now, chars ? 0 : LV_LABEL_TEXT_SELECTION_OFF);
    lv_label_set_text_selection_end(y.now, chars ? chars : LV_LABEL_TEXT_SELECTION_OFF);
}

void ui_lyrics_at(uint32_t ms)
{
    if (!y.l.timed) return;
    int32_t i = lyrics_at(&y.l, ms);
    bool rest = i < 0 || !y.l.line[i].text[0];
    int dots = 0;
    if (rest && (uint32_t)(i + 1) < y.l.n) {           /* three, two, one */
        uint32_t left = y.l.line[i + 1].ms - ms, from = i < 0 ? 0 : y.l.line[i].ms;
        if (left <= 3000 && y.l.line[i + 1].ms - from >= GAP_MS) dots = (int)(left / 1000) + 1;
        if (dots > 3) dots = 3;
    }
    const bool by_word = !rest && y.l.line[i].words;
    const uint32_t sung = by_word ? lyrics_sung(&y.l.line[i], ms) : 0;
    if (i == y.shown && dots == y.dots) {
        if (sung != y.sung) light(&y.l.line[i], y.sung = sung);
        return;
    }
    y.shown = i;
    y.dots = dots;
    y.sung = sung;
    lv_obj_set_style_text_color(y.now, by_word ? C_WAIT : C_AMBER, 0);
    static const char *const d[] = { "", "\xE2\x80\xA2", "\xE2\x80\xA2 \xE2\x80\xA2", "\xE2\x80\xA2 \xE2\x80\xA2 \xE2\x80\xA2" };
    ui_label(y.now, rest ? d[dots] : y.l.line[i].text);
    light(&y.l.line[rest ? 0 : i], sung);
    int32_t is[LINES], k = i;
    is[PREV] = i;
    for (int n = PREV - 1; n >= 0; n--) {
        do k--; while (k >= 0 && !y.l.line[k].text[0]);
        is[n] = k < 0 ? (k = -1) : k;
    }
    k = i;
    for (int n = PREV + 1; n < LINES; n++) {
        do k++; while ((uint32_t)k < y.l.n && !y.l.line[k].text[0]);
        is[n] = (uint32_t)k < y.l.n ? k : (k = (int32_t)y.l.n, -1);
    }
    arrange(is);
}

/* ---- the window ---- */
#define WIN_Y 124
#define WIN_H 330
static struct { lv_obj_t *over, *title, *artist; lv_timer_t *t; uint32_t begin; } w;

static void win_tick(lv_timer_t *t)
{
    (void)t;
    s_y = &s_view[1];
    ui_lyrics_at(lv_tick_elaps(w.begin));
    s_y = &s_view[0];
}
bool ui_lyrics_window_open(void) { return w.over != NULL; }
void ui_lyrics_window_close(void)
{
    if (!w.over) return;
    s_y = &s_view[1];
    lyrics_free(&y.l);
    lv_anim_delete(s_y, glide_cb);
    memset(s_y, 0, sizeof *s_y);
    s_y = &s_view[0];
    lv_timer_delete(w.t);
    lv_obj_delete(w.over);
    memset(&w, 0, sizeof w);
}
static void win_gone(void *arg) { (void)arg; ui_lyrics_window_close(); }
static void win_close_cb(lv_event_t *e)                      /* by hand: then the ear stops listening, too, or the next song would open it again */
{
    if (lv_event_get_target(e) != lv_event_get_current_target(e)) return;
    ear_ask(false);
    lv_async_call(win_gone, NULL);
}

void ui_lyrics_window(lyrics_t *l, const char *title, const char *artist, uint32_t ms, bool open)
{
    char b[256];
    if (!w.over && !open) { lyrics_free(l); return; }
    const bool fresh = !w.over;
    if (fresh) {
        w.over = up_box(lv_layer_top(), 0, 0, UI_UP_W, UI_UP_H, lv_color_black(), 0);
        lv_obj_move_to_index(w.over, 0);                     /* under the dark screen */
        lv_obj_set_style_bg_opa(w.over, LV_OPA_80, 0);
        lv_obj_set_clickable(w.over, true);                  /* beside the window closes it, as its X does */
        lv_obj_add_event_cb(w.over, win_close_cb, LV_EVENT_CLICKED, NULL);
        w.title = up_text(w.over, 16, 54, UI_UP_W - 80, &lv_font_montserrat_28, C_AMBER, "");
        w.artist = up_text(w.over, 16, 92, UI_UP_W - 80, &lv_font_montserrat_20, C_TEXT, "");
        up_button(w.over, UI_UP_W - 56, 60, 48, 48, LV_SYMBOL_CLOSE, NULL, win_close_cb, NULL);
        lv_obj_t *win = up_box(w.over, 8, WIN_Y, UI_UP_W - 16, WIN_H, C_BAR, 12);
        lv_obj_set_style_border_width(win, 2, 0);
        lv_obj_set_style_border_color(win, C_AMBER, 0);
        s_y = &s_view[1];
        ui_lyrics_create(win);
        s_y = &s_view[0];
        w.t = lv_timer_create(win_tick, 40, NULL);
    }
    ui_text(b, sizeof b, title);
    ui_label(w.title, b);
    ui_text(b, sizeof b, artist);
    ui_label(w.artist, b);
    w.begin = lv_tick_get() - ms;
    s_y = &s_view[1];
    ui_lyrics_set(l);
    s_y = &s_view[0];
    win_tick(NULL);
}
