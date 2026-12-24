#include "ui/ui_search.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define C_MANILA lv_color_hex(0xD9BE8A)
#define C_DARK   lv_color_hex(0x1F2A5C)
#define MOST     240
#define TOP      52
#define KEYS_Y   254
#define PAUSE_MS 150                         /* a big library isn't gone through for every letter of a fast word */

static struct {
    lv_obj_t *over, *field, *keys, *none, *wipe;
    lv_obj_t *title[UL_ROWS], *sub[UL_ROWS], *tab[UL_ROWS], *tab_l[UL_ROWS];
    lv_timer_t *wait;
    up_list_t list;
    const search_does_t *does;
    search_t  in;
    search_hit_t hit[MOST];
    uint32_t  n, playing;
} s;
static char s_words[48];

static const uint32_t *songs(uint32_t i, uint32_t *n) { return library_shelf_songs(&s.in.shelf[s.hit[i].kind], s.hit[i].item, n); }

static void fill(int r, uint32_t i)
{
    uint32_t n;
    const uint32_t *ids = songs(i, &n), id = *ids;
    const search_kind_t kind = s.hit[i].kind;
    const char *artist = library_text(id, LIB_ARTIST), *album = library_text(id, LIB_ALBUM);
    char t[200], b[300];
    const bool now = kind == SEARCH_SONG && id == s.playing;
    snprintf(t, sizeof t, "%s%s", now ? LV_SYMBOL_PLAY "  " : "", library_shelf_name(&s.in.shelf[kind], s.hit[i].item));
    if (kind == SEARCH_ARTIST) snprintf(b, sizeof b, "Artist  •  %u song%s", (unsigned)n, n == 1 ? "" : "s");
    else if (kind == SEARCH_ALBUM) snprintf(b, sizeof b, "Album  •  %s", library_text(ids[n - 1], LIB_ARTIST) == artist ? artist : "Various artists");
    else snprintf(b, sizeof b, "%s%s%s%s", library_served(id) ? LV_SYMBOL_WIFI "  " : "", artist, *artist && *album ? "  •  " : "", album);
    ui_label(s.title[r], t);
    ui_label(s.sub[r], b);
    lv_obj_set_style_text_color(s.title[r], now ? C_AMBER : C_TEXT, 0);
    lv_obj_set_style_text_color(s.sub[r], kind == SEARCH_SONG ? C_MUTED : C_AMBER3, 0);
    const int in = s.does->mixed(ids, n);
    ui_label(s.tab_l[r], in == 2 ? LV_SYMBOL_OK : in == 1 ? LV_SYMBOL_MINUS : LV_SYMBOL_PLUS);
    lv_obj_set_style_bg_color(s.tab[r], in ? C_AMBER : C_MANILA, 0);
}

static void look(void)
{
    s.n = search_for(&s.in, s_words, s.hit, MOST);
    up_list_set(&s.list, s.n);
    lv_obj_set_hidden(s.none, s.n > 0);
    lv_obj_set_hidden(s.wipe, !s_words[0]);
    ui_label(s.none, s_words[strspn(s_words, " ")] ? "Nothing like that in the library" : "Type a part of an artist, an album or a song");
}

static void on_wait(lv_timer_t *t)
{
    lv_timer_pause(t);
    lv_obj_scroll_to_y(s.list.box, 0, LV_ANIM_OFF);
    look();
}
static void on_typed(lv_event_t *e)
{
    (void)e;
    snprintf(s_words, sizeof s_words, "%s", lv_textarea_get_text(s.field));
    lv_timer_reset(s.wait);
    lv_timer_resume(s.wait);
}

/* without the keyboard there is room for more */
static void keys(bool on)
{
    lv_obj_set_hidden(s.keys, !on);
    lv_obj_set_height(s.list.box, on ? KEYS_Y - TOP - 4 : 480 - TOP - 4);
    lv_obj_set_style_border_color(s.field, on ? C_AMBER : C_LINE, 0);
    lv_obj_set_state(s.field, LV_STATE_FOCUSED, on);
    lv_obj_update_layout(s.list.box);
    up_list_set(&s.list, s.n);
}
static void on_done(lv_event_t *e)  { (void)e; keys(false); }
static void on_field(lv_event_t *e) { (void)e; keys(true); }
static void on_wipe(lv_event_t *e)  { (void)e; lv_textarea_set_text(s.field, ""); on_typed(NULL); keys(true); }      /* emptying it so says nothing */
static void on_deck(lv_event_t *e)  { (void)e; ui_search_close(); td_post(TD_EVT_UI_DECK, NULL, 0); }
static void on_back(lv_event_t *e)  { (void)e; ui_search_close(); }

