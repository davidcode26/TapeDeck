#include "ui/ui_search.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define KEYS_Y   254

static const struct { pick_by_t by; const char *name, *hint; } F[SEARCH_FIELDS] = {
    { PICK_ANY,    "Any",    "Any of title, artist, album has..." },
    { PICK_ARTIST, "Artist", "Artist has..." },
    { PICK_ALBUM,  "Album",  "Album has..." },
    { PICK_TITLE,  "Title",  "Title has..." },
    { PICK_GENRE,  "Genre",  "Genre has..." },
    { PICK_ORIGIN, "Origin", "" },             /* not typed: picked from a list */
};
#define ORIGIN (SEARCH_FIELDS - 1)
/* as lib/library.h names where a song is from; the first: whatever it is from */
static const char *const k_origin[] = { "Any origin", "Radio", "Music server", "Bluetooth", "Imported", "Live", "Soundscapes", "Karaoke" };
#define ORIGINS ((int)(sizeof k_origin / sizeof *k_origin))

static struct {
    lv_obj_t *over, *field[SEARCH_FIELDS], *keys, *hint, *origin;        /* field[ORIGIN] isn't shown: origin stands for it */
    int       at;
    void    (*done)(const char (*)[SEARCH_WORDS]);
} s;

pick_by_t   ui_search_by(int i)   { return F[i >= 0 && i < SEARCH_FIELDS ? i : 0].by; }
const char *ui_search_name(int i) { return F[i >= 0 && i < SEARCH_FIELDS ? i : 0].name; }

static void to(int i)                        /* the keyboard writes into this one */
{
    s.at = i;
    for (int k = 0; k < SEARCH_FIELDS; k++) {
        if (k == ORIGIN) continue;
        lv_obj_set_style_border_color(s.field[k], k == i ? C_AMBER : C_LINE, 0);
        lv_obj_set_state(s.field[k], LV_STATE_FOCUSED, k == i);
    }
    lv_keyboard_set_textarea(s.keys, s.field[i]);
}
static void on_field(lv_event_t *e) { if (s.over) to((int)(intptr_t)lv_event_get_user_data(e)); }

static void on_go(lv_event_t *e)
{
    (void)e;
    if (!s.over) return;
    static char words[SEARCH_FIELDS][SEARCH_WORDS];
    bool any = false;
    for (int i = 0; i < SEARCH_FIELDS; i++) {
        const int o = i == ORIGIN ? (int)lv_dropdown_get_selected(s.origin) : 0;
        const char *t = i == ORIGIN ? (o > 0 && o < ORIGINS ? k_origin[o] : "") : lv_textarea_get_text(s.field[i]);
        t += strspn(t, " ");
        snprintf(words[i], sizeof words[i], "%s", t);
        for (size_t n = strlen(words[i]); n && words[i][n - 1] == ' ';) words[i][--n] = 0;
        any |= words[i][0] != 0;
    }
    if (!any) { ui_label(s.hint, "Fill in a blank first: the lists then show only what has that"); return; }
    void (*done)(const char (*)[SEARCH_WORDS]) = s.done;
    ui_search_close();
    if (done) done(words);
}
static void on_wipe(lv_event_t *e)  { (void)e; if (!s.over) return; for (int i = 0; i < SEARCH_FIELDS; i++) if (i != ORIGIN) lv_textarea_set_text(s.field[i], ""); lv_dropdown_set_selected(s.origin, 0); to(0); }
static void on_back(lv_event_t *e)  { (void)e; ui_search_close(); }

/* It lies below the library: it comes up from there, and goes back down */
static void slide_y(void *o, int32_t v) { lv_obj_set_y(o, v); }
static void slid_away(lv_anim_t *a) { lv_obj_delete_async(a->var); }
static void slide(lv_obj_t *o, int32_t from, int32_t to, bool away)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, slide_y);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, 200);
    if (away) lv_anim_set_completed_cb(&a, slid_away);
    lv_anim_start(&a);
}

void ui_search_close(void)
{
    if (!s.over) return;
    slide(s.over, lv_obj_get_y(s.over), 480, true);     /* its keys do nothing on the way out: see the handlers */
    s.over = NULL;
    s.done = NULL;
}

