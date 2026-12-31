#include "app/psram.h"
#include "ui/ui_zone.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include "app/clock.h"
#include <stdio.h>
#include <string.h>

#define ROW 60

/* row 0: none; then the zones */
static struct { lv_obj_t *over; up_list_t list; struct { lv_obj_t *name, *places, *time; } row[UL_ROWS]; } z IN_PSRAM;

static void on_back(lv_event_t *e) { (void)e; if (z.over) lv_obj_delete_async(z.over); z.over = NULL; }

static void on_row(lv_event_t *e)
{
    const uint32_t i = z.list.at[(intptr_t)lv_event_get_user_data(e)];
    if (!z.over || i > (uint32_t)zones_n) return;
    const char *id = i ? zones[i - 1].id : "";
    td_post(TD_EVT_UI_ZONE, id, strlen(id) + 1);
    on_back(e);
}

static void fill(int r, uint32_t i)
{
    const zone_t *p = i ? &zones[i - 1] : NULL;
    const bool mine = clock_picked() == p;
    char b[24] = "";
    int64_t utc;
    ui_label(z.row[r].name, p ? p->name : "None");
    ui_label(z.row[r].places, p ? p->places : "Daylight saving is set by hand");
    if (p && clock_greenwich(&utc)) {
        const int min = (int)(((utc + zone_offset(p, utc) * 60) / 60) % 1440);
        snprintf(b, sizeof b, "%d:%02d %s", (min / 60 + 11) % 12 + 1, min % 60, min < 720 ? "AM" : "PM");
    } else if (p) {
        const int m = p->min < 0 ? -p->min : p->min;
        snprintf(b, sizeof b, m % 60 ? "UTC %c%d:%02d" : "UTC %c%d", p->min < 0 ? '-' : '+', m / 60, m % 60);
    }
    ui_label(z.row[r].time, b);
    lv_obj_set_style_bg_color(z.list.row[r], mine ? C_AMBER : C_ROW, 0);
    lv_obj_set_style_text_color(z.row[r].name, mine ? C_FACE : C_TEXT, 0);
    lv_obj_set_style_text_color(z.row[r].places, mine ? C_FACE : C_MUTED, 0);
    lv_obj_set_style_text_color(z.row[r].time, mine ? C_FACE : C_AMBER, 0);
}

void ui_zone_open(lv_obj_t *screen)
{
    if (z.over) return;
    z.list = (up_list_t){ 0 };
    z.over = up_box(screen, 0, 0, UI_UP_W, UI_UP_H, C_FACE, 0);
    lv_obj_set_clickable(z.over, true);
    lv_obj_t *bar = up_box(z.over, 0, 0, UI_UP_W, 48, C_BAR, 0);
    up_button(bar, 8, 8, 108, 32, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    up_text(bar, 132, 12, 0, &lv_font_montserrat_20, C_TEXT, "TIME ZONE");
    int64_t utc;
    up_text(z.over, 16, 58, 448, &lv_font_montserrat_14, C_MUTED, clock_greenwich(&utc) ? "The time there now, daylight saving included" : "West to east");
    up_list_init(&z.list, z.over, 8, 84, 464, UI_UP_H - 84, ROW, fill);
    for (int r = 0; r < UL_ROWS; r++) {
        lv_obj_t *b = z.list.row[r];
        lv_obj_set_clickable(b, true);
        lv_obj_set_style_opa(b, LV_OPA_60, LV_STATE_PRESSED);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
        z.row[r].name = up_text(b, 16, 6, 320, &lv_font_montserrat_20, C_TEXT, "");
        z.row[r].places = up_text(b, 16, 31, 320, &lv_font_montserrat_14, C_MUTED, "");
        z.row[r].time = up_text(b, 340, 15, 108, &lv_font_montserrat_20, C_AMBER, "");
        lv_obj_set_style_text_align(z.row[r].time, LV_TEXT_ALIGN_RIGHT, 0);
    }
    up_list_set(&z.list, (uint32_t)zones_n + 1);
    const zone_t *p = clock_picked();
    int first = p ? (int)(p - zones) + 1 : 0;
    /* no pick yet: to where the clock says we are */
    if (!p && clock_greenwich(&utc)) while (first < zones_n && zone_offset(&zones[first], utc) * 60 < (int64_t)time(NULL) - utc) first++;
    up_list_to(&z.list, (uint32_t)(first > 2 ? first - 2 : 0));
}
