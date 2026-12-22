#include "ui/ui_next.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_state.h"
#include "lib/library.h"
#include "play/play_queue.h"
#include "play/player.h"
#include <stdio.h>

#define C_CARD  lv_color_hex(0xF2E8D0)
#define C_RULE  lv_color_hex(0xC9BBA0)
#define C_INK   lv_color_hex(0x1F2A5C)
#define C_PENCIL lv_color_hex(0x5A5040)
#define F14 &lv_font_montserrat_14
#define F20 &lv_font_montserrat_20

static struct {
    lv_obj_t *line, *what, *song;
    lv_obj_t *card, *about, *empty;
    up_list_t list;
    struct { lv_obj_t *no, *title, *sub; uint32_t at, id; } r[UL_ROWS];
    uint32_t  gen;                               /* what is drawn */
    uint8_t   repeat;
    bool      shuffle, stale, jumped;
} x;

static void fill(int r, uint32_t i)
{
    char b[16];
    if (!queue_ahead(i, &x.r[r].at, &x.r[r].id)) x.r[r].id = QUEUE_NONE;
    const uint32_t id = x.r[r].id;
    const bool here = library_has(id);
    snprintf(b, sizeof b, "%u", (unsigned)i + 1);
    ui_label(x.r[r].no, b);
    ui_label(x.r[r].title, library_text(id, LIB_TITLE));
    const bool served = library_served(id);
    char by[140];
    snprintf(by, sizeof by, "%s%s", served ? LV_SYMBOL_WIFI "  " : "", library_text(id, LIB_ARTIST));
    ui_label(x.r[r].sub, here ? by : served ? "The server isn't connected" : "No longer on the card");
    lv_obj_set_style_bg_color(x.list.row[r], served ? C_SERVED : C_CARD, 0);
    lv_obj_set_style_text_opa(x.r[r].title, here ? LV_OPA_COVER : LV_OPA_50, 0);
}

static void draw(void)
{
    static const char *const how[] = { "", "  \xE2\x80\xA2  REPEAT ALL", "  \xE2\x80\xA2  REPEAT ONE" };
    char b[80];
    queue_view_t v;
    x.gen = queue_generation();                  /* before looking: a change meanwhile is drawn next time */
    x.repeat = app_settings()->repeat;
    x.shuffle = app_settings()->shuffle;
    x.stale = false;
    const char *rep = how[x.repeat <= REPEAT_ONE ? x.repeat : 0];
    queue_view(x.repeat, &v);
    /* the player steps over songs that are gone, and so does this */
    uint32_t id = v.next, at;
    for (uint32_t k = 1; id != QUEUE_NONE && !library_has(id); k++)
        if (k >= v.ahead || !queue_ahead(k, &at, &id)) id = QUEUE_NONE;
    /* room for one: shuffle is about the songs after this, repeat one is about this */
    snprintf(b, sizeof b, "NEXT%s", x.shuffle && x.repeat != REPEAT_ONE ? "  \xE2\x80\xA2  SHUFFLE" : rep);
    ui_label(x.what, b);
    ui_label(x.song, id == QUEUE_NONE ? "End of the tape" : library_text(id, LIB_TITLE));
    if (lv_obj_is_hidden(x.card)) return;
    if (!v.ahead) b[0] = 0;
    else snprintf(b, sizeof b, "%u %s%s%s", (unsigned)v.ahead, v.ahead == 1 ? "song" : "songs", x.shuffle ? "  \xE2\x80\xA2  SHUFFLE" : "", rep);
    ui_label(x.about, b);
    lv_obj_set_hidden(x.empty, v.ahead != 0);
    up_list_set(&x.list, v.ahead);
    if (x.jumped || !v.pos) up_list_to(&x.list, 0);
    x.jumped = false;
}

static void on_toggle(lv_event_t *e)
{
    (void)e;
    bool open = lv_obj_is_hidden(x.card);
    lv_obj_set_hidden(x.card, !open);
    if (!open) return;
    x.jumped = true;                             /* opens at the top */
    draw();
}

static void on_song(lv_event_t *e)
{
    int r = (int)(intptr_t)lv_event_get_user_data(e);
    if (!library_has(x.r[r].id)) return;
    x.jumped = true;
    player_jump(x.r[r].at, x.r[r].id);
}

void ui_next_create(lv_obj_t *window, int y, lv_obj_t *bay)
{
    x.line = up_box(window, 0, y, 262, 50, lv_color_hex(0x0B0A0C), 0);
    lv_obj_set_clickable(x.line, true);
    lv_obj_set_style_bg_color(x.line, C_LINE, LV_STATE_PRESSED);
    lv_obj_add_event_cb(x.line, on_toggle, LV_EVENT_CLICKED, NULL);
    x.what = up_text(x.line, 14, 5, 214, F14, C_AMBER3, "");
    x.song = up_text(x.line, 14, 22, 236, F20, C_AMBER, "");
    up_text(x.line, 236, 5, 0, F14, C_AMBER3, LV_SYMBOL_LIST);
    lv_obj_set_hidden(x.line, true);

    x.card = up_box(bay, 0, 0, 484, 312, C_CARD, 10);
    lv_obj_set_clickable(x.card, true);          /* the cassette below has a tap of its own */
    up_text(x.card, 14, 11, 0, F20, C_INK, "UP NEXT");
    x.about = up_text(x.card, 122, 16, 306, F14, C_PENCIL, "");
    lv_obj_t *l, *c = up_button(x.card, 432, 2, 48, 38, LV_SYMBOL_CLOSE, &l, on_toggle, NULL);
    lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(c, 0, 0);
    lv_obj_set_style_text_color(l, C_INK, 0);
    up_box(x.card, 0, 42, 484, 3, lv_color_hex(0xE0533D), 0);
    up_list_init(&x.list, x.card, 0, 46, 484, 258, 50, fill);
    up_list_two(&x.list);
    lv_obj_set_style_bg_color(x.list.box, C_CARD, 0);
    for (int i = 0; i < UL_ROWS; i++) {
        lv_obj_t *r = x.list.row[i];
        lv_obj_set_height(r, 50);
        lv_obj_set_style_radius(r, 0, 0);
        lv_obj_set_style_bg_color(r, C_CARD, 0);
        lv_obj_set_style_bg_color(r, C_RULE, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(r, C_RULE, 0);
        lv_obj_set_clickable(r, true);
        lv_obj_add_event_cb(r, on_song, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        x.r[i].no = up_text(r, 12, 28, 40, F14, C_PENCIL, "");
        x.r[i].title = up_text(r, 12, 4, 218, F20, C_INK, "");
        x.r[i].sub = up_text(r, 52, 28, 178, F14, C_PENCIL, "");
    }
    x.empty = up_text(x.card, 0, 150, 484, F20, C_PENCIL, "This is the last song");
    lv_obj_set_style_text_align(x.empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_hidden(x.card, true);
    x.stale = true;
}

void ui_next_show(bool playing, bool line)
{
    if (!playing) lv_obj_set_hidden(x.card, true);
    lv_obj_set_hidden(x.line, !playing || !line);
}

void ui_next_changed(void) { x.stale = true; }

void ui_next_poll(void)
{
    if (lv_obj_is_hidden(x.line) && lv_obj_is_hidden(x.card)) return;
    if (x.stale || x.gen != queue_generation() || x.repeat != app_settings()->repeat || x.shuffle != app_settings()->shuffle) draw();
}
