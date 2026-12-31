#ifndef TD_NO_DECK                          /* a board without the deck screen: see the header */
#include "ui/ui_cassette.h"
#include "ui/ui_parts.h"
#include "ui/ui_stripes.h"
#include "ui/ui_text.h"
#include <math.h>
#include <string.h>

/* what is written by hand; the small print stays printed */
LV_FONT_DECLARE(ui_marker_28)
LV_FONT_DECLARE(ui_marker_22)
LV_FONT_DECLARE(ui_marker_17)
LV_FONT_DECLARE(ui_marker_15)

/* Palette (docs/FEATURES.md §7) */
#define C_SHELL   lv_color_hex(0x2B2A2E)
#define C_SCREW   lv_color_hex(0x55535A)
#define C_LABEL   lv_color_hex(0xF2E8D0)
#define C_RULE    lv_color_hex(0xC9BBA0)
#define C_INK     lv_color_hex(0x1F2A5C)
#define C_INK2    lv_color_hex(0x3A4373)
#define C_SMALL   lv_color_hex(0x7A6F58)
#define C_WINDOW  lv_color_hex(0x15141A)
#define C_TAPE    lv_color_hex(0x3B2A20)
#define C_HUB     lv_color_hex(0xE9E4DA)
#define C_SPINDLE lv_color_hex(0x6B6972)
#define C_FIN     lv_color_hex(0x9C99A3)
#define C_HEAD    lv_color_hex(0x242327)

typedef struct {
    lv_obj_t *side, *mic, *radio, *title, *subtitle, *footer, *type, *left, *art, *art_empty, *art_frame, *stripes;
    lv_obj_t *wound[2], *hub[2];
    lv_image_dsc_t art_dsc;
    uint16_t *art_px;                        /* 80 x 80 */
    int speed;
    uint32_t turn[2], rad[2], at;            /* 1/1000 degree; how far out the tape goes; when they were last turned */
    float progress;
} cassette_t;

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, lv_color_t c, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, c, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);          /* a tap anywhere is one on the cassette */
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, int x, int y, int w, const lv_font_t *font, lv_color_t c, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    if (w > 0) { lv_obj_set_size(l, w, lv_font_get_line_height(font)); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS); }
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, c, 0);
    ui_label(l, s);
    return l;
}

/* What is written by hand crawls when it is too long, or nobody could read the end: it rests at its beginning, then goes round. */
#define CRAWL_REST 2500                      /* ms */
#define CRAWL_PX   40                        /* pixels in a second */

static void crawls(lv_obj_t *l)
{
    static lv_anim_t rest;                   /* LVGL takes the two waits from it, nothing else */
    lv_anim_init(&rest);
    lv_anim_set_delay(&rest, CRAWL_REST);
    lv_anim_set_repeat_delay(&rest, CRAWL_REST);
    lv_anim_set_repeat_count(&rest, LV_ANIM_REPEAT_INFINITE);
    lv_obj_set_style_anim(l, &rest, 0);
    lv_obj_set_style_anim_duration(l, lv_anim_speed(CRAWL_PX), 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
}

static void write_on(lv_obj_t *l, const char *s)
{
    char t[400];
    ui_text(t, sizeof t, s);
    if (!strcmp(lv_label_get_text(l), t)) return;
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);       /* from its beginning, wherever the last one was */
    lv_label_set_text(l, t);
}

/* A hub, as it looks with the cassette in a deck: a white ring with six teeth in the hole of the shell, and in it the
 * deck's spindle with three fins. The right one is driven: its fins push the teeth. The left one is dragged round by the
 * tape and holds back: there the teeth push the fins. Drawn turned by an angle: cheaper than turning a picture. */
#define HUB      58                          /* the hole */
#define TURNS    1200                        /* 1/10 degree: after a third of a turn it looks the same */
#define FROM_L   37                          /* centres of the hubs inside the window */
#define FROM_R   217
#define R_EMPTY  46                          /* tape wound on a hub, from its centre */
#define R_FULL   112
#define EMPTY_MS 1450                        /* a turn with nothing wound on, as on a real one; full it is 3.5 s */
#define PANE_X   76
#define PANE_W   102
#define C_PANE   lv_color_hex(0x6F675B)

