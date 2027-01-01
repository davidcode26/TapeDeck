#include "lib/library.h"
#include "server/decks.h"
#include <math.h>
#include "ui/ui_parts.h"
#include "ui/ui_text.h"

lv_obj_t *up_box(lv_obj_t *p, int x, int y, int w, int h, lv_color_t bg, int radius)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);
    return o;
}

lv_obj_t *up_mic(lv_obj_t *p, lv_color_t ink, lv_color_t paper)
{
    lv_obj_t *m = up_box(p, 0, 0, 24, 24, paper, 0);
    up_box(m, 9, 2, 6, 11, ink, 3);
    lv_obj_t *cup = up_box(m, 6, 6, 12, 11, paper, 6);
    lv_obj_set_style_bg_opa(cup, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cup, 2, 0);
    lv_obj_set_style_border_color(cup, ink, 0);
    lv_obj_set_style_border_side(cup, LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT | LV_BORDER_SIDE_BOTTOM, 0);
    up_box(m, 11, 17, 2, 3, ink, 0);
    up_box(m, 8, 20, 8, 2, ink, 0);
    return m;
}

/* ---- the sender: a dot, and two waves to each side ---- */
#define AIR   0xF8E0
#define NO_AIR 0xF8E1
#define AIR_W 21
#define AIR_H 13
static bool in_air(float x, float y)
{
    const float r = sqrtf(x * x + y * y);
    return r < 2.1f || (fabsf(y) < fabsf(x) * 1.05f && ((r > 4.6f && r < 6.2f) || (r > 8.4f && r < 10.0f)));
}
static bool in_no_air(float x, float y)                      /* a slash, and a gap along it */
{
    const float off = (x + y) * 0.70710678f, along = fabsf(x - y) * 0.70710678f;
    return fabsf(off) < 2.2f && along < 8.6f ? fabsf(off) < 0.85f : in_air(x, y);
}
static bool glyph(const lv_font_t *f, lv_font_glyph_dsc_t *g, uint32_t c, uint32_t next)
{
    (void)f;
    if (c != AIR && c != NO_AIR) return lv_font_montserrat_14.get_glyph_dsc(&lv_font_montserrat_14, g, c, next);
    g->adv_w = AIR_W + 1;
    g->box_w = AIR_W;
    g->box_h = AIR_H;
    g->ofs_x = 0;
    g->ofs_y = -1;
    g->format = LV_FONT_GLYPH_FORMAT_A8;
    g->gid.index = c;
    return true;
}
static const void *bitmap(lv_font_glyph_dsc_t *g, lv_draw_buf_t *b)
{
    if ((g->gid.index != AIR && g->gid.index != NO_AIR) || g->box_w != AIR_W) return lv_font_montserrat_14.get_glyph_bitmap(g, b);
    bool (*const in)(float, float) = g->gid.index == AIR ? in_air : in_no_air;
    for (int y = 0; y < AIR_H; y++) for (int x = 0; x < AIR_W; x++) {
        int n = 0;
        for (int k = 0; k < 16; k++) n += in((float)x + (float)(k & 3) * 0.25f + 0.125f - AIR_W / 2.0f, (float)y + (float)(k >> 2) * 0.25f + 0.125f - AIR_H / 2.0f);
        b->data[y * (int)b->header.stride + x] = (uint8_t)(n * 255 / 16);
    }
    return b;
}
const lv_font_t *up_font_14(void)
{
    static lv_font_t f;
    if (!f.line_height) { f = lv_font_montserrat_14; f.get_glyph_dsc = glyph; f.get_glyph_bitmap = bitmap; f.static_bitmap = 0; }
    return &f;
}
/* on the air: the sender, on a patch that hides what is below */
lv_obj_t *up_radio(lv_obj_t *p, lv_color_t ink, lv_color_t paper)
{
    lv_obj_t *m = up_box(p, 0, 0, 24, 24, paper, 0);
    lv_obj_t *l = lv_label_create(m);
    lv_obj_set_style_text_font(l, up_font_14(), 0);
    lv_obj_set_style_text_color(l, ink, 0);
    lv_label_set_text(l, UP_AIR);
    lv_obj_center(l);
    return m;
}
const char *up_sign(uint32_t id) { return !library_served(id) ? "" : library_lent(id) ? decks_reach(id) ? UP_AIR "  " : UP_NO_AIR "  " : LV_SYMBOL_WIFI "  "; }

lv_obj_t *up_text(lv_obj_t *p, int x, int y, int w, const lv_font_t *f, lv_color_t c, const char *s)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_pos(l, x, y);
    if (w) { lv_obj_set_size(l, w, lv_font_get_line_height(f)); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS); }
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    ui_label(l, s);
    return l;
}

lv_obj_t *up_button(lv_obj_t *p, int x, int y, int w, int h, const char *s, lv_obj_t **label, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *b = up_box(p, x, y, w, h, C_FACE, 4);
    lv_obj_set_clickable(b, true);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, C_AMBER3, 0);
    lv_obj_set_style_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, arg);
    lv_obj_t *l = up_text(b, 0, 0, 0, up_font_14(), C_AMBER, s);        /* with the sender in it */
    lv_obj_center(l);
    if (label) *label = l;
    return b;
}

