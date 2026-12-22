#include "ui/ui_lyrics.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include <stdio.h>
#include <string.h>

#define NEXT 3
#define GAP_MS 5000                          /* a pause this long gets a count-in */

static struct {
    lv_obj_t *box, *prev, *now, *next[NEXT], *plain_box, *plain;
    lyrics_t  l;
    int32_t   shown;                         /* line, or -2: nothing drawn yet */
    int       dots;
} y;

static lv_obj_t *line(const lv_font_t *f, lv_color_t c)
{
    lv_obj_t *l = up_text(y.box, 0, 0, 0, f, c, "");
    lv_obj_set_width(l, 452);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

lv_obj_t *ui_lyrics_create(lv_obj_t *p)
{
    y.box = up_box(p, 0, 0, lv_pct(100), lv_pct(100), lv_color_hex(0x0E0D10), 12);
    lv_obj_set_flex_flow(y.box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(y.box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_ver(y.box, 16, 0);
    lv_obj_set_style_pad_row(y.box, 14, 0);
    y.prev = line(&lv_font_montserrat_20, lv_color_hex(0x6E6A75));
    lv_label_set_long_mode(y.prev, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(y.prev, 24);
    y.now = line(&lv_font_montserrat_40, C_AMBER);
    lv_obj_set_style_max_height(y.now, 138, 0);        /* three lines */
    for (int i = 0; i < NEXT; i++) y.next[i] = line(&lv_font_montserrat_20, i ? C_MUTED : C_TEXT);
    y.plain_box = up_box(p, 0, 0, lv_pct(100), lv_pct(100), lv_color_hex(0x0E0D10), 12);
    lv_obj_set_scrollable(y.plain_box, true);
    lv_obj_set_clickable(y.plain_box, true);
    lv_obj_set_scroll_dir(y.plain_box, LV_DIR_VER);
    lv_obj_set_style_pad_all(y.plain_box, 16, 0);
    y.plain = up_text(y.plain_box, 0, 0, 0, &lv_font_montserrat_20, C_TEXT, "");
    lv_obj_set_width(y.plain, 448);
    lv_label_set_long_mode(y.plain, LV_LABEL_LONG_MODE_WRAP);
    y.shown = -2;
    return y.box;
}

bool ui_lyrics_have(void) { return y.l.n != 0; }
void ui_lyrics_room(int below) { lv_obj_set_height(y.plain_box, 312 - below); }
bool ui_lyrics_timed(void) { return y.l.n && y.l.timed; }

void ui_lyrics_set(lyrics_t *l)
{
    lyrics_free(&y.l);
    if (l) { y.l = *l; memset(l, 0, sizeof *l); }
    y.shown = -2;
    y.dots = 0;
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
    if (i == y.shown && dots == y.dots) return;
    y.shown = i;
    y.dots = dots;
    static const char *const d[] = { "", "\xE2\x80\xA2", "\xE2\x80\xA2 \xE2\x80\xA2", "\xE2\x80\xA2 \xE2\x80\xA2 \xE2\x80\xA2" };
    ui_label(y.now, rest ? d[dots] : y.l.line[i].text);
    ui_label(y.prev, i > 0 ? y.l.line[i - 1].text : "");
    uint32_t k = (uint32_t)(i + 1);
    for (int n = 0; n < NEXT; n++, k++) {
        while (k < y.l.n && !y.l.line[k].text[0]) k++;
        ui_label(y.next[n], k < y.l.n ? y.l.line[k].text : "");
    }
}
