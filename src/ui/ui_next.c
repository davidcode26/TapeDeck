#include "server/decks.h"
#include "app/psram.h"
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
#define C_PAST  lv_color_hex(0x8C8370)             /* before this one */
#define C_NOW   lv_color_hex(0xF2C879)
#define F14 &lv_font_montserrat_14
#define F20 &lv_font_montserrat_20

static struct {
    lv_obj_t *line, *what, *song;
    lv_obj_t *card, *about;
    up_list_t list;
    struct { lv_obj_t *no, *title, *sub; uint32_t at, id; } r[UL_ROWS];
    uint32_t  gen, pos;                          /* what is drawn; which one plays */
    uint8_t   repeat;
    bool      shuffle, stale, jumped;
} x IN_PSRAM;

static void fill(int r, uint32_t i)
{
    char b[16];
    const uint32_t id = x.r[r].id = queue_id(x.r[r].at = i);
    if (id == QUEUE_NONE && i < queue_len()) {              /* not kept: the rows that show are read, no others, and this is drawn again */
        const int32_t y = lv_obj_get_scroll_y(x.list.box);
        uint32_t top = y > 0 && x.list.rh ? (uint32_t)(y / x.list.rh) * (uint32_t)(x.list.cols > 0 ? x.list.cols : 1) : 0;
        if (i < top || i >= top + UL_ROWS) top = i;
        player_look(top, UL_ROWS);
    }
    const bool here = library_has(id) && (!library_lent(id) || decks_reach(id)), now = i == x.pos, past = i < x.pos;
    snprintf(b, sizeof b, now ? LV_SYMBOL_PLAY : "%u", (unsigned)i + 1);
    ui_label(x.r[r].no, b);
    ui_label(x.r[r].title, library_title(id, LIB_ROOM));
    const bool served = library_served(id);
    char by[140];
    snprintf(by, sizeof by, "%s%s", up_sign(id), library_text(id, LIB_ARTIST));
    ui_label(x.r[r].sub, here ? by : served ? "It can't be reached now" : id == QUEUE_NONE ? "" : "No longer on the card");
    lv_obj_set_style_bg_color(x.list.row[r], now ? C_NOW : served ? C_SERVED : C_CARD, 0);
    lv_obj_set_style_text_color(x.r[r].title, past ? C_PAST : C_INK, 0);
    lv_obj_set_style_text_color(x.r[r].no, now ? C_INK : past ? C_PAST : C_PENCIL, 0);
    lv_obj_set_style_text_color(x.r[r].sub, past ? C_PAST : C_PENCIL, 0);
    lv_obj_set_style_text_opa(x.r[r].title, here ? LV_OPA_COVER : LV_OPA_50, 0);
}

static void draw(void)
{
#ifdef TD_NO_DECK                           /* it is on the deck's screen, which a board doesn't have: nothing is read from the card for it */
    return;
#endif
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
    ui_label(x.song, id == QUEUE_NONE ? "End of the tape" : library_title(id, LIB_ROOM));
    if (lv_obj_is_hidden(x.card)) return;
    if (!v.ahead) snprintf(b, sizeof b, "The last song");
    else snprintf(b, sizeof b, "%s%s", x.shuffle ? "SHUFFLE" : "", x.shuffle || !rep[0] ? rep : rep + 7);        /* not how many: nobody counts the tape */
    ui_label(x.about, b);
    const bool moved = x.jumped || x.pos != v.pos;
    x.pos = v.pos;
    up_list_set(&x.list, v.len);
    if (moved) up_list_to(&x.list, v.pos < 2 ? 0 : v.pos - 2);              /* with the row before it */
    x.jumped = false;
}

static void on_toggle(lv_event_t *e)
{
    (void)e;
    bool open = lv_obj_is_hidden(x.card);
    lv_obj_set_hidden(x.card, !open);
    if (!open) return;
    x.jumped = true;                             /* opens at the one that plays */
    draw();
}

static void on_song(lv_event_t *e)
{
    int r = (int)(intptr_t)lv_event_get_user_data(e);
    if (!library_has(x.r[r].id) || x.r[r].at == x.pos) return;
    player_jump(x.r[r].at, x.r[r].id);
}

#ifdef TD_SEND                              /* the iPhone app: a long press on a song hands its file to other apps */
void TD_SEND(uint32_t id);
static void on_held(lv_event_t *e)
{
    const int r = (int)(intptr_t)lv_event_get_user_data(e);
    if (!library_has(x.r[r].id)) return;
    lv_indev_wait_release(lv_indev_active());       /* and doesn't play it */
    TD_SEND(x.r[r].id);
}
#endif

void ui_next_create(lv_obj_t *window, int y, int w, lv_obj_t *bay, int card_w, int card_h)
{
    x.line = up_box(window, 0, y, w, 50, lv_color_hex(0x0B0A0C), 0);
    lv_obj_set_clickable(x.line, true);
    lv_obj_set_style_bg_color(x.line, C_LINE, LV_STATE_PRESSED);
    lv_obj_add_event_cb(x.line, on_toggle, LV_EVENT_CLICKED, NULL);
    x.what = up_text(x.line, 14, 5, w - 48, F14, C_AMBER3, "");
    x.song = up_text(x.line, 14, 22, w - 26, F20, C_AMBER, "");
    up_text(x.line, w - 26, 5, 0, F14, C_AMBER3, LV_SYMBOL_LIST);
    lv_obj_set_hidden(x.line, true);

    x.card = up_box(bay, 0, 0, card_w, card_h, C_CARD, 10);
    lv_obj_set_clickable(x.card, true);          /* the cassette below has a tap of its own */
    up_text(x.card, 14, 11, 0, F20, C_INK, "THIS TAPE");
    x.about = up_text(x.card, 136, 16, card_w - 192, F14, C_PENCIL, "");
    lv_obj_t *l, *c = up_button(x.card, card_w - 52, 2, 48, 38, LV_SYMBOL_CLOSE, &l, on_toggle, NULL);
    lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(c, 0, 0);
    lv_obj_set_style_text_color(l, C_INK, 0);
    up_box(x.card, 0, 42, card_w, 3, lv_color_hex(0xE0533D), 0);
    up_list_init(&x.list, x.card, 0, 46, card_w, card_h - 54, 50, fill);
    /* where in the tape this is: a bar at the right edge, as long as the part that shows is of the whole, there while it is scrolled */
    lv_obj_set_scrollbar_mode(x.list.box, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_set_style_bg_color(x.list.box, C_AMBER, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(x.list.box, LV_OPA_80, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(x.list.box, 5, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(x.list.box, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(x.list.box, 1, LV_PART_SCROLLBAR);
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
#ifdef TD_SEND
        lv_obj_add_event_cb(r, on_held, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
#endif
        x.r[i].no = up_text(r, 12, 28, 40, F14, C_PENCIL, "");
        x.r[i].title = up_text(r, 12, 4, card_w / 2 - 24, F20, C_INK, "");
        x.r[i].sub = up_text(r, 52, 28, card_w / 2 - 64, up_font_14(), C_PENCIL, "");
    }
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