static void spoke(lv_layer_t *l, lv_draw_line_dsc_t *d, int cx, int cy, int angle, int from, int to)
{
    const int32_t s = lv_trigo_sin((int16_t)angle), c = lv_trigo_cos((int16_t)angle);
    d->p1.x = cx + (c * from >> LV_TRIGO_SHIFT);
    d->p1.y = cy + (s * from >> LV_TRIGO_SHIFT);
    d->p2.x = cx + (c * to >> LV_TRIGO_SHIFT);
    d->p2.y = cy + (s * to >> LV_TRIGO_SHIFT);
    lv_draw_line(l, d);
}

static void ring(lv_layer_t *l, int cx, int cy, int radius, int width, lv_color_t col)
{
    lv_draw_arc_dsc_t a;
    lv_draw_arc_dsc_init(&a);
    a.center.x = cx;
    a.center.y = cy;
    a.radius = (uint16_t)radius;
    a.width = width;
    a.start_angle = 0;
    a.end_angle = 360;
    a.color = col;
    lv_draw_arc(l, &a);
}

static void hub_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target_obj(e);
    lv_layer_t *l = lv_event_get_layer(e);
    const int turn = (int)(intptr_t)lv_obj_get_user_data(o) / 10;
    lv_area_t in;
    lv_obj_get_coords(o, &in);
    const int cx = in.x1 + HUB / 2, cy = in.y1 + HUB / 2;
    ring(l, cx, cy, 27, 8, C_HUB);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = C_HUB;
    d.width = 5;
    for (int i = 0; i < 6; i++) spoke(l, &d, cx, cy, turn + i * 60, 21, 14);
    d.color = C_FIN;
    d.width = 4;
    d.round_end = 1;
    const int lean = lv_event_get_user_data(e) ? 14 : -14;   /* it turns anticlockwise: behind the tooth, or ahead of it */
    for (int i = 0; i < 3; i++) spoke(l, &d, cx, cy, turn + lean + i * 120, 0, 16);
    ring(l, cx, cy, 9, 9, C_SPINDLE);
    ring(l, cx, cy, 4, 4, C_FIN);
}

static void make_reel(cassette_t *c, int i, lv_obj_t *window, int x)
{
    lv_obj_t *h = c->hub[i] = box(window, x - HUB / 2, 35 - HUB / 2, HUB, HUB, C_WINDOW, LV_RADIUS_CIRCLE);
    lv_obj_add_event_cb(h, hub_draw, LV_EVENT_DRAW_MAIN_END, (void *)(intptr_t)i);
}

/* The tape runs at one speed, so a hub turns the faster the less is wound on it. Anticlockwise, as side A plays. */
static void reels_cb(void *var, int32_t v)
{
    (void)v;
    cassette_t *c = var;
    const uint32_t ms = LV_MIN(lv_tick_elaps(c->at), 100);
    c->at = lv_tick_get();
    for (int i = 0; i < 2; i++) {
        const uint32_t by = ms * (360000u * R_EMPTY / EMPTY_MS) / c->rad[i] * (uint32_t)LV_ABS(c->speed) % (TURNS * 100);
        c->turn[i] = (c->turn[i] + (c->speed < 0 ? by : TURNS * 100 - by)) % (TURNS * 100);
        lv_obj_set_user_data(c->hub[i], (void *)(intptr_t)(c->turn[i] / 100));
        lv_obj_invalidate(c->hub[i]);
    }
}

static void delete_cb(lv_event_t *e)
{
    cassette_t *c = lv_event_get_user_data(e);
    lv_anim_delete(c, reels_cb);
    if (c->art_px) { lv_image_cache_drop(&c->art_dsc); lv_free(c->art_px); }
    lv_free(c);
}

#define TITLE_Y 6
#define TITLE_W 262