void up_lit(lv_obj_t *b, lv_obj_t *l, bool on)
{
    lv_obj_set_style_bg_color(b, on ? C_AMBER : C_FACE, 0);
    if (l) lv_obj_set_style_text_color(l, on ? C_FACE : C_AMBER, 0);
}

lv_obj_t *up_fader(lv_obj_t *p, int x, int y, int w, int lo, int hi, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *s = lv_slider_create(p);
    lv_obj_set_pos(s, x, y);
    lv_obj_set_size(s, w, 6);
    lv_obj_set_ext_click_area(s, 18);
    lv_slider_set_range(s, lo, hi);
    lv_obj_set_style_bg_color(s, lv_color_hex(0x3A3940), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(s, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, C_KEY, LV_PART_KNOB);
    lv_obj_set_style_radius(s, 3, LV_PART_KNOB);
    lv_obj_set_style_pad_hor(s, 7, LV_PART_KNOB);
    lv_obj_set_style_pad_ver(s, 12, LV_PART_KNOB);
    lv_obj_set_style_border_width(s, 2, LV_PART_KNOB);
    lv_obj_set_style_border_color(s, lv_color_hex(0x6E6A75), LV_PART_KNOB);
    lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, arg);
    return s;
}

/* ---- recycled list ---- */
static int32_t height(const up_list_t *l, uint32_t n) { return (int32_t)((n + (uint32_t)l->cols - 1) / (uint32_t)l->cols) * l->rh; }

static void layout(up_list_t *l, bool all)
{
    int32_t y = lv_obj_get_scroll_y(l->box);
    uint32_t first = y > 0 ? (uint32_t)(y / l->rh * l->cols) : 0;
    for (uint32_t k = 0; k < UL_ROWS; k++) {
        uint32_t i = first + k;
        int r = (int)(i % UL_ROWS);
        if (i >= l->n) {
            if (l->at[r] != UINT32_MAX) lv_obj_set_hidden(l->row[r], true);
            l->at[r] = UINT32_MAX;
            continue;
        }
        if (!all && l->at[r] == i) continue;
        if (l->at[r] == UINT32_MAX) lv_obj_set_hidden(l->row[r], false);
        l->at[r] = i;
        lv_obj_set_pos(l->row[r], l->cols == 2 && i & 1 ? lv_obj_get_style_width(l->row[r], 0) + 6 : 0, (int32_t)(i / (uint32_t)l->cols) * l->rh);
        l->fill(r, i);
    }
}

static void on_scroll(lv_event_t *e) { layout(lv_event_get_user_data(e), false); }

void up_list_init(up_list_t *l, lv_obj_t *p, int x, int y, int w, int h, int row_h, void (*fill)(int, uint32_t))
{
    l->rh = row_h;
    l->cols = 1;
    l->fill = fill;
    l->box = up_box(p, x, y, w, h, C_FACE, 0);
    lv_obj_set_scrollable(l->box, true);
    lv_obj_set_clickable(l->box, true);
    lv_obj_set_scroll_dir(l->box, LV_DIR_VER);
    lv_obj_add_event_cb(l->box, on_scroll, LV_EVENT_SCROLL, l);
    l->space = up_box(l->box, 0, 0, 1, 1, C_FACE, 0);
    for (int i = 0; i < UL_ROWS; i++) {
        l->row[i] = up_box(l->box, 0, 0, w, row_h - 6, C_ROW, 6);
        lv_obj_set_hidden(l->row[i], true);
        l->at[i] = UINT32_MAX;
    }
}

void up_list_two(up_list_t *l)
{
    l->cols = 2;
    for (int i = 0; i < UL_ROWS; i++) lv_obj_set_width(l->row[i], (lv_obj_get_style_width(l->box, 0) - 6) / 2);
}

void up_list_set(up_list_t *l, uint32_t n)
{
    if (n != l->n) {
        l->n = n;
        lv_obj_set_height(l->space, n ? height(l, n) : 1);
        lv_obj_update_layout(l->box);
        int32_t most = height(l, n) - lv_obj_get_height(l->box);
        if (most < 0) most = 0;
        if (lv_obj_get_scroll_y(l->box) > most) lv_obj_scroll_to_y(l->box, most, LV_ANIM_OFF);
    }
    layout(l, true);
}

void up_list_to(up_list_t *l, uint32_t i)
{
    lv_obj_update_layout(l->box);
    int32_t most = height(l, l->n) - lv_obj_get_height(l->box), y = (int32_t)(i / (uint32_t)l->cols) * l->rh;
    lv_obj_scroll_to_y(l->box, y > most ? (most > 0 ? most : 0) : y, LV_ANIM_OFF);
    layout(l, true);
}