static void on_row(lv_event_t *e)
{
    const uint32_t i = s.list.at[(int)(intptr_t)lv_event_get_user_data(e)];
    uint32_t n;
    if (i >= s.n) return;
    const uint32_t *ids = songs(i, &n);
    if (s.hit[i].kind != SEARCH_SONG) { s.does->open(s.hit[i].kind, ids, n, *ids); return; }          /* this page is gone after it */
    uint32_t *all = malloc(s.n * sizeof *all), k = 0;
    if (!all) return;
    for (uint32_t j = 0; j < s.n; j++) if (s.hit[j].kind == SEARCH_SONG) all[k++] = *songs(j, &n);
    s.does->open(SEARCH_SONG, all, k, *ids);
    free(all);
}
#ifdef TD_SEND                              /* the iPhone app: a long press on a song hands its file to other apps */
void TD_SEND(uint32_t id);
static void on_held(lv_event_t *e)
{
    const uint32_t i = s.list.at[(int)(intptr_t)lv_event_get_user_data(e)];
    uint32_t n;
    if (i >= s.n || s.hit[i].kind != SEARCH_SONG) return;
    lv_indev_wait_release(lv_indev_active());       /* and doesn't play it */
    TD_SEND(*songs(i, &n));
}
#endif
static void on_tab(lv_event_t *e)
{
    const uint32_t i = s.list.at[(int)(intptr_t)lv_event_get_user_data(e)];
    uint32_t n;
    if (i >= s.n) return;
    const uint32_t *ids = songs(i, &n);
    s.does->mix(ids, n);
    up_list_set(&s.list, s.n);                              /* its artist's and album's tabs change with it */
}

void ui_search_playing(uint32_t id)
{
    s.playing = id;
    if (s.over) up_list_set(&s.list, s.n);
}

void ui_search_close(void)
{
    if (!s.over) return;
    lv_timer_delete(s.wait);
    lv_obj_delete_async(s.over);
    lv_obj_set_hidden(s.over, true);
    search_close(&s.in);
    s.over = NULL;
    s.n = 0;
}

void ui_search_open(lv_obj_t *screen, const search_does_t *does, uint32_t playing)
{
    if (s.over) return;
    memset(&s, 0, sizeof s);
    if (!search_open(&s.in)) return;
    s.does = does;
    s.playing = playing;
    s.over = up_box(screen, 0, 0, UI_W, 480, C_FACE, 0);
    lv_obj_set_clickable(s.over, true);                                 /* nothing gets through to what's behind */
    up_box(s.over, 0, 0, UI_W, 48, C_BAR, 0);
    up_button(s.over, 8, 4, 80, 40, "DECK", NULL, on_deck, NULL);
    up_button(s.over, 94, 4, 80, 40, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    s.field = up_field(s.over, 182, 4, 470 + UI_MORE, 40, sizeof s_words - 8);
    lv_textarea_set_placeholder_text(s.field, "Artist, album or song");
    lv_textarea_set_text(s.field, s_words);
    s.wipe = up_button(s.over, 660 + UI_MORE, 4, 46, 40, LV_SYMBOL_CLOSE, NULL, on_wipe, NULL);      /* right of it: the battery */
    up_list_init(&s.list, s.over, 8, TOP, 784 + UI_MORE, KEYS_Y - TOP - 4, 56, fill);
    up_list_two(&s.list);
    for (int r = 0; r < UL_ROWS; r++) {
        lv_obj_t *p = s.list.row[r];
        lv_obj_set_clickable(p, true);
        lv_obj_set_style_bg_color(p, C_LINE, LV_STATE_PRESSED);
        lv_obj_add_event_cb(p, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
#ifdef TD_SEND
        lv_obj_add_event_cb(p, on_held, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)r);
#endif
        s.title[r] = up_text(p, 12, 3, 312 + UI_MORE / 2, &lv_font_montserrat_20, C_TEXT, "");
        s.sub[r] = up_text(p, 12, 28, 312 + UI_MORE / 2, &lv_font_montserrat_14, C_MUTED, "");
        s.tab[r] = up_button(p, 337 + UI_MORE / 2, 4, 46, 42, "", &s.tab_l[r], on_tab, (void *)(intptr_t)r);
        lv_obj_set_style_border_width(s.tab[r], 0, 0);
        lv_obj_set_style_text_color(s.tab_l[r], C_DARK, 0);
        lv_obj_set_style_text_font(s.tab_l[r], &lv_font_montserrat_20, 0);
    }
    s.none = up_text(s.over, 24, TOP + 80, 752 + UI_MORE, &lv_font_montserrat_20, C_MUTED, "");
    lv_obj_set_style_text_align(s.none, LV_TEXT_ALIGN_CENTER, 0);
    s.keys = up_keys(s.over, KEYS_Y, 480 - KEYS_Y);
    lv_keyboard_set_textarea(s.keys, s.field);
    lv_obj_add_event_cb(s.keys, on_done, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s.keys, on_done, LV_EVENT_CANCEL, NULL);
    lv_obj_add_event_cb(s.field, on_field, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(s.field, on_typed, LV_EVENT_VALUE_CHANGED, NULL);
    s.wait = lv_timer_create(on_wait, PAUSE_MS, NULL);
    lv_timer_pause(s.wait);
    look();
    keys(true);
}
