#pragma once
/* The small parts the newer screens are made of. Call under the display lock. */
#include "lvgl.h"
#include "ui/ui_width.h"

#define C_FACE   lv_color_hex(0x1A191D)
#define C_BAR    lv_color_hex(0x242328)
#define C_ROW    lv_color_hex(0x141317)
#define C_LINE   lv_color_hex(0x34333A)
#define C_TEXT   lv_color_hex(0xE9E4DA)
#define C_MUTED  lv_color_hex(0xA8A4AE)
#define C_AMBER  lv_color_hex(0xFFB547)
#define C_AMBER3 lv_color_hex(0xB98535)
#define C_RED    lv_color_hex(0xFF3B30)
#define C_KEY    lv_color_hex(0xD3D0D8)
#define C_SERVED lv_color_hex(0xCFE0EE)      /* the paper of what is on a music server, not on the card */

lv_obj_t *up_box(lv_obj_t *p, int x, int y, int w, int h, lv_color_t bg, int radius);
lv_obj_t *up_radio(lv_obj_t *p, lv_color_t ink, lv_color_t paper);    /* on the air: the sender, 24 x 24 */
lv_obj_t *up_mic(lv_obj_t *p, lv_color_t ink, lv_color_t paper);      /* a microphone, 24 x 24: none of the fonts has one */
/* Montserrat 14 with one more sign: a sender, as the phone's Live Activity shows. It marks what another Tape Deck of the group has;
 * LV_SYMBOL_WIFI what a music server has */
#define UP_AIR "\xEF\xA3\xA0"
#define UP_NO_AIR "\xEF\xA3\xA1"            /* crossed out: that Tape Deck isn't here now */
const lv_font_t *up_font_14(void);
const char *up_sign(uint32_t id);             /* one of the three and a space, "" for a song of the card */
lv_obj_t *up_text(lv_obj_t *p, int x, int y, int w, const lv_font_t *f, lv_color_t c, const char *s);   /* w 0: as wide as it is; else one line, "…" */
lv_obj_t *up_button(lv_obj_t *p, int x, int y, int w, int h, const char *s, lv_obj_t **label, lv_event_cb_t cb, void *arg);
/* A little cassette, amber, at the left of a button that leads to the deck; its label moves over. Returns the picture */
lv_obj_t *up_tape_icon(lv_obj_t *button, lv_obj_t *label);
void      up_lit(lv_obj_t *button, lv_obj_t *label, bool on);      /* a switched-on button is filled */
lv_obj_t *up_fader(lv_obj_t *p, int x, int y, int w, int lo, int hi, lv_event_cb_t cb, void *arg);

/* one line to type into, and the keyboard, as wide as the display; lv_keyboard_set_textarea joins them */
lv_obj_t *up_field(lv_obj_t *p, int x, int y, int w, int h, uint32_t max);
lv_obj_t *up_keys(lv_obj_t *p, int y, int h);
lv_obj_t *up_funnel(lv_obj_t *button);               /* at the left in it; its colour: image_recolor */

/* A list of any length made of a few recycled rows. fill() puts item i into a row. */
#define UL_ROWS 18                           /* a screen of the longest phone, half scrolled */
typedef struct {
    lv_obj_t *box, *space;
    lv_obj_t *row[UL_ROWS];
    uint32_t  at[UL_ROWS];                  /* the item each row shows, UINT32_MAX = none */
    int       rh, cols;
    uint32_t  n;
    void    (*fill)(int row, uint32_t i);
} up_list_t;
void up_list_init(up_list_t *l, lv_obj_t *p, int x, int y, int w, int h, int row_h, void (*fill)(int, uint32_t));   /* then add to each row */
void up_list_two(up_list_t *l);                    /* in two columns, from left to right; right after up_list_init */
void up_list_set(up_list_t *l, uint32_t n);        /* contents changed; stays where it was if it can */
void up_list_to(up_list_t *l, uint32_t i);
