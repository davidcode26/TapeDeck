#include "ui/ui_stripes.h"
#include "ui/ui_parts.h"

void ui_stripes_set(lv_obj_t *o, const stripes_t *s)
{
    if (!s) s = &STRIPES_PLAIN;
    for (int i = 0; i < 2; i++) lv_obj_set_style_bg_color(lv_obj_get_child(o, i), lv_color_make(s->rgb[i][0], s->rgb[i][1], s->rgb[i][2]), 0);
}

lv_obj_t *ui_stripes_create(lv_obj_t *p, int x, int y, int w, int h)
{
    lv_obj_t *o = up_box(p, x, y, w, h, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    for (int i = 0; i < 2; i++) up_box(o, 0, i * (h / 2), w, h / 2, lv_color_black(), 0);
    ui_stripes_set(o, NULL);
    return o;
}