/* ---- typing ---- */
lv_obj_t *up_field(lv_obj_t *p, int x, int y, int w, int h, uint32_t max)
{
    lv_obj_t *t = lv_textarea_create(p);
    lv_textarea_set_one_line(t, true);
    lv_textarea_set_max_length(t, max);
    lv_obj_set_pos(t, x, y);
    lv_obj_set_size(t, w, h);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0x1F2A5C), 0);
    lv_obj_set_style_bg_color(t, lv_color_hex(0xF2E8D0), 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(t, 4, 0);
    lv_obj_set_style_border_width(t, 3, 0);
    lv_obj_set_style_pad_hor(t, 10, 0);
    lv_obj_set_style_pad_ver(t, (h - 30) / 2, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0x8A7C64), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_color(t, lv_color_hex(0x1F2A5C), LV_PART_CURSOR | LV_STATE_FOCUSED);
    return t;
}

lv_obj_t *up_keys(lv_obj_t *p, int y, int h)
{
    lv_obj_t *k = lv_keyboard_create(p);
    lv_obj_set_align(k, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(k, 0, y);
    lv_obj_set_size(k, lv_pct(100), h);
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
#ifdef TD_ANY_WIDTH
    if (ui_own_keys) { lv_obj_set_style_opa(k, LV_OPA_TRANSP, 0); lv_obj_set_clickable(k, false); }      /* it is only there to say which field is typed into */
#endif
    return k;
}

/* ---- the filter ---- */
/* A funnel, which the symbols of the font don't have: drawn here once, 18 by 18, as how much of each dot is covered. It takes the
 * colour it is given (image_recolor) */
#define FUNNEL 18
static const lv_image_dsc_t *funnel_pic(void)
{
    static uint8_t px[FUNNEL * FUNNEL];
    static lv_image_dsc_t d;
    if (d.data) return &d;
    for (int y = 0; y < FUNNEL; y++) {
        /* a rim, the cone below it down to the neck, then the spout, cut slanted at its end */
        const float half = y < 2 ? 8.5f : y < 10 ? 8.5f - (float)(y - 2) * 0.875f : 1.6f;
        for (int x = 0; x < FUNNEL; x++) {
            const float dx = fabsf((float)x + 0.5f - FUNNEL / 2.0f), in = half - dx + 0.5f;
            const bool cut = y >= 15 && x + 0.5f > FUNNEL / 2.0f + 1.6f - (float)(y - 14) * 1.1f;
            px[y * FUNNEL + x] = cut || in <= 0 ? 0 : in >= 1 ? 255 : (uint8_t)(in * 255);
        }
    }
    d = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = FUNNEL, .h = FUNNEL, .stride = FUNNEL }, .data_size = sizeof px, .data = px };
    return &d;
}
lv_obj_t *up_funnel(lv_obj_t *button)
{
    lv_obj_t *f = lv_image_create(button);
    lv_image_set_src(f, funnel_pic());
    lv_obj_set_style_image_recolor(f, C_AMBER, 0);
    lv_obj_set_style_image_recolor_opa(f, LV_OPA_COVER, 0);
    lv_obj_align(f, LV_ALIGN_LEFT_MID, 8, 0);
    return f;
}

/* ---- a little cassette, flat: drawn here once as how much of each dot is covered, and coloured where it is shown ---- */
#define TAPE_W 24
#define TAPE_H 16
static const lv_image_dsc_t *tape_pic(void)
{
    static uint8_t px[TAPE_W * TAPE_H];
    static lv_image_dsc_t d;
    if (d.data) return &d;
    for (int y = 0; y < TAPE_H; y++) for (int x = 0; x < TAPE_W; x++) {
        const bool corner = (x == 0 || x == TAPE_W - 1) && (y == 0 || y == TAPE_H - 1);
        const bool window = x >= 4 && x <= 19 && y >= 3 && y <= 9;                 /* the label's window, with the two reels in it */
        const int dl = (x - 8) * (x - 8) + (y - 6) * (y - 6), dr = (x - 15) * (x - 15) + (y - 6) * (y - 6);
        const bool reel = dl <= 5 || dr <= 5, hub = dl == 0 || dr == 0;
        const bool foot = y >= 12 && x >= 6 + (15 - y) && x <= 17 - (15 - y);        /* where the heads reach in */
        px[y * TAPE_W + x] = corner ? 0 : window ? (reel && !hub ? 255 : 0) : foot ? 90 : 255;
    }
    d = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = TAPE_W, .h = TAPE_H, .stride = TAPE_W }, .data_size = sizeof px, .data = px };
    return &d;
}

lv_obj_t *up_tape_icon(lv_obj_t *button, lv_obj_t *label)
{
    lv_obj_t *i = lv_image_create(button);
    lv_image_set_src(i, tape_pic());
    lv_obj_set_style_image_recolor(i, C_AMBER, 0);
    lv_obj_set_style_image_recolor_opa(i, LV_OPA_COVER, 0);
    lv_obj_set_clickable(i, false);
    int32_t w = 0;                                          /* the two as one, in the middle, whatever the button's edges are */
    if (label) { lv_obj_update_layout(label); w = lv_obj_get_width(label); lv_obj_set_style_translate_x(label, (TAPE_W + 6) / 2, 0); }
    if (label) lv_obj_align(i, LV_ALIGN_CENTER, -(w + 6) / 2, 0); else lv_obj_center(i);
    return i;
}
