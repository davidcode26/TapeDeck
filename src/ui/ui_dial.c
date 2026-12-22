#include "ui/ui_dial.h"
#include "ui/ui_parts.h"
#include <stdio.h>

#define X0       10                    /* x of DIAL_LO inside the dial; DIAL_HI is as far from the right */
#define C_DIAL   lv_color_hex(0x2B1F0E)

uint16_t ui_dial_station(const void *id, size_t n)
{
    const uint8_t *p = id;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return (uint16_t)(2402 + h % 79);
}

static int32_t at(const ui_dial_t *d, uint16_t mhz) { return mhz ? X0 + (int32_t)(mhz - d->lo) * (d->w - 2 * X0) / (d->hi - d->lo) : X0; }

static void needle_x(void *obj, int32_t x) { lv_obj_set_x(obj, x); }

static void move(ui_dial_t *d, int32_t from, int32_t to, uint32_t ms, bool for_ever)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, d->needle);
    lv_anim_set_exec_cb(&a, needle_x);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    if (for_ever) { lv_anim_set_reverse_duration(&a, ms); lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE); }
    lv_anim_set_path_cb(&a, for_ever ? lv_anim_path_ease_in_out : lv_anim_path_ease_out);
    lv_anim_start(&a);
}

void ui_dial_park(ui_dial_t *d, uint16_t mhz)
{
    lv_anim_delete(d->needle, needle_x);
    move(d, lv_obj_get_x(d->needle), at(d, mhz) - 1, 450, false);
}

void ui_dial_sweep(ui_dial_t *d, bool on)
{
    lv_anim_delete(d->needle, needle_x);
    if (on) move(d, X0 - 1, d->w - X0 - 1, 2400, true);
}

lv_obj_t *ui_dial_mark(ui_dial_t *d, uint16_t mhz, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *m = up_box(d->box, at(d, mhz) - 5, 22, 11, 14, C_AMBER, 2);
    lv_obj_set_clickable(m, true);
    lv_obj_set_ext_click_area(m, 8);
    lv_obj_add_event_cb(m, cb, LV_EVENT_CLICKED, arg);
    lv_obj_move_foreground(d->needle);
    return m;
}

/* a line at every `step`, a long one with a number at every `every`; in tenths if div is 10 */
static void build(ui_dial_t *d, lv_obj_t *p, int x, int y, int w, const char *name, int lo, int hi, int step, int every, int div)
{
    d->w = w;
    d->lo = (uint16_t)lo;
    d->hi = (uint16_t)hi;
    d->box = up_box(p, x, y, w, DIAL_H, C_DIAL, 6);
    lv_obj_set_style_border_width(d->box, 1, 0);
    lv_obj_set_style_border_color(d->box, lv_color_hex(0x4A3518), 0);
    lv_obj_set_style_shadow_width(d->box, 14, 0);                  /* warm backlight glow */
    lv_obj_set_style_shadow_color(d->box, C_AMBER, 0);
    lv_obj_set_style_shadow_opa(d->box, LV_OPA_20, 0);
    up_text(d->box, 6, 4, 0, &lv_font_montserrat_14, C_AMBER3, name);
    lv_obj_set_style_text_align(up_text(d->box, w - 40, 4, 34, &lv_font_montserrat_14, C_AMBER3, "MHz"), LV_TEXT_ALIGN_RIGHT, 0);
    for (int f = lo; f <= hi; f += step) {
        const int32_t tx = at(d, (uint16_t)f);
        const bool major = f % every == 0;
        up_box(d->box, tx, major ? 40 : 46, 1, major ? 14 : 8, C_AMBER3, 0);
        if (!major || (w <= 400 && f == lo)) continue;                 /* no room for that one there */
        char n[8];
        snprintf(n, sizeof n, "%d", f / div);
        lv_obj_set_style_text_align(up_text(d->box, LV_CLAMP(3, tx - 20, w - 45), 56, 40, &lv_font_montserrat_14, C_AMBER, n), LV_TEXT_ALIGN_CENTER, 0);
    }
    d->needle = up_box(d->box, X0 - 1, 6, 3, DIAL_H - 12, C_RED, 0);
    lv_obj_set_style_shadow_width(d->needle, 6, 0);
    lv_obj_set_style_shadow_color(d->needle, C_RED, 0);
}

void ui_dial_build(ui_dial_t *d, lv_obj_t *p, int x, int y, int w, const char *name)
{
    build(d, p, x, y, w, name, DIAL_LO, DIAL_HI, w > 400 ? 2 : 5, w > 400 ? 10 : 20, 1);
}
void ui_dial_build_fm(ui_dial_t *d, lv_obj_t *p, int x, int y, int w) { build(d, p, x, y, w, "FM", 870, 1080, 5, 20, 10); }
