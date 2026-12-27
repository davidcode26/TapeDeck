/* The covers that were found for an album, on a note like that of ui_details.c: a tap on one takes it. */
#include "ui/ui.h"
#include "ui/ui_details.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include "board/board.h"
#include "radio/art.h"
#include <stdint.h>

#define C_NOTE   lv_color_hex(0xF7F1E1)
#define C_INK    lv_color_hex(0x2B2A33)
#define C_PENCIL lv_color_hex(0x8A7C64)
/* two beside each other on an upright screen, three on the cover's */
#define ACROSS (wide() > 480 ? 3 : 2)
#define NOTE_W (38 + ACROSS * CELL_W)
#define NOTE_H (68 + ART_PICS / ACROSS * CELL_H)
#define CELL_W 194
#define CELL_H 194

static int wide(void) { return lv_display_get_horizontal_resolution(NULL); }
static int high(void) { return lv_display_get_vertical_resolution(NULL); }

static struct {
    lv_obj_t *over, *note, *say;
    int       n;                            /* pictures shown */
    struct { lv_image_dsc_t dsc; uint16_t *px; } pic[ART_PICS];
} s;

static void gone(lv_event_t *e)             /* only now does nothing draw them any more */
{
    uint16_t **px = lv_event_get_user_data(e);
    lv_free(*px);
    *px = NULL;
}

static void answer(int32_t i)
{
    if (!s.over) return;
    td_post(TD_EVT_UI_ART, &i, sizeof i);
    lv_obj_delete(s.over);
    s.over = NULL;
}
static void on_pick(lv_event_t *e) { answer((int32_t)(intptr_t)lv_event_get_user_data(e)); }

static void open_it(void)
{
    s.n = 0;
    s.over = up_box(lv_layer_top(), 0, 0, wide(), high(), lv_color_black(), 0);
    lv_obj_move_to_index(s.over, ui_details_shown() ? 1 : 0);                   /* over the song's note, under the dark screen */
    lv_obj_set_style_bg_opa(s.over, LV_OPA_60, 0);
    lv_obj_set_clickable(s.over, true);
    s.note = up_box(s.over, (wide() - NOTE_W) / 2, (high() - NOTE_H) / 2, NOTE_W, NOTE_H, C_NOTE, 4);
    lv_obj_set_clickable(s.note, true);
    up_text(s.note, 24, 9, 0, &lv_font_montserrat_20, C_INK, "Tap the right cover");
    s.say = up_text(s.note, 24, 35, 190, &lv_font_montserrat_14, C_PENCIL, "");
    lv_obj_t *l, *b = up_button(s.note, NOTE_W - 24 - 160, 8, 160, 42, "NONE OF THEM", &l, on_pick, (void *)(intptr_t)-1);
    lv_obj_set_style_bg_color(b, C_INK, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_text_color(l, C_NOTE, 0);
}

static void add(int i, const char *title, const char *about)
{
    lv_obj_t *c = up_box(s.note, 19 + i % ACROSS * CELL_W, 60 + i / ACROSS * CELL_H, CELL_W - 6, CELL_H - 4, C_NOTE, 4);
    lv_obj_set_clickable(c, true);
    lv_obj_set_style_bg_color(c, lv_color_hex(0xE2D6BC), LV_STATE_PRESSED);
    lv_obj_add_event_cb(c, on_pick, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    s.pic[i].dsc = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = THUMB_L, .h = THUMB_L, .stride = THUMB_L * 2 },
                                     .data_size = THUMB_L * THUMB_L * 2, .data = (const uint8_t *)s.pic[i].px };
    lv_obj_t *m = lv_image_create(c);
    lv_image_set_src(m, &s.pic[i].dsc);
    lv_obj_set_pos(m, (CELL_W - 6 - THUMB_L) / 2, 4);
    lv_obj_add_event_cb(m, gone, LV_EVENT_DELETE, &s.pic[i].px);
    lv_obj_set_style_text_align(up_text(c, 4, 152, CELL_W - 14, &lv_font_montserrat_14, C_INK, title), LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(up_text(c, 4, 170, CELL_W - 14, &lv_font_montserrat_14, C_PENCIL, about), LV_TEXT_ALIGN_CENTER, 0);
}

void ui_art_show(void)
{
    art_status_t a;
    char title[128], about[128];
    art_status(&a);
    board_display_lock(0);
    if (!s.over && !a.n) { board_display_unlock(); return; }
    if (!s.over) open_it();
    for (; s.n < a.n; s.n++) {
        uint16_t *px = lv_malloc(THUMB_L * THUMB_L * 2);
        if (!px || !art_picture(s.n, px, title, about, sizeof title)) { lv_free(px); break; }
        s.pic[s.n].px = px;
        add(s.n, title, about);
    }
    ui_label(s.say, a.state == ART_BUSY ? "Looking for more" : "");
    board_display_unlock();
}
