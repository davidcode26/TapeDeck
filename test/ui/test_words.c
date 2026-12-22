/* The song's words on the deck, and looking for timed ones. */
#include "rig.h"

static bool says(lv_obj_t *l, const char *want) { return strstr(lv_label_get_text(l), want) != NULL; }
static bool off(lv_obj_t *b) { return lv_obj_has_state(b, LV_STATE_DISABLED); }
static void words(const char *text, ui_find_t find)
{
    lyrics_t l;
    NEED(lyrics_parse(strdup(text), &l));
    ui_set_lyrics(&l, find);
    run(300);
}

int main(void)
{
    start();

    /* there are none */
    ui_set_lyrics(NULL, FIND_CAN); run(300);
    OK(says(u.words_l, "FIND LYRICS") && !off(u.words_btn) && lv_obj_is_hidden(u.words));
    shot("words_find");
    tap_on(u.words_btn);
    OK(s_posted[TD_EVT_UI_FIND_WORDS] == 1);
    ui_set_find(FIND_BUSY); run(200);
    OK(says(u.words_l, "SEARCHING"));
    shot("words_searching");
    tap_on(u.words_btn);
    OK(s_posted[TD_EVT_UI_FIND_WORDS] == 1);
    ui_set_find(FIND_CAN); ui_flash("No timed lyrics found for this song"); run(300);
    shot("words_none");

    /* they come */
    words("[00:00.00]Tide comes in slow tonight\n[00:05.00]Radio hums on the kitchen floor\n[00:09.00]Nobody calls any more\n", FIND_CANT);
    ui_show_lyrics(); run(300);
    OK(!lv_obj_is_hidden(u.words) && lv_obj_is_hidden(u.find_btn) && !says(u.words_l, "FIND"));
    shot("words_timed");
    tap_on(u.words_btn);
    OK(lv_obj_is_hidden(u.words) && s_posted[TD_EVT_UI_FIND_WORDS] == 1);
    tap_on(u.words_btn);
    OK(!lv_obj_is_hidden(u.words));

    /* words without times: a page to scroll, and a button that mustn't lie on it */
    char page[2000];
    int n = 0;
    for (int i = 0; i < 30; i++) n += snprintf(page + n, sizeof page - (size_t)n, "Plain line number %d of this song\n", i + 1);
    words(page, FIND_CAN);
    OK(!lv_obj_is_hidden(u.find_btn));
    lv_area_t b, t;
    lv_obj_get_coords(u.find_btn, &b);
    lv_obj_get_coords(lv_obj_get_child(u.words, 1), &t);      /* the page */
    OK(t.y2 < b.y1 && t.y2 > t.y1 + 200);
    shot("words_plain");
    tap_on(u.find_btn);
    OK(s_posted[TD_EVT_UI_FIND_WORDS] == 2);
    ui_set_find(FIND_BUSY); run(200);
    OK(says(u.find_l, "SEARCHING") && off(u.find_btn));
    for (int i = 0; i < 2; i++) { down(250, 250); drag(250, 70, 100); up(); run(1200); }
    shot("words_plain_end");

    /* the user's own file: nothing to look for */
    words("own words", FIND_CANT);
    OK(lv_obj_is_hidden(u.find_btn));
    ui_set_lyrics(NULL, FIND_CANT); run(200);
    OK(off(u.words_btn) && !says(u.words_l, "FIND"));

    printf("words: %s\n", s_bad ? "FAILED" : "ok");
    return s_bad != 0;
}
