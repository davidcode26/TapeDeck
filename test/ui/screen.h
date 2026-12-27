#pragma once
/*
 * A pretended display, finger and clock for the deck's screens. Time only passes in run(), so nothing depends on how fast the
 * computer is.
 */
#include "esp_err.h"
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 800, as on the boards; or, with WIDE=904 to run.sh, as on a phone */
#ifdef TD_ANY_WIDTH
#define W TD_ANY_WIDTH
int ui_width = W, ui_tall = W, ui_own_keys;
#else
#define W 800
#endif
#define H 480
/* where a longer screen has what is there at 800: at the right end, in the middle, or spread over all of it */
#define RIGHT(x) ((x) + W - 800)
#define MID(x)   ((x) + (W - 800) / 2)
#define WIDE(x)  ((x) * W / 800)

static int s_bad;
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_bad++; } } while (0)
#define NEED(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- display, clock, finger ---- */
static uint16_t s_px[W * H];
static int s_w = W, s_h = H;                                 /* the search screen turns the display */
static uint32_t s_now;
static lv_point_t s_at;
static bool s_down;

static void     flush(lv_display_t *d, const lv_area_t *a, uint8_t *m) { (void)a; (void)m; lv_display_flush_ready(d); }
static uint32_t tick(void) { return s_now; }
static void     finger(lv_indev_t *i, lv_indev_data_t *d) { (void)i; d->point = s_at; d->state = s_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }

esp_err_t board_display_start(void)
{
    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(W, H);
    lv_display_set_buffers(d, s_px, NULL, sizeof s_px, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    lv_indev_t *i = lv_indev_create();
    lv_indev_set_type(i, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(i, finger);
    return ESP_OK;
}

void board_display_turn(bool up);
void board_display_turn(bool up)
{
    s_w = up ? 480 : W;
    s_h = up ? W : H;
    lv_display_set_resolution(lv_display_get_default(), s_w, s_h);
    lv_display_set_buffers(lv_display_get_default(), s_px, NULL, sizeof s_px, LV_DISPLAY_RENDER_MODE_DIRECT);
}

static void run(int ms) { for (; ms > 0; ms -= 10) { s_now += 10; lv_timer_handler(); } }

static void down(int x, int y) { s_at = (lv_point_t){ x, y }; s_down = true; run(40); }
static void up(void)           { s_down = false; run(60); }
static void tap(int x, int y)  { down(x, y); up(); }
__attribute__((unused)) static void drag(int x, int y, int ms)
{
    const lv_point_t from = s_at;
    const int n = ms / 10;
    for (int i = 1; i <= n; i++) { s_at.x = from.x + (x - from.x) * i / n; s_at.y = from.y + (y - from.y) * i / n; run(10); }
}
static void tap_on(lv_obj_t *o)
{
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
}

/* a picture of the screen, for run.sh to make a .png of */
static __attribute__((unused)) lv_color_t pixel(int x, int y)
{
    lv_refr_now(NULL);
    const uint16_t c = s_px[y * s_w + x];
    return lv_color_make((uint8_t)((c >> 11) * 255 / 31), (uint8_t)((c >> 5 & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31));
}

/* no text sticks out of its button, in any picture that is taken */
static void fits(lv_obj_t *o, const char *shot)
{
    if (lv_obj_is_hidden(o)) return;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        lv_obj_t *c = lv_obj_get_child(o, (int32_t)i);
        if (lv_obj_has_class(o, &lv_button_class) && lv_obj_has_class(c, &lv_label_class) && !lv_obj_is_hidden(c)) {
            lv_area_t b, l;
            lv_obj_get_coords(o, &b);
            lv_obj_get_coords(c, &l);
            if (l.x1 < b.x1 || l.x2 > b.x2) { printf("%s: \"%s\" is wider than its button\n", shot, lv_label_get_text(c)); OK(!"fits"); }
        }
        fits(c, shot);
    }
}
static void shot(const char *name)
{
    char p[99];
    lv_refr_now(NULL);
    if (strcmp(name, "fail")) fits(lv_screen_active(), name);
    snprintf(p, sizeof p, "%s.ppm", name);
    FILE *f = fopen(p, "wb");
    NEED(f);
    fprintf(f, "P6 %d %d 255\n", s_w, s_h);
    for (int i = 0; i < W * H; i++) {
        const uint16_t c = s_px[i];
        const uint8_t rgb[3] = { (uint8_t)((c >> 11) * 255 / 31), (uint8_t)((c >> 5 & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

/* ---- things by what is written on them ---- */
static bool within(const lv_obj_t *o, const lv_obj_t *what) { for (; o; o = lv_obj_get_parent(o)) if (o == what) return true; return false; }

/* is a drawn on top of b? */
static bool above(lv_obj_t *a, lv_obj_t *b)
{
    lv_obj_t *p = a;
    while (p && !within(b, p)) { a = p; p = lv_obj_get_parent(p); }
    if (!p) return lv_obj_get_screen(a) == lv_layer_top();
    if (p == a) return false;                                /* b is in a */
    while (lv_obj_get_parent(b) != p) b = lv_obj_get_parent(b);
    return lv_obj_get_index(a) > lv_obj_get_index(b);
}

/* would a finger there get it? Not if it is hidden, scrolled away, or something else is there. To look at it is enough that
 * nothing covers it */
static bool reached(lv_obj_t *o, bool look)
{
    if (!lv_obj_is_visible(o)) return false;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    lv_point_t p = { (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2 };
    if (p.x < 0 || p.x >= s_w || p.y < 0 || p.y >= s_h) return false;
    lv_obj_t *hit = lv_indev_search_obj(lv_layer_top(), &p);
    if (!hit) hit = lv_indev_search_obj(lv_screen_active(), &p);
    return hit && (within(o, hit) || (look && (!above(hit, o) || lv_obj_get_style_bg_opa(hit, 0) == LV_OPA_TRANSP)));
}

typedef struct { const char *text; bool look; lv_obj_t *best; int32_t after; } look_t;
static void look(lv_obj_t *o, look_t *l, int32_t *at)
{
    if (lv_obj_is_hidden(o)) return;
    if (lv_obj_check_type(o, &lv_label_class) && strstr(lv_label_get_text(o), l->text) && reached(o, l->look)) {
        lv_area_t a;
        lv_obj_get_coords(o, &a);
        const int32_t k = a.y1 * W * 2 + a.x1;
        if (k > l->after && (!l->best || k < *at)) { l->best = o; *at = k; }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) look(lv_obj_get_child(o, (int32_t)i), l, at);
}

/* the nth label with this in it, 0 = the first, from the top left on; NULL: a finger can't get to one */
static lv_obj_t *seen(const char *text, int nth, bool only_look)
{
    look_t l = { .text = text, .look = only_look, .after = INT32_MIN };
    int32_t at = 0;
    for (int i = 0; i <= nth; i++) {
        l.best = NULL;
        look(lv_screen_active(), &l, &at);
        look(lv_layer_top(), &l, &at);
        if (!l.best) return NULL;
        l.after = at;
    }
    return l.best;
}
__attribute__((unused)) static bool sees(const char *text) { lv_refr_now(NULL); return seen(text, 0, true) != NULL; }

static void tap_nth(const char *text, int nth)
{
    lv_refr_now(NULL);
    lv_obj_t *o = seen(text, nth, false);
    if (!o) { printf("FAIL: there is no \"%s\" (%d) to tap\n", text, nth); shot("fail"); exit(1); }
    tap_on(o);
    run(250);
}
__attribute__((unused)) static void tap_text(const char *text) { tap_nth(text, 0); }
