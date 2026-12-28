#include "ui/ui_lyrics.h"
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

/* the deck's, and the one on the search screen: `y` is the one at work */
typedef struct {
    lv_obj_t *box, *at[LINES], *now, *plain_box, *plain;     /* now: at[PREV], always at NOW_Y */
    int32_t   is[LINES];                     /* which line of the song each shows, -1: none */
    int32_t   top[LINES], off;               /* where they belong, and how far they still have to glide */
    lyrics_t  l;
    bool      lent;                          /* the panel has the deck's: not its own to free */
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
    if (s_y == &s_view[0] && s_view[1].lent) memset(&s_view[1].l, 0, sizeof s_view[1].l);      /* they go now */
    if (!y.lent) lyrics_free(&y.l);
    y.lent = false;
    memset(&y.l, 0, sizeof y.l);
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

/* ---- the panel ---- */
void ui_lyrics_panel_create(lv_obj_t *parent)
{
    s_y = &s_view[1];
    ui_lyrics_create(parent);
    ui_lyrics_set(NULL);
    s_y = &s_view[0];
}
bool ui_lyrics_panel_set(lyrics_t *l)
{
    lyrics_t w = l ? *l : s_view[0].l;
    s_y = &s_view[1];
    ui_lyrics_set(&w);
    y.lent = !l;
    const bool have = y.l.n != 0;
    s_y = &s_view[0];
    if (l) memset(l, 0, sizeof *l);
    return have;
}
void ui_lyrics_panel_at(uint32_t ms) { s_y = &s_view[1]; ui_lyrics_at(ms); s_y = &s_view[0]; }
