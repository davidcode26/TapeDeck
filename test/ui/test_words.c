/* The song's words on the deck, and looking for timed ones. */
#include "rig.h"

extern uint32_t s_heard;
extern bool s_can_voice; extern int s_voice;

static bool says(lv_obj_t *l, const char *want) { return strstr(lv_label_get_text(l), want) != NULL; }
static int32_t y_of(lv_obj_t *l) { lv_obj_update_layout(l); return lv_obj_get_y(l); }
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

    /* a cover too: three keys in the row */
    ui_set_find_art(FIND_CAN); run(200); OK(!lv_obj_is_hidden(u.art_btn) && says(u.art_l, "FIND ART")); shot("art_find");
    tap_on(u.art_btn); OK(s_posted[TD_EVT_UI_FIND_ART] == 1);
    ui_set_find_art(FIND_BUSY); ui_set_find(FIND_BUSY); run(200); OK(off(u.art_btn)); shot("art_searching"); tap_on(u.art_btn); OK(s_posted[TD_EVT_UI_FIND_ART] == 1);
    ui_set_find_art(FIND_CANT); ui_set_find(FIND_CAN); run(200); OK(lv_obj_is_hidden(u.art_btn));

    /* they come */
    words("[00:00.00]Tide comes in slow tonight\n[00:05.00]Radio hums on the kitchen floor\n[00:09.00]Nobody calls any more\n", FIND_CANT);
    ui_show_lyrics(); run(300);
    OK(!lv_obj_is_hidden(u.words) && lv_obj_is_hidden(u.find_btn) && !says(u.words_l, "FIND"));
    shot("words_timed");
    tap_on(u.words_btn);
    OK(lv_obj_is_hidden(u.words) && s_posted[TD_EVT_UI_FIND_WORDS] == 1);
    tap_on(u.words_btn);
    OK(!lv_obj_is_hidden(u.words));

    /* a song whose voice can be turned down: the fader comes and goes with the words, and stays where it was put for the next song */
    OK(lv_obj_is_hidden(u.voice_row) && s_voice == 100);
    s_can_voice = true; ui_set_find(FIND_CANT); run(200); OK(!lv_obj_is_hidden(u.voice_row) && s_voice == 100);
    lv_area_t f; lv_obj_get_coords(u.voice_fader, &f);
    tap((f.x1 + f.x2) / 2, (f.y1 + f.y2) / 2); run(200); OK(s_voice > 40 && s_voice < 60); shot("words_voice");
    const int half = s_voice;
    tap_on(u.words_btn); OK(lv_obj_is_hidden(u.voice_row) && s_voice == 100);
    tap_on(u.words_btn); OK(!lv_obj_is_hidden(u.voice_row) && s_voice == half);
    ui_set_lyrics(NULL, FIND_CAN); run(100); OK(lv_obj_is_hidden(u.voice_row) && s_voice == 100);

    /* timed word by word: they light up one after the other. "é" and "…" are spelled out for the font */
    words("[00:00.00] <00:00.00>Caf\xC3\xA9\xE2\x80\xA6 <00:02.00>lights <00:04.00>go out one by one along the river<00:06.00>\n[00:20.00]By the line\n", FIND_CANT);
    lv_obj_t *now = lv_obj_get_child(lv_obj_get_child(u.words, 0), 2);
    ui_lyrics_at(1000); OK(says(now, "Cafe... lights go") && lv_label_get_text_selection_end(now) == 8); shot("words_first");
    ui_lyrics_at(3000); OK(lv_label_get_text_selection_end(now) == 15); shot("words_second");
    ui_lyrics_at(5000); OK(lv_label_get_text_selection_end(now) == strlen(lv_label_get_text(now))); shot("words_all");
    ui_lyrics_at(1000); OK(lv_label_get_text_selection_end(now) == 8);                          /* wound back */
    ui_lyrics_at(21000); OK(says(now, "By the line") && lv_label_get_text_selection_end(now) == LV_LABEL_TEXT_SELECTION_OFF); shot("words_by_line");

    /* long lines: whole, in smaller type if need be, and the next one below them */
    static const char *const LONG[] = { "Short one", "Three rows of the large type are what this one here takes",
        "This line goes on for so long that the large type has no room for the end of it, which was cut off by the next one",
        ("And there are some who write a whole verse into one single line, with all that is in it, one thing after another, and then they add some more words to it, "
        "since nobody ever told them to stop, and so it goes on and on, until the very last word of it, which has to be read as well as the first: end") };
    for (int i = 0; i < 4; i++) {
        char t[600];
        snprintf(t, sizeof t, "[00:00.00]Before\n[00:05.00]%s\n[00:10.00]The next line\n", LONG[i]);
        words(t, FIND_CANT);
        lv_obj_t *next = lv_obj_get_child(lv_obj_get_child(u.words, 0), 3);
        s_heard = 6000; run(900);
        lv_point_t size;
        lv_text_get_size(&size, lv_label_get_text(now), lv_obj_get_style_text_font(now, 0), 0, lv_obj_get_style_text_line_space(now, 0), lv_obj_get_width(now), LV_TEXT_FLAG_NONE);
        OK(says(now, LONG[i]) && lv_obj_get_height(now) >= size.y && y_of(next) >= y_of(now) + size.y && says(next, "The next line"));
        OK(y_of(now) + size.y < 260);
        char name[20]; snprintf(name, sizeof name, "words_long_%d", i); shot(name);
    }
    OK(lv_obj_get_style_text_font(now, 0) != &lv_font_montserrat_40);
    words("[00:00.00]Short again\n", FIND_CANT); s_heard = 1000; run(600); OK(lv_obj_get_style_text_font(now, 0) == &lv_font_montserrat_40);
    s_heard = 0;

    /* the next line glides up into its place; it doesn't jump */
    words("[00:00.00]Line one\n[00:04.00]Line two\n[00:08.00]Line three is long enough to need more than a single row\n[00:12.00]\n[00:14.00]Line five\n"
          "[00:18.00]Line six\n[00:22.00]Line seven\n[00:26.00]Line eight\n[00:30.00]Line nine\n[00:34.00]Line ten\n[00:38.00]Line eleven\n", FIND_CANT);
    lv_obj_t *box = lv_obj_get_child(u.words, 0), *before = lv_obj_get_child(box, 1), *after = lv_obj_get_child(box, 3);
    s_heard = 1000; run(600);
    const int32_t home = y_of(now), below = y_of(after);
    OK(says(now, "Line one") && says(after, "Line two"));
    s_heard = 4000;
    for (int i = 0; i < 20 && !says(now, "Line two"); i++) run(10);
    OK(says(now, "Line two") && says(before, "Line one") && y_of(now) > home + 20 && y_of(now) <= below);
    shot("words_glide_a");
    int32_t last = y_of(now); int steps = 0;
    for (int i = 0; i < 50; i++) { run(10); const int32_t at = y_of(now); OK(at <= last && last - at < 25); steps += at != last; last = at; if (i == 8) shot("words_glide_b"); }
    OK(last == home && steps >= 5); shot("words_glide_c");
    s_heard = 8000; run(1000); OK(says(now, "Line three") && y_of(now) == home); shot("words_glide_long");
    s_heard = 12500; run(60); OK(!says(now, "Line") && says(before, "Line three") && says(after, "Line five")); run(600); OK(y_of(now) == home);     /* a pause */
    s_heard = 14000; run(600); OK(says(now, "Line five") && says(before, "Line three"));                           /* without the empty line */
    s_heard = 38000; for (int i = 0; i < 20 && !says(now, "Line eleven"); i++) run(10);
    OK(says(now, "Line eleven") && y_of(now) > home && !lv_label_get_text(after)[0]); run(600); shot("words_glide_end");
    s_heard = 1000; for (int i = 0; i < 20 && !says(now, "Line one"); i++) run(10);
    OK(says(now, "Line one") && y_of(now) == home);                                                  /* a long way back: at once */
    s_heard = 4000; run(100); words("[00:00.00]Another song\n[00:30.00]Later\n", FIND_CANT); OK(says(now, "Another song") && y_of(now) == home);
    s_heard = 0;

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