lv_obj_t *ui_cassette_create(lv_obj_t *parent)
{
    cassette_t *c = lv_malloc_zeroed(sizeof(cassette_t));
    lv_obj_t *root = box(parent, 0, 0, UI_CASSETTE_W, UI_CASSETTE_H, C_SHELL, 16);
    lv_obj_set_user_data(root, c);
    lv_obj_add_event_cb(root, delete_cb, LV_EVENT_DELETE, c);
    lv_obj_set_style_shadow_width(root, 18, 0);
    lv_obj_set_style_shadow_opa(root, LV_OPA_50, 0);
    lv_obj_set_style_shadow_offset_y(root, 8, 0);

    const int sx[4] = { 7, 443, 7, 443 }, sy[4] = { 7, 7, 273, 273 };
    for (int i = 0; i < 4; i++) box(root, sx[i], sy[i], 10, 10, C_SCREW, LV_RADIUS_CIRCLE);

    lv_obj_t *label = box(root, 20, 14, 420, 186, C_LABEL, 6);
    lv_obj_set_style_clip_corner(label, true, 0);

    lv_obj_t *side_box = box(label, 12, 10, 28, 28, C_LABEL, 4);
    lv_obj_set_style_border_width(side_box, 2, 0);
    lv_obj_set_style_border_color(side_box, C_INK, 0);
    c->side = text(side_box, 0, 0, 0, &ui_marker_22, C_INK, "A");
    lv_obj_center(c->side);
    c->mic = up_mic(side_box, C_INK, C_LABEL);
    lv_obj_set_hidden(c->mic, true);
    c->radio = up_radio(side_box, C_INK, C_LABEL);
    lv_obj_center(c->radio);
    lv_obj_set_hidden(c->radio, true);

    c->title = text(label, 52, TITLE_Y, TITLE_W, &ui_marker_28, C_INK, "");
    box(label, 52, 40, 262, 1, C_RULE, 0);
    c->subtitle = text(label, 52, 45, 262, &ui_marker_15, C_INK2, "");
    box(label, 12, 65, 302, 1, C_RULE, 0);
    crawls(c->title);
    crawls(c->subtitle);

    lv_obj_t *frame = box(label, 328, 8, 80, 80, C_LABEL, 2);
    c->art_empty = box(frame, 0, 0, 80, 80, C_LABEL, 0);
    lv_obj_set_style_border_width(c->art_empty, 2, 0);
    lv_obj_set_style_border_color(c->art_empty, C_RULE, 0);
    lv_obj_t *hint = text(c->art_empty, 0, 0, 0, &lv_font_montserrat_14, C_SMALL, "no cover");
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(hint);
    c->art_frame = frame;
    lv_obj_set_clickable(c->art_empty, false);
    c->art = lv_image_create(frame);
    lv_obj_set_size(c->art, 80, 80);
    lv_obj_set_hidden(c->art, true);

    c->stripes = ui_stripes_create(label, 0, 98, 420, 20);

    lv_obj_t *window = box(label, 80, 94, 260, 76, C_SHELL, 38);
    lv_obj_set_style_border_width(window, 3, 0);
    lv_obj_set_style_border_color(window, lv_color_hex(0xCFC3A8), 0);
    /* between the hubs, a clear pane: how much tape is on each side */
    lv_obj_t *pane = box(window, PANE_X, 13, PANE_W, 44, C_PANE, 3);
    for (int i = 0; i < 2; i++) c->wound[i] = box(pane, 0, 0, 10, 10, C_TAPE, LV_RADIUS_CIRCLE);
    lv_obj_set_clickable(pane, false);
    make_reel(c, 0, window, FROM_L);
    make_reel(c, 1, window, FROM_R);

    c->type = text(label, 12, 154, 64, &lv_font_montserrat_14, C_SMALL, "TYPE I");
    c->footer = text(label, 344, 154, 70, &lv_font_montserrat_14, C_SMALL, "TAPE DECK");
    lv_obj_set_style_text_align(c->footer, LV_TEXT_ALIGN_RIGHT, 0);

    lv_obj_t *head = box(root, 100, 218, 260, 72, C_HEAD, 6);   /* head opening */
    box(head, 34, 30, 16, 16, lv_color_hex(0x0E0D10), LV_RADIUS_CIRCLE);
    box(head, 210, 30, 16, 16, lv_color_hex(0x0E0D10), LV_RADIUS_CIRCLE);
    c->left = text(head, 52, 29, 156, &lv_font_montserrat_14, lv_color_hex(0x9A96A0), "");
    lv_obj_set_style_text_align(c->left, LV_TEXT_ALIGN_CENTER, 0);

    c->progress = 0;
    ui_cassette_set_progress(root, 0);
    return root;
}

