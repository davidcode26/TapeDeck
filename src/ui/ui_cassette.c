#include "ui/ui_cassette.h"
#include "ui/ui_text.h"
#include "esp_heap_caps.h"
#include <string.h>

/* Palette (docs/FEATURES.md §7) */
#define C_SHELL   lv_color_hex(0x2B2A2E)
#define C_SCREW   lv_color_hex(0x55535A)
#define C_LABEL   lv_color_hex(0xF2E8D0)
#define C_RULE    lv_color_hex(0xC9BBA0)
#define C_RED     lv_color_hex(0xE0533D)
#define C_ORANGE  lv_color_hex(0xF29A3A)
#define C_INK     lv_color_hex(0x1F2A5C)
#define C_INK2    lv_color_hex(0x3A4373)
#define C_SMALL   lv_color_hex(0x7A6F58)
#define C_WINDOW  lv_color_hex(0x15141A)
#define C_TAPE    lv_color_hex(0x3B2A20)
#define C_HUB     lv_color_hex(0xE9E4DA)
#define C_HEAD    lv_color_hex(0x242327)

typedef struct {
    lv_obj_t *side, *title, *subtitle, *footer, *type, *art, *art_empty;
    lv_obj_t *wound[2], *hub[2];
    lv_image_dsc_t art_dsc;
    uint8_t *art_data;
    lv_draw_buf_t *art_small;
    bool spinning, fast;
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

/* A reel: wound tape (brown disc, size = amount of tape) around a hub with teeth. */
static void make_reel(cassette_t *c, int i, lv_obj_t *window, int x)
{
    lv_obj_t *slot = box(window, x, 5, 60, 60, C_WINDOW, 0);
    lv_obj_set_style_bg_opa(slot, LV_OPA_TRANSP, 0);
    c->wound[i] = box(slot, 0, 0, 46, 46, C_TAPE, LV_RADIUS_CIRCLE);
    lv_obj_center(c->wound[i]);
    c->hub[i] = box(slot, 0, 0, 30, 30, C_HUB, LV_RADIUS_CIRCLE);
    lv_obj_center(c->hub[i]);
    lv_obj_set_style_transform_pivot_x(c->hub[i], 15, 0);
    lv_obj_set_style_transform_pivot_y(c->hub[i], 15, 0);
    lv_obj_t *hole = box(c->hub[i], 8, 8, 14, 14, C_WINDOW, LV_RADIUS_CIRCLE);
    (void)hole;
    /* teeth: visible rotation */
    box(c->hub[i], 13, 6, 4, 5, C_HUB, 0);
    box(c->hub[i], 13, 19, 4, 5, C_HUB, 0);
    box(c->hub[i], 6, 13, 5, 4, C_HUB, 0);
    box(c->hub[i], 19, 13, 5, 4, C_HUB, 0);
}

static void spin_cb(void *obj, int32_t v) { lv_obj_set_style_transform_rotation(obj, v, 0); }

static void delete_cb(lv_event_t *e)
{
    cassette_t *c = lv_event_get_user_data(e);
    lv_anim_delete(c->hub[0], spin_cb);
    lv_anim_delete(c->hub[1], spin_cb);
    if (c->art_data) { lv_image_cache_drop(&c->art_dsc); heap_caps_free(c->art_data); }
    if (c->art_small) lv_draw_buf_destroy(c->art_small);
    lv_free(c);
}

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
    c->side = text(side_box, 0, 0, 0, &lv_font_montserrat_20, C_INK, "A");
    lv_obj_center(c->side);

    /* TODO(M4): marker-style handwriting font converted with lv_font_conv */
    c->title = text(label, 52, 8, 262, &lv_font_montserrat_28, C_INK, "");
    box(label, 52, 40, 262, 1, C_RULE, 0);
    c->subtitle = text(label, 52, 44, 262, &lv_font_montserrat_14, C_INK2, "");
    box(label, 12, 65, 302, 1, C_RULE, 0);

    lv_obj_t *frame = box(label, 328, 8, 80, 80, C_LABEL, 2);
    c->art_empty = box(frame, 0, 0, 80, 80, C_LABEL, 0);
    lv_obj_set_style_border_width(c->art_empty, 2, 0);
    lv_obj_set_style_border_color(c->art_empty, C_RULE, 0);
    lv_obj_t *hint = text(c->art_empty, 0, 0, 0, &lv_font_montserrat_14, C_SMALL, "art\ngoes here");
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(hint);
    c->art = lv_image_create(frame);
    lv_obj_set_size(c->art, 80, 80);
    lv_obj_set_hidden(c->art, true);

    box(label, 0, 98, 420, 10, C_RED, 0);
    box(label, 0, 108, 420, 10, C_ORANGE, 0);

    lv_obj_t *window = box(label, 80, 94, 260, 76, C_WINDOW, 38);
    lv_obj_set_style_border_width(window, 3, 0);
    lv_obj_set_style_border_color(window, lv_color_hex(0xCFC3A8), 0);
    make_reel(c, 0, window, 7);
    make_reel(c, 1, window, 187);

    c->type = text(label, 12, 154, 64, &lv_font_montserrat_14, C_SMALL, "TYPE I");
    c->footer = text(label, 344, 154, 70, &lv_font_montserrat_14, C_SMALL, "TAPE DECK");
    lv_obj_set_style_text_align(c->footer, LV_TEXT_ALIGN_RIGHT, 0);

    lv_obj_t *head = box(root, 100, 218, 260, 72, C_HEAD, 6);   /* head opening */
    box(head, 34, 30, 16, 16, lv_color_hex(0x0E0D10), LV_RADIUS_CIRCLE);
    box(head, 210, 30, 16, 16, lv_color_hex(0x0E0D10), LV_RADIUS_CIRCLE);

    c->progress = 0;
    ui_cassette_set_progress(root, 0);
    return root;
}