void ui_search_open(lv_obj_t *screen, const char (*words)[SEARCH_WORDS], void (*done)(const char (*)[SEARCH_WORDS]))
{
    if (s.over) return;
    memset(&s, 0, sizeof s);
    s.done = done;
    s.over = up_box(screen, 0, 0, UI_W, 480, C_FACE, 0);
    lv_obj_set_clickable(s.over, true);                                 /* nothing gets through to what's behind */
    up_box(s.over, 0, 0, UI_W, 48, C_BAR, 0);
    up_button(s.over, 8, 4, 80, 40, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    s.hint = up_text(s.over, 100, 14, 376 + UI_MORE, up_font_14(), C_MUTED, "The lists show only what has all of this");
    up_button(s.over, 484 + UI_MORE, 4, 124, 40, LV_SYMBOL_CLOSE "  EMPTY", NULL, on_wipe, NULL);
    lv_obj_t *go = up_button(s.over, 614 + UI_MORE, 4, 142, 40, LV_SYMBOL_OK "  FILTER", NULL, on_go, NULL);      /* right of it: the battery */
    lv_obj_set_style_border_color(go, C_AMBER, 0);
    s.keys = up_keys(s.over, KEYS_Y, 480 - KEYS_Y);
    const int w = (UI_W - 16 - 8) / 2;
    int first = 0;
    for (int i = 0; i < SEARCH_FIELDS; i++) {                           /* two beside each other, three rows */
        if (i == ORIGIN) {                                              /* a list to pick from: nobody has to know the words */
            char all[120] = "";
            for (int k = 0; k < ORIGINS; k++) snprintf(all + strlen(all), sizeof all - strlen(all), "%s%s", k ? "\n" : "", k_origin[k]);
            lv_obj_t *d = s.origin = lv_dropdown_create(s.over);
            lv_obj_set_pos(d, 8 + (i & 1) * (w + 8), 58 + (i / 2) * 64);
            lv_obj_set_size(d, w, 44);
            lv_dropdown_set_options(d, all);
            lv_dropdown_set_symbol(d, LV_SYMBOL_DOWN);
            lv_obj_set_style_bg_color(d, lv_color_hex(0x0B0A0C), 0);
            lv_obj_set_style_text_color(d, C_AMBER, 0);
            lv_obj_set_style_text_font(d, &lv_font_montserrat_20, 0);
            lv_obj_set_style_border_color(d, C_LINE, 0);
            lv_obj_set_style_border_width(d, 1, 0);
            lv_obj_set_style_radius(d, 4, 0);
            lv_obj_set_style_shadow_width(d, 0, 0);
            lv_obj_set_style_pad_ver(d, 9, 0);
            lv_obj_t *l = lv_dropdown_get_list(d);
            lv_obj_set_style_bg_color(l, C_BAR, 0);
            lv_obj_set_style_text_color(l, C_TEXT, 0);
            lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
            lv_obj_set_style_border_color(l, C_AMBER3, 0);
            lv_obj_set_style_max_height(l, 250, 0);                    /* all of them at once, over the keys */
            lv_obj_set_style_text_line_space(l, 8, 0);
            lv_obj_set_style_pad_ver(l, 6, 0);
            lv_obj_set_style_bg_color(l, C_AMBER3, LV_PART_SELECTED | LV_STATE_CHECKED);
            for (int k = 1; words && k < ORIGINS; k++) if (!strcasecmp(words[i], k_origin[k])) lv_dropdown_set_selected(d, (uint32_t)k);
            up_text(s.over, 12 + (i & 1) * (w + 8), 58 + (i / 2) * 64 + 45, 0, up_font_14(), C_AMBER3, F[i].name);
            continue;
        }
        s.field[i] = up_field(s.over, 8 + (i & 1) * (w + 8), 58 + (i / 2) * 64, w, 44, SEARCH_WORDS - 1);
        up_text(s.over, 12 + (i & 1) * (w + 8), 58 + (i / 2) * 64 + 45, 0, up_font_14(), C_AMBER3, F[i].name);
        lv_textarea_set_placeholder_text(s.field[i], F[i].hint);
        lv_textarea_set_text(s.field[i], words ? words[i] : "");
        lv_obj_add_event_cb(s.field[i], on_field, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        if (words && words[i][0] && !(words[first][0])) first = i;
    }
    lv_obj_add_event_cb(s.keys, on_go, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s.keys, on_back, LV_EVENT_CANCEL, NULL);
    to(first);
    slide(s.over, 480, 0, false);
}