void ui_cassette_set_label(lv_obj_t *cas, const char *title, const char *subtitle)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    char t[200];
    ui_text(t, sizeof t, title ? title : "");
    static const lv_font_t *const sizes[] = { &ui_marker_28, &ui_marker_22, &ui_marker_17 };
    const lv_font_t *f = sizes[2];                                                /* a long one is written smaller */
    for (int i = 0; i < 2; i++) {
        lv_point_t size;
        lv_text_get_size(&size, t, sizes[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (size.x <= TITLE_W) { f = sizes[i]; break; }
    }
    if (lv_obj_get_style_text_font(c->title, 0) != f) {
        const int h = lv_font_get_line_height(f);
        lv_obj_set_style_text_font(c->title, f, 0);
        lv_obj_set_height(c->title, h);
        lv_obj_set_y(c->title, TITLE_Y + lv_font_get_line_height(&ui_marker_28) - h);      /* on the same line */
    }
    write_on(c->title, t);
    write_on(c->subtitle, subtitle ? subtitle : "");
}

void ui_cassette_set_side(lv_obj_t *cas, char side)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    char s[2] = { side, 0 };
    ui_label(c->side, s);
}

void ui_cassette_set_radio(lv_obj_t *cas, bool on) { lv_obj_set_hidden(((cassette_t *)lv_obj_get_user_data(cas))->radio, !on); }
void ui_cassette_set_heard(lv_obj_t *cas, bool on) { lv_obj_set_hidden(((cassette_t *)lv_obj_get_user_data(cas))->mic, !on); }

void ui_cassette_set_footer(lv_obj_t *cas, const char *footer)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    ui_label(c->footer, footer ? footer : "");
}

void ui_cassette_set_left(lv_obj_t *cas, const char *left)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    ui_label(c->left, left);
}

void ui_cassette_set_type(lv_obj_t *cas, const char *type)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    ui_label(c->type, type ? type : "");
}

void ui_cassette_set_art(lv_obj_t *cas, const uint16_t *px, int w, int h)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    lv_image_set_src(c->art, NULL);
    lv_image_cache_drop(&c->art_dsc);
    if (px && !c->art_px) c->art_px = lv_malloc(80 * 80 * 2);
    const bool ok = px && c->art_px && w > 0 && h > 0 && w <= 80 && h <= 80;
    if (ok) {
        memcpy(c->art_px, px, (size_t)(w * h * 2));
        memset(&c->art_dsc, 0, sizeof c->art_dsc);
        c->art_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        c->art_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        c->art_dsc.header.w = (uint32_t)w;
        c->art_dsc.header.h = (uint32_t)h;
        c->art_dsc.header.stride = (uint32_t)w * 2;
        c->art_dsc.data = (const uint8_t *)c->art_px;
        c->art_dsc.data_size = (uint32_t)(w * h * 2);
        lv_image_set_src(c->art, &c->art_dsc);
    }
    lv_obj_set_hidden(c->art, !ok);
    lv_obj_set_hidden(c->art_empty, ok);
}

lv_obj_t *ui_cassette_photo(lv_obj_t *cas) { return ((cassette_t *)lv_obj_get_user_data(cas))->art_frame; }

void ui_cassette_set_stripes(lv_obj_t *cas, const stripes_t *s)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    ui_stripes_set(c->stripes, s);
}

void ui_cassette_set_spinning(lv_obj_t *cas, int speed)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    if (c->speed == speed) return;
    c->speed = speed;
    lv_anim_delete(c, reels_cb);
    if (!speed) return;
    c->at = lv_tick_get();
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, c);
    lv_anim_set_exec_cb(&a, reels_cb);
    lv_anim_set_values(&a, 0, 10000);         /* only a clock: each hub has its own speed */
    lv_anim_set_duration(&a, 10000);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

void ui_cassette_set_progress(lv_obj_t *cas, float p)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    if (p < 0) p = 0;
    if (p > 1) p = 1;
    c->progress = p;
    const float on[2] = { 1 - p, p };                       /* what leaves one side comes on the other: areas, not widths */
    for (int i = 0; i < 2; i++) {
        const int rad = (int)(sqrtf(R_EMPTY * R_EMPTY + on[i] * (R_FULL * R_FULL - R_EMPTY * R_EMPTY)) + 0.5f);
        c->rad[i] = (uint32_t)rad;
        lv_obj_set_size(c->wound[i], 2 * rad, 2 * rad);
        lv_obj_set_pos(c->wound[i], (i ? FROM_R : FROM_L) - PANE_X - rad, 22 - rad);
    }
}
#endif