void ui_cassette_set_label(lv_obj_t *cas, const char *title, const char *subtitle)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    ui_label(c->title, title ? title : "");
    ui_label(c->subtitle, subtitle ? subtitle : "");
}

void ui_cassette_set_side(lv_obj_t *cas, char side)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    char s[2] = { side, 0 };
    ui_label(c->side, s);
}

void ui_cassette_set_footer(lv_obj_t *cas, const char *footer)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    ui_label(c->footer, footer ? footer : "");
}

void ui_cassette_set_type(lv_obj_t *cas, const char *type)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    ui_label(c->type, type ? type : "");
}

void ui_cassette_set_art(lv_obj_t *cas, uint8_t *jpeg, size_t len)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    lv_image_set_src(c->art, NULL);
    if (c->art_small) {
        lv_draw_buf_destroy(c->art_small);
        c->art_small = NULL;
    }
    if (c->art_data) {
        lv_image_cache_drop(&c->art_dsc);
        heap_caps_free(c->art_data);
        c->art_data = NULL;
    }
    if (!jpeg || len < 4) {
        heap_caps_free(jpeg);
        lv_obj_set_hidden(c->art, true);
        lv_obj_set_hidden(c->art_empty, false);
        return;
    }
    c->art_data = jpeg;
    memset(&c->art_dsc, 0, sizeof c->art_dsc);
    c->art_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    c->art_dsc.header.cf = LV_COLOR_FORMAT_RAW;
    c->art_dsc.data = jpeg;
    c->art_dsc.data_size = len;
    lv_image_set_src(c->art, &c->art_dsc);

    lv_image_header_t hdr;
    bool ok = lv_image_decoder_get_info(&c->art_dsc, &hdr) == LV_RESULT_OK && hdr.w && hdr.h;   /* no: PNG, progressive */
    if (ok) {
        uint32_t side = hdr.w > hdr.h ? hdr.w : hdr.h;
        lv_image_set_scale(c->art, (uint32_t)(LV_SCALE_NONE * 80 / side));
        lv_image_set_inner_align(c->art, LV_IMAGE_ALIGN_CENTER);
        lv_obj_set_hidden(c->art, false);
        /* Covers in music files are often 1000 pixels and more: decode once, keep the 80x80 result. */
        c->art_small = lv_snapshot_take(c->art, LV_COLOR_FORMAT_RGB565);
        ok = c->art_small != NULL;
    }
    lv_image_set_src(c->art, ok ? c->art_small : NULL);
    lv_image_set_scale(c->art, LV_SCALE_NONE);
    lv_image_cache_drop(&c->art_dsc);
    heap_caps_free(c->art_data);
    c->art_data = NULL;
    lv_obj_set_hidden(c->art, !ok);
    lv_obj_set_hidden(c->art_empty, ok);
}

void ui_cassette_set_spinning(lv_obj_t *cas, bool on, bool fast)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    if (c->spinning == on && c->fast == fast) return;
    c->spinning = on; c->fast = fast;
    for (int i = 0; i < 2; i++) {
        lv_anim_delete(c->hub[i], spin_cb);
        if (!on) continue;
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, c->hub[i]);
        lv_anim_set_exec_cb(&a, spin_cb);
        lv_anim_set_values(&a, 0, 3600);
        lv_anim_set_duration(&a, fast ? 450 : 2400);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&a);
    }
}

void ui_cassette_set_progress(lv_obj_t *cas, float p)
{
    cassette_t *c = lv_obj_get_user_data(cas);
    if (p < 0) p = 0;
    if (p > 1) p = 1;
    c->progress = p;
    int d[2] = { (int)(34 + 24 * (1 - p)), (int)(34 + 24 * p) };
    for (int i = 0; i < 2; i++) {
        lv_obj_set_size(c->wound[i], d[i], d[i]);
        lv_obj_center(c->wound[i]);
    }
}
