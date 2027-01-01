/* The search screen over 260 songs whose sounds are known: filters, headings, a list without an end, parts, what was opened stays so, playing */
#include "../lend.h"
#include "pages.h"
#include "lib/filters.h"
#include "lib/finder.h"
#include "lib/fits.h"
#include "lib/sounds.h"
#include "soundcategories/tags.h"
#include "songparts/record.h"
#include "ui/ui_find.h"
#include "ui/ui_icons.h"
#include "ui/ui_parts.h"
#include "src/core/lv_obj_private.h"
#include "src/widgets/label/lv_label_private.h"
#include <unistd.h>

/* the uppermost button for parts that a finger gets to: it has a picture instead of a word */
/* a song's name plays it, as the round key before it does; its parts are under its i */
static lv_obj_t *a_song(void) { lv_refr_now(NULL); return seen("Tune ", 0, false); }
static void tap_i(const char *title) { lv_refr_now(NULL); lv_obj_t *o = NULL; lv_area_t a; for (int i = 0; (o = seen(title, i, false)); i++) { lv_obj_get_coords(o, &a); if (a.y2 < s_h - 60) break; } NEED(o); tap(s_w - 32, a.y1 + 14); run(250); }
static void tap_parts(void) { tap_i("Tune "); }
/* the first song in the list that isn't this one: which one it is goes by how well they fit */
static void other_song(const char *than, char t[LIB_TITLE_MAX])
{
    lv_refr_now(NULL);
    for (int i = 0; ; i++) {
        lv_obj_t *o = seen("Tune ", i, false); NEED(o); lv_area_t a; lv_obj_get_coords(o, &a);
        const char *is = lv_label_get_text(o);
        if (!strncmp(is, "Tune ", 5) && strcmp(is, than) && a.y2 < s_h - 60) { snprintf(t, LIB_TITLE_MAX, "%s", is); return; }
    }
}
static void tap_key(const char *title) { lv_refr_now(NULL); lv_obj_t *o = seen(title, 0, false); NEED(o); lv_area_t a; lv_obj_get_coords(o, &a); tap(a.x1 - 34, a.y2); run(250); }
static bool yes(void *c) { (void)c; return true; }
static uint32_t s_seed = 7;
static float chance(void) { s_seed = s_seed * 1664525u + 1013904223u; return (float)(s_seed >> 8) / 8388608.f - 1; }
/* three parts, A B A': the first and last as the tag sounds, the second as anything */
static void heard(uint32_t id, int tag)
{
    float x[3][SONGPARTS_SOUND];
    for (int j = 0; j < 3; j++) for (int i = 0; i < SONGPARTS_SOUND; i++) x[j][i] = 40 * chance() + (tag >= 0 && j != 1 ? .8f * (float)TAG_WAY[TAG_RULE[tag].way][i] : 0);
    const songparts_part_t p[3] = { { .from = 0, .to = 8 }, { .from = 8, .to = 12, .letter = 1 }, { .from = 12, .to = 20, .form = 1 } };
    size_t n;
    uint8_t *r = songparts_record_make(TAG_MODEL, p, (int[]){ 0, 1, 2 }, 3, x[0], 3, &n);
    NEED(r && sounds_add(library_song_key(id), 20000, TAG_MODEL, r, n));
    free(r);
}
/* sixteen, A to P: more than there is room for beside each other */
static void heard_long(uint32_t id)
{
    float x[16][SONGPARTS_SOUND];
    songparts_part_t p[16] = { 0 };
    int of[16];
    for (int j = 0; j < 16; j++) { p[j].from = j * 1.25f; p[j].to = (j + 1) * 1.25f; p[j].letter = (uint8_t)j; of[j] = j; for (int i = 0; i < SONGPARTS_SOUND; i++) x[j][i] = 40 * chance(); }
    size_t n;
    uint8_t *r = songparts_record_make(TAG_MODEL, p, of, 16, x[0], 16, &n);
    NEED(r && sounds_add(library_song_key(id), 20000, TAG_MODEL, r, n));
    free(r);
}
/* the worker is a real thread, and the time here is a pretended one */
static bool s_waits;
bool disk_waits(void) { return s_waits; }
static bool drive(lv_obj_t *o) { if (lv_obj_is_hidden(o)) return false; if (lv_obj_get_width(o) == 18 && lv_obj_get_height(o) == 13) return true; for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) if (drive(lv_obj_get_child(o, (int32_t)i))) return true; return false; }
#ifndef COME
#define AS_ON_A_BOARD 0
#define COME() do { } while (0)                              /* test_board.c: what is on the card comes a moment later */
#endif
static void answers(void) { for (int i = 0; i < 400; i++) { run(50); usleep(3000); if (i > 12 && !sees("Looking...")) { COME(); return; } } NEED(!"no answer"); }
static bool adding(void) { return sees("Order by plays") && sees("Sound group") && sees("BACK"); }        /* the Filter window */
static void clear(void) { tap_text("FILTER"); tap_text("Everything"); }        /* all songs again */
static void fresh(void) { clear(); tap_text("FILTER"); answers(); OK(adding()); tap_text("BACK"); answers(); OK(!adding()); }     /* it asks for the first filter at once; closed without one, all songs are there, and NEW still is */
static void put_in(const char *kind) { if (!adding()) tap_text("FILTER"); tap_text(kind); answers(); }
/* without a value: it only divides, or orders; with one: a tap on its header, and there it is */
static int32_t played(const char *t)                         /* how far the background of a song goes */
{
    lv_refr_now(NULL);
    for (lv_obj_t *o = seen(t, 0, true); o; o = lv_obj_get_parent(o)) if (lv_obj_has_state(o, LV_STATE_CHECKED)) { lv_obj_t *b = lv_obj_get_child(o, 0); return lv_obj_is_hidden(b) ? 0 : lv_obj_get_width(b); }
    return -1;
}
static bool lit(const char *t)                               /* a row with this text has the background of what plays */
{
    lv_refr_now(NULL);
    for (int i = 0; i < 4; i++) for (lv_obj_t *o = seen(t, i, true); o; o = lv_obj_get_parent(o)) if (lv_obj_has_state(o, LV_STATE_CHECKED)) return true;
    return false;
}
static void add(const char *kind, const char *value) { put_in(kind); if (!value) return; tap_text(kind); answers(); tap_text(value); answers(); }
/* the X of a saved search that has this in it */
static void shelf_x(const char *t, int nth) { lv_refr_now(NULL); lv_area_t a; lv_obj_get_coords(seen(t, nth, false), &a); tap(s_w - 36, (a.y1 + a.y2) / 2); }
/* what a header that names something can be changed to is under its i */
static void change(const char *head)
{
    lv_refr_now(NULL); lv_obj_t *o = seen(head, 0, false); NEED(o); lv_area_t a; lv_obj_get_coords(o, &a);
    tap(s_w - 32, a.y2); answers(); OK(sees("REMOVE")); lv_obj_t *b = seen("Filter ", 0, false); if (!b) b = seen("Change...", 0, false); NEED(b); lv_obj_get_coords(b, &a); tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2); answers();
}
/* the heading in the list, not the header at the top of the same name */
static void tap_heading(const char *t) { lv_refr_now(NULL); lv_obj_t *o, *low = NULL; lv_area_t a, b; for (int i = 0; (o = seen(t, i, true)); i++) { if (strstr(lv_label_get_text(o), "none of these")) continue; lv_obj_get_coords(o, &a); if (low) lv_obj_get_coords(low, &b); if (a.y1 < s_h - 70 && (!low || a.y1 > b.y1)) low = o; } if (!low) { printf("no heading %s\n", t); shot("fail"); } NEED(low); tap_on(low); }
static void swipe_by(int dy) { down(240, dy < 0 ? 600 : 220); for (int i = 1; i <= 10; i++) { s_at.y = (dy < 0 ? 600 : 220) + dy * i / 10; run(20); } run(60); up(); run(100); }
static void tap_play(void)                                   /* of the first header, under the filters: the list goes back to its start */
{
    for (int i = 0; i < 30; i++) swipe_by(260);
    run(1500);
    for (int y = 100; y < 400; y += 6) {
        lv_point_t at = { 36, y };
        lv_obj_t *o = lv_indev_search_obj(lv_screen_active(), &at);
        lv_area_t a;
        if (!o || !lv_obj_is_clickable(o)) continue;
        lv_obj_get_coords(o, &a);
        if (a.x1 > 8 && a.x2 < 80 && a.y2 - a.y1 > 30) { tap(36, (a.y1 + a.y2) / 2); return; }
    }
    OK(!"a header with a play button");
}
static int objects(lv_obj_t *o) { int n = 1; for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) n += objects(lv_obj_get_child(o, (int32_t)i)); return n; }
static bool type_in(lv_obj_t *o, const char *t)
{
    if (lv_obj_check_type(o, &lv_textarea_class) && reached(o, true)) { lv_textarea_add_text(o, t); return true; }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) if (type_in(lv_obj_get_child(o, (int32_t)i), t)) return true;
    return false;
}
/* a letter alone in its box, the last one from the top if low */
static lv_obj_t *box(const char *l, bool low) { lv_refr_now(NULL); lv_obj_t *o, *is = NULL; for (int i = 0; (o = seen(l, i, false)); i++) if (!strcmp(lv_label_get_text(o), l) && (low || !is)) is = o; return is; }
static void tap_box(const char *l, bool low) { lv_obj_t *o = box(l, low); if (!o) shot("fail"); NEED(o); tap_on(o); run(250); }
/* a part of that song in the list, all of it in view: other songs have such letters as well */
static bool beside(const char *title, const char *l)
{
    lv_refr_now(NULL);
    lv_area_t a, w;
    lv_obj_t *o = NULL;
    for (int i = 0; (o = seen(title, i, true)); i++) { lv_obj_get_coords(o, &w); if (w.y2 < s_h - 60) break; }
    if (!o) return false;
    for (int i = 0; (o = seen(l, i, false)); i++) {
        lv_obj_get_coords(o, &a);
        if (!strcmp(lv_label_get_text(o), l) && a.y1 > w.y1 && a.y1 < w.y1 + 130 && a.x1 >= 20 && a.x2 <= s_w - 8) return true;
    }
    return false;
}
/* the button with the earlier searches is there */
static bool earlier(void)
{
    lv_refr_now(NULL);
    lv_area_t a;
    lv_obj_t *o;
    for (int i = 0; (o = seen(LV_SYMBOL_DOWN, i, false)); i++) { lv_obj_get_coords(o, &a); if (a.y2 < 48 && a.x1 > 146 && a.x2 < 228) return true; }
    return false;
}
/* The same card after a restart: this program once more */
static int again(void)
{
    setenv("TZ", "UTC", 1);
    library_init_at(TD_LIB_DIR, TD_ROOT "/index.bin"); NEED(library_count() == 260);
    history_init(TD_ROOT); thumbs_init(TD_ROOT); labels_init(TD_ROOT "/labels.txt"); hist_test_now = NOON;
    NEED(ui_init() == ESP_OK); ui_show_deck(); state(DECK_STOPPED, TD_PLAY_STOPPED); run(500);
    NEED(sounds_open(TD_ROOT)); filters_init(TD_ROOT); fits_init(TD_ROOT);
    ui_show_find(); answers(); run(500); covers(); shot("search_restarted");
    OK(sees("Crew 03") && beside("Tune 036", "A") && !beside("Tune 037", "A") && earlier());
    tap(159, 24); run(250); shot("search_restarted_earlier"); OK(sees("Order by plays") && sees("Newest first")); tap_text("CLOSE");
    fresh(); OK(sees("Tune ") && sees("FILTER"));
    return done("find after a restart");
}
static uint32_t s_first;
extern uint32_t s_ear_left, s_ear_open;
extern bool s_tabled;
static void plays(uint32_t id, const char *title) { td_now_playing_t np = { .id = id, .duration_ms = 20000 }; snprintf(np.title, sizeof np.title, "%s", title); snprintf(np.artist, sizeof np.artist, "Crew 03"); ui_set_now_playing(&np); state(DECK_PLAYING, TD_PLAY_PLAYING); run(500); }

static int s_halts;
static void halt(void) { s_halts++; }

int main(int n_, char **v_)
{
    if (n_ > 1) return again();
    start();
    const int sad = tags_find("Mood/Sad"), talk = tags_find("Voice/Talking"), bells = tags_find("Instrument/Percussion/Bells");
    char a[40], al[60], ti[60], dir[120];
    FILE *f = fopen(TD_ROOT "/device.txt", "wb"); NEED(f); fprintf(f, "dev-0\n"); fclose(f);
    mkdir(TD_ROOT "/Tables", 0777); NEED(sounds_open(TD_ROOT)); filters_init(TD_ROOT);
    for (int k = 0; k < 252; k++) {                          /* 21 artists with 2 albums of 6; every third is sad, every third has bells */
        snprintf(a, sizeof a, "Crew %02d", k / 12); snprintf(al, sizeof al, "Record %02d", k / 6); snprintf(ti, sizeof ti, k == 44 ? "Tune %03d (Crew 05 Remix)" : "Tune %03d", k); snprintf(dir, sizeof dir, "%s/%s", a, al);
        const uint32_t id = put(dir, ti, a, al, k / 12 % 2 ? "Rock" : "Soul", 20, false, k / 12 % 3 == 0 ? "ocean" : k / 12 % 3 == 1 ? "sunset" : "grey");
        if (!k) s_first = id;
        if (k == 251) { heard_long(id); continue; }
        if (k == 250) continue;                              /* nobody has listened to it */
        heard(id, k / 12 % 3 == 0 ? sad : k / 12 % 3 == 1 ? bells : talk);
    }
    for (uint32_t i = 0, id; i < 8; i++) { lib_track_t t; NEED(library_at(i, &t)); id = t.id; if (id < s_first) heard(id, -1); }
    fits_init(TD_ROOT); NEED(fits_update(yes, NULL)); covers();

    ui_show_deck(); run(500); shot("search_button"); tap_text("LIBRARY"); OK(posted(TD_EVT_UI_FIND)); ui_show_find(); run(500); shot("search_empty"); OK(s_w == 480);
    answers(); shot("search_all"); OK(sees("All your songs") && sees("All your songs  -  ") && sees(" minutes") && sees("Tune ") && earlier() && sees("FILTER"));
    tap(187, 24); run(300); OK(sees("No previous filters")); tap_text("CLOSE");      /* the key for the earlier ones is always there */
    tap_text("FILTER"); shot("search_add"); OK(!sees("Sync group") && sees("Album") && sees("Voice") && sees("Order by plays") && sees("Sound group")); tap_text("BACK");

    /* ---- a filter, and a list that has no end to ask for */
    put_in("Mood"); OK(sees("Moods") && sees("The feeling that")); tap_text("Moods"); shot("search_values"); tap_text("Sad"); answers(); covers(); shot("search_sad");
    OK(sees("Tune") && sees(LV_SYMBOL_SAVE "  SAVE") && !sees("SAVED") && sees("FILTER") && a_song());
    /* NEW, and then nothing is chosen: all songs, the key is still there, and what was there is among the earlier ones */
    clear(); tap_text("FILTER"); answers(); OK(adding()); tap_text("BACK"); answers(); shot("search_new_closed");
    OK(!adding() && sees("All your songs") && !sees("Sad") && sees("FILTER") && earlier() && a_song());
    /* the header Songs is there with a filter, too, and stands for what fits */
    add("Mood", "Sad"); OK(sees("Songs") && sees("The songs that fit") && !sees("All your songs") && sees("Sad")); shot("search_songs_filtered");
    clear(); tap_text("FILTER"); answers(); OK(adding()); tap_text("BACK"); answers(); OK(sees("All your songs") && sees("FILTER"));      /* and once more, from there */
    tap(159, 24); run(250); OK(sees("Earlier searches")); tap_text("Sad"); answers(); OK(sees("Sad") && sees(LV_SYMBOL_SAVE "  SAVE") && sees("FILTER") && a_song());
    /* a new version: the tables are to be made again. The list says so, and comes by itself when they are there */
    remove(TD_ROOT "/Tables/best.tbl");                      /* else the kept answer is shown meanwhile */
    remove(TD_ROOT "/Tables/fits.grid"); s_tabled = false; ui_find_library_changed(); ui_find_open(); answers(); run(1000); answers(); shot("search_tables");
    OK(sees("Working out which songs fit") && !sees("Nothing fits") && !sees("Tune "));
    NEED(fits_update(yes, NULL)); s_tabled = true; run(300); answers(); OK(!sees("Working out") && sees("Tune"));
    const int before = objects(lv_screen_active()); int most = before;
    for (int i = 0; i < 14; i++) { swipe_by(-250); const int n = objects(lv_screen_active()); if (n > most) most = n; } run(1500);
    printf("find: %d objects at first, %d at most\n", before, most); OK(most < before * 2 + 60 && sees("FILTER")); shot("search_sad_further");
    for (int i = 0; i < 20; i++) swipe_by(260); run(1500); OK(sees("FILTER"));

    /* ---- divided: by artist, closed; opened by hand it stays so */
    add("Artist", NULL); covers(); shot("search_artists"); OK(sees("Crew") && !sees("Tracks") && !a_song());
    tap_nth("Crew", 0); answers(); shot("search_artist_open"); OK(a_song()); tap_nth("Crew", 0); answers(); OK(!a_song()); tap_nth("Crew", 0); answers(); OK(a_song());
    add("Album", NULL); OK(sees("Albums") && earlier());
    OK(sees("Artists") && sees("Whoever made the music") && sees("Songs that came out together")); tap_nth("Crew", 0); answers(); shot("search_albums"); OK(sees("Record"));
    tap(159, 24); run(250); shot("search_earlier"); OK(sees("Artists") && seen("Sad", 1, true) && !sees("By artist")); tap_nth("Sad", 0); answers(); OK(sees("Tune") && !sees("Albums"));      /* it is open again */
    tap(159, 24); run(250); tap_nth("Sad", 1); answers(); OK(sees("Tune") && !sees("Artists"));

    /* ---- parts: what is sad is orange, the other one small */
    tap_parts(); answers(); shot("search_parts"); OK(box("A", false) && box("B", false) && sees("'"));
    const td_list_req_t *l = WITH(td_list_req_t);
    s_last = -1; tap_box("B", false); answers(); OK(posted(TD_EVT_UI_PLAY_LIST) && l->start_ms == 8000 && l->n > 50 && l->first != LIB_NONE);
    const uint32_t id = l->first; char title[LIB_TITLE_MAX]; library_title(id, title);
    plays(id, title); ui_set_play_pos(9000); run(300); shot("search_playing"); OK(sees(LV_SYMBOL_PAUSE));
    s_last = -1; tap_box("A", false); run(200); OK(s_last == TD_EVT_UI_SEEK && *WITH(uint32_t) == 0);
    s_last = -1; tap_key(title); OK(quiet());     /* it plays already */

    /* a song that is started in the list is followed */
    char next[LIB_TITLE_MAX]; other_song(title, next); const uint32_t nid = s_first + (uint32_t)atoi(next + 5);
    s_last = -1; tap_text(next); answers(); OK(posted(TD_EVT_UI_PLAY_LIST) && l->first == nid && l->start_ms == 0); plays(nid, next); answers(); swipe_by(-40); run(1000);
    plays(s_first + 75, "Tune 075"); answers(); run(1500); OK(seen("Tune 075", 1, true)); plays(id, title); answers(); run(1500); for (int i = 0; i < 30; i++) swipe_by(260); run(1500);

    /* ---- more about it: its tags are filters */
    change("Sad"); tap_text("CLOSE"); OK(!sees("CLOSE"));
    ui_set_play_pos(1000); answers();
    s_last = -1; tap_play(); answers(); OK(posted(TD_EVT_UI_PLAY_LIST) && l->first == LIB_NONE && l->n > 50);

    /* ---- from the letter in the player: songs with a part like it */
    tap_box("A", true); answers(); covers(); shot("search_like_part"); OK(sees("Like part of") && !box("B", false) && sees("Tune")); other_song(title, next); tap_i(next); answers(); OK(box("B", false));

    /* ---- scrolled far down, and then all is closed: the list ends above where it was, and its end is shown, not nothing */
    fresh(); tap(240, 700); run(200); add("Album", NULL); add("Artist", NULL); answers(); tap_text("+/-"); answers(); tap_text("+/-"); answers();
    for (int i = 0; i < 40; i++) swipe_by(-600);
    run(1500); OK(!sees("All your songs")); for (int i = 0; i < 3; i++) { tap_text("+/-"); answers(); run(300); OK(sees("Record") || sees("Crew")); } shot("search_closed_far_down");
    /* ---- saved, used, deleted */
    clear(); answers(); add("Instrument", "Bells"); add("Genre", "Soul"); shot("search_two"); tap_text(LV_SYMBOL_SAVE "  SAVE"); run(200); OK(!sees(LV_SYMBOL_SAVE "  SAVE") && sees("SAVED"));
    add("Mood", "Sad"); tap_text(LV_SYMBOL_SAVE "  SAVE"); run(200); swipe_by(-250); tap_text("SAVED"); shot("search_saved_over"); OK(seen("Bells | Percussion", 1, true) && sees("Soul") && seen("Sad", 0, true));
    tap(240, 700); run(200); OK(!sees("Delete this search?")); tap_text("SAVED"); shelf_x("Bells | Percussion", 1); run(200); OK(sees("Delete this search?") && sees("Bells | Percussion, Soul, Sad")); shot("search_forget"); OK(true); tap_text("DELETE"); run(200); shot("search_saved_left"); OK(!sees("Delete this search?"));      /* the others are still there */
    tap(240, 700); run(200);
    fresh(); tap_text("SAVED"); shot("search_saved"); OK(sees("Bells | Percussion") && sees("Soul")); tap_text("Bells | Percussion"); answers(); OK(sees("Tune"));
    int n = 0; free(filters_all(&n)); OK(n == 1);
    /* how far it was opened is saved too, in place of the same filters closed, and comes back with them */
    plays(s_first + 223, "Tune 223"); answers();             /* the player names it, too */
    add("Album", NULL); OK(!sees("Tune 19")); tap_text(LV_SYMBOL_SAVE "  SAVE"); run(200); tap_text("+/-"); answers(); OK(sees("Tune 19")); tap_text(LV_SYMBOL_SAVE "  SAVE"); run(200); OK(!sees(LV_SYMBOL_SAVE "  SAVE"));
    n = 0; char (*set)[FILTERS_TEXT] = filters_all(&n); OK(n == 2);
    { /* in a group: its devices, and a song under each that has it */
      uint32_t *ids, all = library_card_songs(&ids); OK(all > 20);
      library_lend_name(0, "deck-1a2b"); library_lend_name(1, "iphone-3c4d"); library_lend_name(2, "mac-5e6f");
      lend_begin(); for (uint32_t i = 0; i < all; i++) { if (i % 2) lend_on(ids[i], 1); if (i % 3 == 0) lend_on(ids[i], 2); } lend_end(); free(ids);
      ui_find_library_changed(); answers(); clear(); answers(); tap_text("FILTER"); shot("search_add_group"); OK(sees("Sync group")); tap_text("BACK");
      add("Sync group", NULL); shot("search_group"); OK(sees("Tape Deck (1a2b)") && sees("iPhone (3c4d)") && sees("Mac (5e6f)") && sees("Sync group") && sees(UP_AIR) && !sees(UP_NO_AIR));
      extern char stub_gone[40]; strcpy(stub_gone, "mac-5e6f"); ui_find_reach(); run(200); shot("search_group_gone"); OK(sees(UP_NO_AIR) && sees(UP_AIR)); *stub_gone = 0; ui_find_reach(); run(200); OK(!sees(UP_NO_AIR));
      /* one comes while one looks: its heading too, on a board as on a phone, and where one is in the list nothing moves */
      #define HAVE(three) do { uint32_t *i_, a_ = library_card_songs(&i_); lend_begin(); for (uint32_t i = 0; i < a_; i++) { if (i % 2) lend_on(i_[i], 1); if (i % 3 == 0) lend_on(i_[i], 2); if (three && i % 4) lend_on(i_[i], 3); } lend_end(); free(i_); ui_library_changed(); } while (0)
      library_lend_name(3, "deck-66fe"); ui_library_changed(); run(500); answers(); OK(!sees("Tape Deck (66fe)"));
      HAVE(1); run(500); answers(); shot("search_group_comes"); OK(sees("Tape Deck (66fe)") && sees("Mac (5e6f)"));
      HAVE(0); run(500); answers(); OK(!sees("Tape Deck (66fe)") && sees("Mac (5e6f)"));
      tap_heading("Tape Deck (1a2b)"); answers(); for (int i = 0; i < 3; i++) swipe_by(-250); run(1500); answers();
      lv_obj_t *o = seen("Tune ", 1, true); NEED(o); char at[60]; snprintf(at, sizeof at, "%s", lv_label_get_text(o)); lv_area_t a1, a2; lv_obj_get_coords(o, &a1);
      HAVE(1); run(500); answers(); run(500); for (int i = 0; i < 100 && !seen(at, 0, true); i++) { usleep(5000); run(20); } o = seen(at, 0, true); OK(o); if (o) { lv_obj_get_coords(o, &a2); OK(a1.y1 == a2.y1); }
      for (int i = 0; i < 30; i++) swipe_by(260); run(1500); answers(); HAVE(0); run(500); answers(); library_lend_name(3, "");
      clear(); answers(); add("Sync group", "iPhone (3c4d)"); shot("search_group_one"); OK(sees("iPhone (3c4d)") && !sees("Mac (5e6f)") && a_song());
      /* the (i) of a song: every device that has it, and a tap on one asks for that one's songs as well */
      tap_i("Tune "); answers(); shot("search_group_info"); OK(sees("Mac (5e6f)") || sees("Tape Deck (1a2b)")); tap_text(sees("Mac (5e6f)") ? "Mac (5e6f)" : "Tape Deck (1a2b)"); answers(); shot("search_group_both"); OK(sees("iPhone (3c4d)") && a_song());
      clear(); answers(); add("Sync group", "iPhone (3c4d)");
      add("Album", NULL); shot("search_album_part"); OK(sees(" of 6 songs"));      /* how many are on it is said where some don't fit */
      for (uint32_t i = 0; i < 3; i++) library_lend_name(i, "");
      lend_begin(); lend_end(); ui_find_library_changed(); clear(); answers(); } int k_ = 0; while (k_ < n && !strstr(set[k_], ";Open=1")) k_++; OK(k_ < n); free(set);
    fresh(); tap_text("SAVED"); shot("search_saved_two"); tap_nth("Bells | Percussion", k_); answers(); shot("search_saved_open"); OK(sees("Albums") && sees("Tune 19") && !sees(LV_SYMBOL_SAVE "  SAVE"));
    fresh(); tap_text("SAVED"); shelf_x("Albums", 0); run(200); tap_text("DELETE"); run(200); tap(240, 700); run(200); free(filters_all(&n)); OK(n == 1);

    /* ---- one album: its row, then its songs in their order without covers */
    put_in("Album"); tap_text("Albums"); run(200); shot("search_typing");
    type_in(lv_screen_active(), "record 07"); answers(); shot("search_typed"); tap_text("Record 07"); answers(); covers(); shot("search_album");
    OK(sees("Record 07") && sees("Tune 042") && sees("Tune 043") && sees("Crew 03"));

    /* ---- most played first; nothing is left out */
    clear(); answers(); add("Order by plays", NULL); shot("search_plays"); OK(sees("Order by plays") && sees("Tune"));

    /* ---- more about a song: its tags are filters; one of two values is enough; its album is a new search */
    tap(s_w - 32, 306); answers(); shot("search_info"); OK(sees("SIMILAR") && sees("Album: Record") && box("Soul", false));
    tap_box("Soul", false); answers(); OK(sees("Order by plays") && sees("Songs whose files are labeled so"));
    change("Soul"); shot("search_genres"); OK(sees("Rock") && sees("120") && sees("REMOVE")); tap_text("OR ANOTHER"); answers(); tap_text("Rock"); answers(); shot("search_or"); OK(sees("Soul or Rock or..."));
    tap_text("CLOSE"); answers(); OK(sees("Soul or Rock"));
    change("Soul or Rock"); tap_text("GROUP BY"); answers(); shot("search_headings"); OK(sees("Genres") && sees("Rock") && !sees("120 songs") && sees("Other") && sees("Genres") && sees("The kind of music, as"));
    tap(s_w - 32, 324); answers(); shot("search_head_info"); OK(sees("ONLY THIS") && box("Songs whose files are labeled so", false)); tap(s_w - 32, 324); answers();

    /* ---- a header opens what can be done with it: what was chosen becomes a way to divide in the same place, and then goes */
    clear(); answers(); add("Mood", "Sad"); add("Artist", NULL); OK(sees("Whoever made the music") && sees("Sad") && !sees("The feeling that") && !sees(LV_SYMBOL_CLOSE));
    change("Sad"); shot("search_edit"); OK(sees("REMOVE")); tap_text("GROUP BY"); answers(); OK(sees("Moods") && sees("The feeling that") && sees("Artists"));
    tap_text("Moods"); answers(); OK(!sees("GROUP BY  ")); tap_text("REMOVE"); answers(); OK(!sees("Moods") && sees("Artists"));
    /* a finger that stays on a header carries it to another place: the albums, then their artists. A short drag scrolls, and one that comes back changes nothing */
    add("Album", NULL); OK(sees("Albums"));
    { lv_area_t a, b; lv_obj_get_coords(seen("Artists", 0, true), &a); lv_obj_get_coords(seen("Albums", 0, true), &b); OK(a.y1 < b.y1);
      down(200, a.y1 + 8); run(700); drag(200, b.y1 + 20, 300); run(100); shot("search_carried"); up(); answers(); shot("search_carried_over");
      lv_area_t c; lv_obj_get_coords(seen("Albums", 0, true), &c); OK(c.y1 == a.y1 && !sees("REMOVE"));
      down(200, a.y1 + 8); run(700); drag(200, b.y1 + 20, 300); drag(200, a.y1 + 8, 300); up(); run(500); lv_obj_get_coords(seen("Albums", 0, true), &c); OK(c.y1 == a.y1 && !sees("REMOVE"));
      down(200, b.y1 + 8); run(700); drag(200, a.y1, 300); up(); answers(); lv_obj_get_coords(seen("Artists", 0, true), &c); OK(c.y1 == a.y1); swipe_by(-250); swipe_by(260); run(1500); }
    /* a finger that goes sideways pushes it out of the list, to either side; not if it comes back, doesn't go far, or goes down more than across; and it isn't a tap */
    { lv_area_t a, c; lv_refr_now(NULL); lv_obj_t *al = seen("Albums", 0, true); lv_obj_get_coords(al, &a); const int y = a.y1 + 12;
      down(150, y); drag(150 + s_w / 5, y, 200); up(); run(500); lv_obj_get_coords(seen("Albums", 0, true), &c); OK(c.x1 == a.x1 && !sees("REMOVE"));
      down(120, y); drag(120 + s_w / 2, y + 6, 300); shot("search_pushed"); lv_obj_get_coords(al, &c); OK(c.x1 > a.x1 + s_w / 3); drag(125, y, 200); up(); run(500); lv_obj_get_coords(seen("Albums", 0, true), &c); OK(c.x1 == a.x1 && !sees("REMOVE"));
      down(120, y); run(700); drag(120 + s_w / 2, y, 300); up(); answers(); OK(sees("Albums") && !sees("REMOVE"));      /* it is carried then */
      down(120, y); drag(120 + s_w / 2, y, 200); up(); answers(); shot("search_pushed_out"); OK(!sees("Albums") && sees("Artists") && !sees("REMOVE"));
      add("Album", NULL); down(400, y); drag(400 - s_w / 2, y, 200); up(); answers(); OK(!sees("Albums") && sees("Artists")); add("Album", NULL); }
    tap_text("Albums"); answers(); tap_text("REMOVE"); answers(); OK(!sees("Albums"));
    /* albums stay under what sorts by sound, whichever came first and wherever a finger puts them */
    { lv_area_t a, b; clear(); answers(); add("Album", NULL); add("Mood", NULL); lv_obj_get_coords(seen("Moods", 0, true), &a); lv_obj_get_coords(seen("Albums", 0, true), &b); OK(a.y1 < b.y1);
      down(200, b.y1 + 8); run(700); drag(200, a.y1, 300); up(); answers(); shot("search_album_stays"); lv_obj_get_coords(seen("Moods", 0, true), &a); lv_obj_get_coords(seen("Albums", 0, true), &b); OK(a.y1 < b.y1);
      clear(); answers(); add("Artist", NULL); }
    /* what fits is orange under a heading, too, not only with a filter; on an album by itself there is nothing to fit */
    { const lv_color_t orange = lv_obj_get_style_text_color(seen("FILTER", 0, false), 0);
      clear(); answers(); add("Album", NULL); tap_heading("Record 00"); answers(); OK(sees("Tune 000") && !lv_color_eq(lv_obj_get_style_text_color(seen("Tune 000", 0, true), 0), orange));
      clear(); answers(); add("Genre", NULL); add("Album", NULL); tap_heading("Soul"); answers(); tap_heading("Record 00"); answers(); shot("search_fits_heading"); OK(!sees("6 songs")); OK(sees("Tune 000") && lv_color_eq(lv_obj_get_style_text_color(seen("Tune 000", 0, true), 0), orange));
      clear(); answers(); add("Artist", NULL); }
    /* there is nothing to choose of an order */
    add("Newest first", NULL); tap_text("Newest first"); run(300); shot("search_edit_order"); OK(sees("REMOVE") && !sees("GROUP BY")); tap_text("REMOVE"); answers(); OK(!sees("Newest first") && sees("Artists"));
    /* one album: the header is the filter, and a tap changes it; the heading under it is the album, and a tap closes it */
    /* the key of an album plays all of it, that of the header Albums all of them, that of anything else what fits; a song that is tapped has its album around it */
    #define KEY_OF(t) { lv_refr_now(NULL); lv_area_t a; lv_obj_get_coords(seen(t, 0, false), &a); tap(36, a.y1 + 14); answers(); OK(posted(TD_EVT_UI_PLAY_LIST)); }
    clear(); answers(); add("Track", NULL); NEED(type_in(lv_screen_active(), "tune 00")); run(300); tap(435, s_h - 35); answers(); add("Album", NULL); shot("search_keys");
    OK(sees("Record 00") && sees("Record 01") && !sees("Record 02")); KEY_OF("tune 00"); OK(l->n == 10); KEY_OF("Albums"); OK(l->n == 12); KEY_OF("Record 01"); OK(l->n == 6);
    tap_heading("Record 01"); answers(); OK(sees("Tune 011")); tap_key("Tune 007"); answers(); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 12);
    /* a heading is like a filter: a song that is started in one is followed by what else is in it, and no more */
    { clear(); answers(); add("Genre", NULL); add("Album", NULL); KEY_OF("Soul"); const uint32_t soul = l->n; OK(soul > 100 && soul < 160); plays(s_first, "Tune 000"); answers(); run(1500); OK(lit("Tune 000")); tap_key("Tune 001"); answers(); OK(posted(TD_EVT_UI_PLAY_LIST) && l->first == s_first + 1 && l->n == soul); plays(s_first + 223, "Tune 223"); answers(); }
    /* albums by words: each has its heading, also inside those of a group by, where only the songs that fit play */
    clear(); answers(); put_in("Album"); tap_text("Albums"); run(200); NEED(type_in(lv_screen_active(), "record 0")); run(300); tap(435, s_h - 35); answers(); run(300); shot("search_album_words");
    OK(sees("Record 00") && sees("Record 01")); tap_heading("Record 00"); answers(); OK(sees("Tune 000") && !sees("Tune 006"));
    add("Genre", NULL); OK(sees("Rock") && sees("Soul") && !sees("Record 0")); tap_heading("Soul"); answers(); shot("search_album_words_in"); OK(sees("Record 00") && sees("Record 01") && !sees("Record 02") && !sees("Tune 0"));
    clear(); answers(); put_in("Album"); tap_text("Albums"); run(200); type_in(lv_screen_active(), "record 07"); answers(); tap_text("Record 07"); answers();
    OK(seen("Record 07", 1, true)); tap_heading("Record 07"); answers(); shot("search_album_closed"); OK(seen("Record 07", 1, true) && !sees("Tune 042") && !sees("GROUP BY")); tap_heading("Record 07"); answers(); OK(sees("Tune 042"));
    /* the cover is on the heading: its songs have its two colours behind the key, as on the cassette */
    covers(); run(300); shot("search_album_bands"); { lv_refr_now(NULL); lv_area_t c; lv_obj_get_coords(seen("Tune 042", 0, false), &c); lv_point_t at = { 36, c.y1 + 14 }; lv_obj_t *o = lv_indev_search_obj(lv_screen_active(), &at); NEED(o && lv_obj_get_child_count(o) == 2);
      lv_obj_t *b = lv_obj_get_child(o, 0); NEED(lv_obj_get_child_count(b) == 2); OK(!lv_obj_is_hidden(b) && !lv_color_eq(lv_obj_get_style_bg_color(lv_obj_get_child(b, 0), 0), lv_obj_get_style_bg_color(lv_obj_get_child(b, 1), 0))); }
    tap_nth("Record 07", 0); answers(); shot("search_album_tapped"); OK(sees("REMOVE") && sees("GROUP BY") && sees(LV_SYMBOL_OK "  Record 07")); tap_text("CLOSE"); answers(); OK(sees("Tune 042"));
    change("Record 07"); tap_text("GROUP BY"); answers(); OK(sees("Albums") && sees("Songs that came out") && !sees("Tune 042"));

    /* ---- the button of another artist is one more that will do, that of a mood has to fit as well; of several each can go */
    clear(); answers(); put_in("Artist"); tap_text("Artists"); run(200); type_in(lv_screen_active(), "crew 03"); answers(); tap_text("Crew 03"); answers();
    { lv_refr_now(NULL); lv_obj_t *o = seen("Tune 044", 0, false); NEED(o); lv_area_t c; lv_obj_get_coords(o, &c); tap(s_w - 32, c.y2); } answers(); swipe_by(-200); run(1500); shot("search_remixer"); tap_box("Crew 05", false); run(200); shot("search_or_sheet"); OK(sees(LV_SYMBOL_PLUS "  Crew 05") && sees("Only Crew 05")); tap(240, 130); run(200); OK(!sees("Only Crew 05") && sees("Tune 044"));
    tap_box("Crew 05", false); run(200); tap_text("Only Crew 05"); answers(); OK(sees("Tune 060") && !sees("Tune 043"));
    /* the picture is of that artist's albums, not of somebody's who is on a song with them */
    covers(); run(500); { static uint16_t own[THUMB_S * THUMB_S]; lv_area_t c; lv_obj_get_coords(seen("Crew 05", 0, false), &c); lv_point_t at = { 36, c.y2 }; lv_obj_t *o = lv_indev_search_obj(lv_screen_active(), &at); NEED(o && lv_obj_get_child_count(o));
      const lv_image_dsc_t *is = lv_image_get_src(lv_obj_get_child(o, 0)); shot("search_artist_picture"); NEED(thumbs_get(s_first + 60, false, own) == 1); OK(is && !memcmp(is->data, own, sizeof own)); }
    tap(159, 24); run(250); tap_nth("Crew 03", 0); answers();
    tap_box("Crew 05", false); run(200); tap_text(LV_SYMBOL_PLUS "  Crew 05"); answers(); shot("search_or_artist"); OK(sees("Crew 03 or Crew 05"));
    change("Crew 03 or Crew 05"); run(300); shot("search_or_edit"); OK(sees("REMOVE ALL") && sees(LV_SYMBOL_CLOSE "  Crew 03") && sees(LV_SYMBOL_CLOSE "  Crew 05"));
    tap_text(LV_SYMBOL_CLOSE "  Crew 03"); answers(); shot("search_or_less"); OK(sees("Crew 05") && !sees("Crew 03 or") && !sees("Tune 043") && sees("Tune 060"));

    /* ---- what sounds like something that nobody has listened to: that comes first, and then there it is */
    clear(); answers(); put_in("Track"); NEED(type_in(lv_screen_active(), "tune 250")); run(300); tap(435, s_h - 35); answers();
    s_ear_open = 0; tap_i("Tune 250"); answers(); shot("search_parts_soon"); OK(s_ear_open == s_first + 250 && sees("Listening to it now")); tap_i("Tune 250"); s_ear_open = 0; answers(); OK(!sees("Listening to it now"));
    { lv_refr_now(NULL); lv_area_t a; lv_obj_get_coords(seen("Crew 20", 0, false), &a); tap(s_w - 32, a.y1); } answers(); shot("search_info_soon"); OK(!sees("REMOVE") && s_ear_open == s_first + 250 && sees("Listening to it now"));
    tap_text("SIMILAR"); answers(); shot("search_unheard"); OK(sees("Listening to it first, then comparing: 0 of 1 done") && s_ear_left == 1);
    heard(s_first + 250, sad); s_ear_left = 0; answers(); run(500); answers(); shot("search_unheard_done"); OK(sees("Like Tune 250") && !sees("Listening to it") && a_song());

    /* ---- a track: what has the words is listed while they are typed, with whose it is; a tap takes that one, the first row all of them */
    clear(); answers(); put_in("Track"); NEED(type_in(lv_screen_active(), "tune 06")); for (int i = 0; i < 60 && !sees("Tune 061"); i++) { usleep(5000); run(60); } shot("search_track_typing");
    OK(sees("Every track with \"tune 06\"") && sees("Tune 060") && sees("Crew 05") && !sees("Tune 006"));
    tap_text("Tune 061"); answers(); shot("search_track_picked"); OK(sees("Tune 061") && !sees("Tune 060") && !sees("Every track"));
    clear(); answers(); put_in("Track"); NEED(type_in(lv_screen_active(), "tune 06")); for (int i = 0; i < 60 && !sees("Tune 061"); i++) { usleep(5000); run(60); } tap_text("Every track with"); answers(); OK(sees("Tune 060") && sees("Tune 061"));

    /* ---- songs that are there more than once */
    { lib_track_t *t = malloc(sizeof *t); char to[2][300], c[900]; NEED(t && library_get(s_first + 60, t)); uint32_t two[2];
      for (int i = 0; i < 2; i++) { snprintf(to[i], sizeof to[i], "%s/%s", TD_LIB_DIR, i ? "Again" : "Compilations"); snprintf(c, sizeof c, "mkdir -p '%s' && cp '%s' '%s/'", to[i], t->path, to[i]); NEED(!system(c)); snprintf(to[i] + strlen(to[i]), 100, "%s", strrchr(t->path, '/')); NEED((two[i] = library_add(to[i])) != LIB_NONE); }
      ui_library_changed(); clear(); answers(); put_in("Duplicate"); shot("search_copies"); OK(sees("Duplicates") && sees("3 files") && sees("Opus  -  ") && sees("Compilations/") && sees("Again/") && !sees("card/"));
      for (int i = 0; i < 2; i++) { library_remove(to[i]); remove(to[i]); } ui_library_changed(); clear(); answers(); put_in("Duplicate"); shot("search_copies_none"); OK(sees("No song is here more than once")); free(t); }

    /* ---- a song of another deck, which goes away: it keeps its color, and its antenna is crossed out */
    { extern _Bool s_reach;
      const lib_track_t lent = { .path = LIB_LENT "3f5fc00f-76c8-5b15-b434-eab50058e178", .title = "Distant Tune", .artist = "Somebody Else", .album = "Far", .duration_ms = 200000, .served = true, .mtime = 1 };
      lend_begin(); NEED(lend_put(&lent, 1) == 1); lend_end(); ui_library_changed(); clear(); answers(); put_in("Track"); NEED(type_in(lv_screen_active(), "distant")); run(300); tap(435, s_h - 35); answers();
      OK(sees("Distant Tune") && !sees(UP_NO_AIR)); s_reach = false; ui_find_reach(); run(200); shot("search_far"); OK(sees("Distant Tune") && sees(UP_NO_AIR));
      s_reach = true; ui_find_reach(); run(200); OK(!sees(UP_NO_AIR)); lend_begin(); lend_end(); library_unserve(); ui_library_changed(); clear(); answers(); }

    /* ---- songs that come while one looks: on a phone the list takes them in by itself, at its top or once one is back in the app */
    { char p[3][300]; const uint32_t was = library_count();
      #define COMES(i, t) ({ lib_track_t *t_ = malloc(sizeof *t_); const uint32_t id_ = put("Came", t, "Aaron", t, "Soul", 20, false, "grey"); NEED(library_get(id_, t_)); snprintf(p[i], sizeof p[i], "%s", t_->path); free(t_); ui_library_changed(); })
      clear(); answers(); add("Album", NULL); OK(sees("Record 00"));
      COMES(0, "AAA one"); run(1000); answers(); OK(!sees("AAA one"));                         /* a board: as it was */
      ui_find_follows = true; COMES(1, "AAA two"); run(300); answers(); shot("search_came"); OK(sees("AAA one") && sees("AAA two"));
      for (int i = 0; i < 3; i++) swipe_by(-250); run(1500); lv_obj_t *o = seen("Record ", 1, true); NEED(o); char at[60]; snprintf(at, sizeof at, "%s", lv_label_get_text(o)); lv_area_t a1, a2; lv_obj_get_coords(o, &a1);
      COMES(2, "ZZZ three"); run(1000); answers(); o = seen(at, 0, true); NEED(o); lv_obj_get_coords(o, &a2); OK(a1.y1 == a2.y1);   /* further down nothing moves */
      ui_find_back(); run(300); answers(); run(500); o = seen(at, 0, true); NEED(o); lv_obj_get_coords(o, &a2); OK(a1.y1 == a2.y1);      /* nor when one is back: it keeps its place */
      /* within headings that were opened: they are asked for again, too, before the place is there, and until then nobody knows how long they are */
      clear(); answers(); add("Genre", NULL); add("Album", NULL); tap_heading("Soul"); answers(); tap_heading("Record 00"); answers(); for (int i = 0; i < 4; i++) swipe_by(-250); run(1500); answers();
      o = seen("Record ", 1, true); NEED(o); snprintf(at, sizeof at, "%s", lv_label_get_text(o)); lv_obj_get_coords(o, &a1); shot("search_back_before");
      ui_library_changed(); ui_find_back(); run(300); answers(); run(500); shot("search_back_within"); o = seen(at, 0, true); OK(o); if (o) { lv_obj_get_coords(o, &a2); OK(a1.y1 == a2.y1); }
      clear(); answers(); add("Album", NULL); answers();
      for (int i = 0; i < 12; i++) swipe_by(-250); run(1500); shot("search_came_end");
      for (int i = 0; i < 3; i++) { library_remove(p[i]); remove(p[i]); } ui_library_changed(); for (int i = 0; i < 20; i++) swipe_by(260); run(1500); answers(); OK(!sees("AAA one"));
      ui_find_follows = false; NEED(library_count() == was); }

    /* ---- the words of the song that plays: a button beside its name opens them over the player. The list gets shorter, stays usable, and what plays is in view in it */
    { extern int s_ear; const char *const w = "[00:01.00]One for the road\n[00:11.00]Two for the show\n[00:30.00]Three\n"; lyrics_t l; char page[1600] = "";
      #define ROW_BOTTOM(t) ({ lv_refr_now(NULL); lv_obj_t *o_ = seen(t, 0, true); lv_area_t a_ = { 0 }; if (o_) lv_obj_get_coords(o_, &a_); a_.y2; })
      s_ear = 0; clear(); answers(); add("Album", NULL); tap_heading("Record 00"); answers(); tap_text("Tune 005"); answers(); plays(s_first + 5, "Tune 005"); answers(); run(1500); ui_set_lyrics(NULL, FIND_CANT); run(300); OK(!ui_find_words_shown());
      NEED(lyrics_parse(strdup(w), &l)); ui_set_lyrics(&l, FIND_CANT); run(300); shot("own_words_button"); OK(!sees("One for the road")); s_heard = 12000; tap(185, s_h - 26); run(1500); shot("own_words"); OK(ui_find_words_shown() && sees("Two for the show") && sees("One for the road"));
      const int32_t top = s_h - 52 - 224; OK(ROW_BOTTOM("Tune 005") > 0 && ROW_BOTTOM("Tune 005") < top);
      for (int i = 6; i < 12; i++) { char t[20]; snprintf(t, sizeof t, "Tune %03d", i); plays(s_first + (uint32_t)i, t); lyrics_t m; NEED(lyrics_parse(strdup(w), &m)); ui_set_lyrics(&m, FIND_CANT); answers(); run(1500); if (i == 11) shot("own_words_later"); OK(ui_find_words_shown() && ROW_BOTTOM(t) > 0 && ROW_BOTTOM(t) < top); }
      s_heard = 31000; run(600); OK(sees("Three"));
      swipe_by(-60); swipe_by(60); OK(ui_find_words_shown()); tap_text("FILTER"); answers(); OK(adding()); shot("own_words_add"); tap_text("BACK"); answers(); OK(ui_find_words_shown());      /* nothing is blocked */
      ui_set_lyrics(NULL, FIND_CANT); run(300); shot("own_words_next_none"); OK(!ui_find_words_shown());                                /* a song without any: the list has the room */
      for (int i = 0; i < 50; i++) snprintf(page + strlen(page), sizeof page - strlen(page), "Plain line %d\n", i); NEED(lyrics_parse(strdup(page), &l)); ui_set_lyrics(&l, FIND_CANT); run(300); shot("own_words_plain"); OK(ui_find_words_shown());
      s_ear = 1; tap(s_w - 30, s_h - 52 - 284 + 17); run(300); OK(!ui_find_words_shown() && s_ear == 1); s_ear = 0;                    /* closed by hand; the ear has nothing to do with it */
      tap(185, s_h - 26); run(300); OK(ui_find_words_shown()); tap(185, s_h - 26); run(300); OK(!ui_find_words_shown()); tap(185, s_h - 26); run(300);
      ui_set_play_state(TD_PLAY_STOPPED); run(200); OK(!ui_find_words_shown()); ui_set_lyrics(NULL, FIND_CANT); s_heard = 0; plays(s_first + 223, "Tune 223"); answers(); }

    /* ---- a piece of a path: typed, nothing to choose from and nothing to divide by */
    clear(); answers(); add("Track", NULL); OK(sees("BACK") && !sees("GROUP BY")); tap_text("BACK"); answers(); OK(adding() && !sees("CLOSE")); tap_text("Path"); answers(); OK(sees("Folders") && !sees("REMOVE")); tap_text("Folders"); answers(); shot("search_path"); OK(sees("REMOVE") && !sees("GROUP BY")); NEED(type_in(lv_screen_active(), "crew 0")); for (int i = 0; i < 40 && !sees("  Crew 05"); i++) { usleep(5000); run(60); } shot("search_path_typing"); OK(sees("Everything with \"crew 0\"") && sees("  Crew 00") && sees("  Crew 05") && !sees("  Crew 1"));
    NEED(type_in(lv_screen_active(), "5/")); for (int i = 0; i < 40 && (sees("  Crew 05") || !sees("  Record 1")); i++) { usleep(5000); run(60); } shot("search_path_folder"); OK(sees("  Record 10") && !sees("  Crew 0"));
    tap_text("  Record 10"); answers(); shot("search_path_picked"); OK(sees("Record 10/\"") && sees("Tune 060") && !sees("Tune 066")); clear(); answers(); add("Path", NULL); tap_text("Folders"); answers();
    NEED(type_in(lv_screen_active(), "crew 05/rec")); run(300); tap(435, s_h - 35); answers(); shot("search_path_typed"); OK(sees("Tune 060") && !sees("Tune 000"));
    tap_text("crew 05/rec"); answers(); shot("search_path_tapped"); OK(sees("REMOVE") && sees("AND ANOTHER") && !sees("Tune 060") && sees("crew 05/rec")); tap_text("CLOSE"); answers(); OK(sees("Tune 060"));      /* typed words: a tap is for them, it doesn't fold */
    tap_text("crew 05/rec"); answers(); shot("search_path_again"); OK(sees("crew 05/rec") && sees("REMOVE")); NEED(type_in(lv_screen_active(), "ord 11")); run(300); tap(435, s_h - 35); answers(); OK(sees("\"crew 05/record 11\"") && !sees("Tune 060") && sees("Tune 066"));

    /* the folders as a tree: one in the other, and a song in the last one */
    clear(); answers(); add("Path", NULL); answers(); run(300); shot("search_folders"); OK(sees("Folders") && sees("The folders that the files are in"));
    for (int i = 0; i < 6 && !sees("Record 00"); i++) { const char *next = sees("Crew 00") ? "Crew 00" : sees("Music") ? "Music" : "TapeDeck"; tap_heading(next); answers(); run(200); } shot("search_folders_open"); OK(sees("Crew 00") && sees("Record 00"));
    tap_heading("Record 00"); answers(); run(200); shot("search_folders_songs"); OK(sees("Tune 000") && !sees("Not in a folder"));

    /* an artist and one album: both headers are filters, and the album has a heading of its own */
    clear(); answers(); put_in("Artist"); tap_text("Artists"); run(200); type_in(lv_screen_active(), "crew 03"); answers(); tap_text("Crew 03"); answers();
    put_in("Album"); tap_text("Albums"); run(200); type_in(lv_screen_active(), "record 07"); answers(); tap_text("Record 07"); answers(); run(300); shot("search_artist_album"); OK(sees("Tune 042"));
    tap_heading("Record 07"); answers(); shot("search_artist_album_shut"); OK(!sees("Tune 042") && !sees("REMOVE") && seen("Record 07", 1, true)); tap_nth("Crew 03", 0); answers(); OK(sees("REMOVE") && sees(LV_SYMBOL_OK "  Crew 03")); tap_text("CLOSE"); answers(); OK(!sees("Tune 042"));
    { lv_refr_now(NULL); lv_area_t a; lv_obj_get_coords(seen("Record 07", 0, false), &a); tap(s_w - 32, a.y2); } answers(); shot("search_album_i"); OK(sees("Filter Albums by...")); tap_text("Filter Albums by..."); answers(); shot("search_album_change"); OK(sees("Every name with \"Record 07\" in it") && sees(LV_SYMBOL_OK "  Record 07")); tap_text("CLOSE"); answers();
    /* a file has one genre: another one can only be the other choice */
    clear(); answers(); put_in("Genre"); tap_text("Genres"); run(200); answers(); tap_text("Soul"); answers(); tap_nth("Soul", 0); answers(); shot("search_one_each"); OK(sees("OR ANOTHER") && !sees("AND ANOTHER")); tap_text("CLOSE"); answers();
    /* only one album is found, and the list is divided by album: its heading opens and closes, and doesn't become a filter */
    clear(); answers(); add("Path", NULL); tap_text("Folders"); answers(); NEED(type_in(lv_screen_active(), "record 10")); run(300); tap(435, s_h - 35); answers(); add("Album", NULL); shot("search_one_of"); OK(sees("Albums") && sees("Record 10") && sees("Tune 060"));
    tap_nth("Record 10", 0); answers(); shot("search_one_closed"); OK(sees("Albums") && sees("Record 10") && !sees("Tune 060") && !sees("REMOVE")); tap_nth("Record 10", 0); answers(); OK(sees("Albums") && sees("Tune 060"));

    /* a header that names nothing yet can go by its i, too */
    clear(); answers(); add("Album", NULL); { lv_refr_now(NULL); lv_area_t a; lv_obj_get_coords(seen("Albums", 0, false), &a); tap(s_w - 32, a.y2); } answers(); shot("search_blank_i"); OK(sees("Filter Albums by...") && sees("REMOVE")); tap_text("REMOVE"); answers(); OK(!sees("Albums") && sees("FILTER") && sees("Tune ")); tap_play(); answers(); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 260); tap_text("Songs"); answers(); OK(!sees("Tune 0")); tap_text("Songs"); answers(); OK(sees("Tune ")); add("Tempo", NULL);

    /* ---- the finer kinds are headings in the broad one, each with its icon, and the songs are in those */
    clear(); answers(); add("Mood", NULL); shot("search_broad"); OK(sees("Sad") && !sees(" | Sad"));
    tap_nth("Sad", 0); answers(); run(300); shot("search_finer"); OK(sees(" | Sad") && !seen("Dark", 1, true)); { lv_refr_now(NULL); lv_area_t a; lv_obj_get_coords(seen(" | Sad", 0, false), &a); tap(s_w - 71, a.y2); } answers(); shot("search_finest"); OK(sees("Tune "));

    /* ---- a closed album that is played opens, and the song is lit; closed by hand it stays closed, and its heading is lit, until the next song; how long a song is stands under its i */
    /* new firmware is put in while a PLAY waits for the songs of a heading that is closed: it is forgotten, whether it has been asked already or not */
    for (int ms = 50, late = 0; ms <= 170; ms += 20) {
        clear(); answers(); add("Album", NULL);
        lv_refr_now(NULL);
        lv_area_t a;
        lv_obj_get_coords(seen("Record 02", 0, false), &a);
        s_last = -1; down(36, a.y1 + 14); s_down = false; run(ms);
        if (!posted(TD_EVT_UI_PLAY_LIST)) { late++; ui_find_rest(true); answers(); ui_find_rest(false); answers(); OK(!posted(TD_EVT_UI_PLAY_LIST)); }
        if (ms == 170 && !AS_ON_A_BOARD) OK(late);           /* there the clock is slower than the search */
    }
    clear(); answers(); add("Album", NULL); { lv_refr_now(NULL); lv_area_t a; lv_obj_get_coords(seen("Record 02", 0, false), &a); tap(36, a.y1 + 14); } answers(); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 6);
    plays(s_first + 13, "Tune 013"); answers(); run(1500); shot("search_follow_closed"); OK(lit("Tune 013") && !lit("Record 02") && !lit("Record 01") && sees("Tune 012"));
    plays(s_first + 100, "Tune 100"); answers(); run(1500); shot("search_follow_opened"); OK(lit("Tune 100") && !lit("Record 16") && !lit("Record 02"));
    { lv_refr_now(NULL); lv_area_t a; lv_obj_get_coords(seen("Tune 100", 0, false), &a); tap(s_w - 32, a.y1 + 10); } answers(); shot("search_song_i"); OK(sees("  -  Length: 0:20"));
    swipe_by(300); run(1000); tap_nth("Record 16", 0); answers(); run(1500); OK(lit("Record 16") && !seen("Tune 100", 1, true));
    ui_set_play_pos(5000); run(200); shot("search_progress_closed"); { const int32_t w = played("Record 16"); OK(w > 90 && w < 130); }        /* the closed heading that stands for it shows it, too */
    ui_set_play_pos(15000); run(200); { const int32_t w = played("Record 16"); OK(w > 300 && w < 370); } ui_set_play_pos(0);

    /* ---- the background of a song goes as far as it has played */
    tap_nth("Record 16", 0); answers(); plays(s_first + 100, "Tune 100"); ui_set_play_pos(5000); run(200); shot("search_progress"); { const int32_t w = played("Tune 100"); OK(w > 90 && w < 130); }
    ui_set_play_pos(15000); run(200); { const int32_t w = played("Tune 100"); OK(w > 300 && w < 370); } ui_set_play_pos(0); run(200); { const int32_t w = played("Tune 100"); OK(w > 0 && w < 12); }

    /* ---- while nothing plays the button beside NEW is an ear; what it hears is shown: its headings open, and once it is known where in it the room is, so is that */
    { extern int s_ear, s_left_is; extern uint32_t s_left_n; extern int s_left_sure; clear(); answers(); add("Genre", NULL); add("Album", NULL); OK(!seen("Tune 030", 0, true) && !s_ear);
      ui_set_play_state(TD_PLAY_PAUSED); run(100); shot("search_ear"); OK(!sees(LV_SYMBOL_GPS)); tap(396, 24); run(200); answers(); shot("search_ear_on"); OK(s_ear == 1 && sees("Searching ") && sees("All your songs") && sees("All your songs") && sees("Albums") && !sees("Genres")); tap(396, 24); run(200); OK(!s_ear && !sees("Searching")); tap(396, 24); run(200); OK(s_ear == 1);
      /* how far the search is, until one is named: the bar grows as fewer are left, and doesn't go back when it looks again */
      #define FAR() ({ lv_refr_now(NULL); lv_obj_t *t_ = seen("Searching ", 0, true); NEED(t_); lv_obj_get_width(lv_obj_get_child(lv_obj_get_child(lv_obj_get_parent(t_), 1), 0)); })
      OK(sees("audio...") && FAR() < 12); s_left_is = 1; s_left_n = 39131; run(600); OK(FAR() < 12); s_left_n = 1000; run(1500); shot("search_ear_left"); const int32_t part = FAR(); OK(part > 70 && part < 130);
      s_left_n = 30000; run(500); OK(FAR() == part); s_left_is = 2; s_left_sure = 10; run(2000); const int32_t few = FAR(); OK(few > 260 && few < 300); s_left_sure = 80; run(2000); shot("search_ear_few"); OK(FAR() > 380);
      s_left_is = 0; run(1000); OK(FAR() > 380); s_left_is = 1; s_left_n = 39131; run(1000); OK(FAR() > 380); s_left_is = 2; s_left_sure = 10; run(2000); OK(FAR() == few);      /* the next search goes on from there; less sure, and it goes back */
      s_left_is = 0; run(6000); OK(FAR() < 12); s_left_is = 2; run(1000);
      ui_set_nearby("Tune 030", "Crew 02", s_first + 30); run(450); shot("search_ear_wiggles"); OK(!sees("Searching")); for (int i = 0; i < 4; i++) answers(); run(1500); shot("search_heard"); OK(seen("Tune 030", 0, true) && lit("Tune 030") && played("Tune 030") < 12 && !lit("Tune 100"));
      /* the light of the disk: over the end of a long title, only while the card takes its time */
      OK(!drive(lv_screen_active())); s_waits = true; run(100); shot("search_disk"); OK(drive(lv_screen_active())); s_waits = false; run(100); OK(!drive(lv_screen_active()));
      ui_set_nearby_places((uint32_t[]){ 4000, 9000, 16000 }, 3, 2500); run(300); shot("search_heard_places"); OK(played("Tune 030") == 0 && lit("Tune 030"));
      ui_set_nearby_places((uint32_t[]){ 6000, 11000 }, 2, 4500); run(300); shot("search_heard_places2");
      ui_set_nearby_at(10000); run(200); { const int32_t w = played("Tune 030"); OK(w > 200 && w < 260); } run(3000); shot("search_heard_at"); { const int32_t w = played("Tune 030"); OK(w > 265 && w < 330); }
      /* it was the wrong place after all: again all where it may be, and then the right one */
      ui_set_nearby_places((uint32_t[]){ 2000, 15000 }, 2, 9000); run(300); OK(played("Tune 030") == 0 && lit("Tune 030")); ui_set_nearby_at(15500); run(3000); { const int32_t w = played("Tune 030"); OK(w > 385); }
      ui_set_nearby(NULL, "", LIB_NONE); run(1000); shot("search_heard_over"); OK(lit("Tune 030") && played("Tune 030") > 420);      /* over: it stays, and is full */
      /* a search that doesn't have it: then all songs by album. And when something plays again it is the arrow, for that song */
      clear(); answers(); add("Track", NULL); NEED(type_in(lv_screen_active(), "tune 00")); run(300); tap(435, s_h - 35); answers(); ui_set_nearby("Tune 200", "Crew 16", s_first + 200); for (int i = 0; i < 4; i++) answers(); run(1500); shot("search_heard_all"); OK(!sees("tune 00") && lit("Tune 200") && !lit("Tune 030"));
      s_ear = 2; run(200); OK(sees("The microphone is silent"));
      /* PLAY goes on with the song that was paused. Started in this list it comes into view again, though that was scrolled meanwhile */
      s_ear = 0; ui_set_play_state(TD_PLAY_PLAYING); tap_play(); answers(); plays(s_first + 100, "Tune 100"); answers(); run(1500); OK(lit("Tune 100")); ui_set_play_state(TD_PLAY_PAUSED); run(100); tap(396, 24); run(200); OK(s_ear == 1);
      for (int i = 0; i < 30; i++) swipe_by(260); run(1500); OK(!seen("Tune 100", 1, true)); s_ear = 0; ui_set_play_state(TD_PLAY_PLAYING); for (int i = 0; i < 4; i++) answers(); run(1500); shot("search_ear_play"); OK(lit("Tune 100") && seen("Tune 100", 1, true));
      /* started in another search: this list stays as it is, and the arrow is gray; as soon as nothing plays, the ear is there, and works */
      clear(); answers(); add("Tempo", NULL); tap_play(); answers(); plays(s_first + 101, "Tune 101"); answers(); ui_set_play_state(TD_PLAY_PAUSED); run(100); tap(396, 24); run(200); answers(); OK(s_ear == 1 && sees("Albums")); s_ear = 0; ui_set_play_state(TD_PLAY_PLAYING); for (int i = 0; i < 4; i++) answers(); run(1500); OK(!seen("Tune 101", 1, true) && sees(LV_SYMBOL_GPS));
      for (int i = 0; i < 2; i++) { tap(396, 24); run(200); OK(!s_ear); ui_set_play_state(i ? TD_PLAY_STOPPED : TD_PLAY_PAUSED); run(200); OK(!sees(LV_SYMBOL_GPS)); if (!i) shot("search_ear_again"); tap(396, 24); run(200); OK(s_ear == 1); tap(396, 24); run(200); OK(!s_ear); ui_set_play_state(TD_PLAY_PLAYING); run(200); OK(sees(LV_SYMBOL_GPS)); }
      plays(s_first + 13, "Tune 013"); answers(); OK(sees(LV_SYMBOL_GPS) && !lit("Tune 200")); ui_set_nearby(NULL, "", LIB_NONE); run(6000); add("Tempo", NULL); }

    clear(); answers(); add("Newest first", NULL); shot("search_added"); OK(sees("Newest first") && sees("Tune"));

    /* ---- it goes along with what plays: in an open list from song to song; not after a finger has moved what plays out of view; its button leads back */
    tap_play(); answers(); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 260);
    plays(s_first + 100, "Tune 100"); answers(); run(1500); shot("search_follow"); OK(seen("Tune 100", 1, true));
    plays(s_first + 20, "Tune 020"); answers(); run(1500); shot("search_follow2"); OK(seen("Tune 020", 1, true));
    swipe_by(-60); run(1500); OK(seen("Tune 020", 1, true)); plays(s_first + 100, "Tune 100"); answers(); run(1500); OK(seen("Tune 100", 1, true));       /* moved, but still in view */
    plays(s_first + 20, "Tune 020"); answers(); run(1500); OK(seen("Tune 020", 1, true));
    swipe_by(-250); swipe_by(-250); swipe_by(-250); run(1500); plays(s_first + 21, "Tune 021"); run(1500); shot("search_follow3"); OK(!seen("Tune 021", 1, true));
    /* with other filters it brings those back that it plays from, and what plays into view */
    { const lv_color_t was = lv_obj_get_style_text_color(seen(LV_SYMBOL_GPS, 0, false), 0);
      clear(); answers(); add("Tempo", NULL); shot("search_follow_other"); OK(lv_color_eq(lv_obj_get_style_text_color(seen(LV_SYMBOL_GPS, 0, false), 0), was) && !seen("Tune 021", 1, true)); tap_text(LV_SYMBOL_GPS); answers(); run(1500); shot("search_follow_back"); OK(!sees("Tempo") && seen("Tune 021", 1, true)); }
    /* a song that stands under several headings is followed in the one it was started in, though it is under a closed one over that, too */
    { finder_t *fi = finder_open(TD_ROOT); NEED(fi); uint32_t hn, m, other, x = LIB_NONE, y = LIB_NONE; find_head_t *h = finder_heads(fi, NULL, 0, FK_GROUP, &hn); NEED(h); uint32_t b = 1, a = 0;
      for (; b < hn && b < 7 && x == LIB_NONE; b++) { uint32_t *id = finder_songs(fi, &h[b].term, 1, &m); NEED(id);
        for (a = 0; m > 2 && !h[b].term.other && a < b && x == LIB_NONE; a++) { uint32_t *up = finder_songs(fi, &h[a].term, 1, &other); for (uint32_t i = 0; up && i < other; i++) if (up[i] == id[0]) { x = id[0]; y = id[1]; } free(up); if (x != LIB_NONE) break; }
        free(id); if (x != LIB_NONE) break; }
      NEED(x != LIB_NONE); char tx[LIB_TITLE_MAX], ty[LIB_TITLE_MAX]; library_title(x, tx); library_title(y, ty); printf("find: %s is under %s and %s\n", tx, h[a].term.text, h[b].term.text);
      clear(); answers(); add("Sound group", NULL); tap_heading(h[b].term.text); answers(); tap_text(tx); answers(); OK(posted(TD_EVT_UI_PLAY_LIST) && l->first == x && l->n == h[b].songs);
      plays(x, tx); answers(); run(1500); shot("search_follow_here"); OK(lit(tx) && !lit(h[a].term.text) && !lit(h[b].term.text)); plays(y, ty); answers(); run(1500); OK(lit(ty) && !lit(tx) && !lit(h[a].term.text));
      tap_heading(h[b].term.text); answers(); run(1500); OK(lit(h[b].term.text) && !lit(h[a].term.text));      /* closed, it stands for it */
      finder_heads_free(h, hn); finder_close(fi); }
    plays(s_first + 21, "Tune 021"); answers();

    /* ---- the parts of the song that plays go along sideways, unless it was switched off; the button for how deep goes round */
    clear(); answers(); add("Order by plays", NULL); OK(!box("B", false));
    for (int i = 0; i < 3; i++) { tap(396, 24); answers(); OK(sees("Tune") && !box("B", false)); }      /* songs are as deep as it goes */
    tap_play(); answers(); plays(s_first + 251, "Tune 251"); ui_set_play_pos(100); answers(); run(1500);
    OK(seen("Tune 251", 1, true)); tap_i("Tune 251"); answers(); run(1500); OK(beside("Tune 251", "A") && !beside("Tune 251", "P")); shot("search_parts_first");
    ui_set_play_pos(19500); run(1500); shot("search_parts_last"); OK(beside("Tune 251", "P") && !beside("Tune 251", "A"));
    ui_set_play_pos(100); run(1500); OK(beside("Tune 251", "A"));
    tap(396, 24); run(300); ui_set_play_pos(19500); run(1500); shot("search_parts_stay"); OK(beside("Tune 251", "A") && !beside("Tune 251", "P"));             /* it doesn't follow now */
    tap(396, 24); run(1500); OK(beside("Tune 251", "P"));
    /* closing and opening the parts of what plays doesn't end that */
    { lv_area_t w = { 0 }; lv_obj_t *o; for (int i = 0; (o = seen("Tune 251", i, true)); i++) { lv_obj_get_coords(o, &w); if (w.y2 < s_h - 60) break; } NEED(o); const int y = w.y1 + 18; tap(s_w - 32, y); answers(); run(300); OK(!beside("Tune 251", "P")); tap(s_w - 32, y); answers(); run(1500); }
    OK(beside("Tune 251", "P") && !beside("Tune 251", "A")); ui_set_play_pos(100); run(1500); OK(beside("Tune 251", "A") && !beside("Tune 251", "P")); shot("search_parts_reopened");

    /* ---- in the bar with the player a long name goes by, after a while, and stands still again at its beginning; a short one stays */
    { const char *const name = "Tune 251 (The Long Way Home Through the Hills Extended Night Version)"; plays(s_first + 251, name); lv_obj_t *l = seen(name, 0, true); NEED(l);
      const int32_t *const x = &((lv_label_t *)l)->offset.x; run(1000); shot("search_crawl0"); OK(*x == 0); int32_t far = 0;
      for (int i = 0; i < 4; i++) { run(1000); if (*x < far) far = *x; } shot("search_crawl"); OK(far < -40);
      int still = 0; for (int32_t i = 0, was = 0; i < 300; i++) { run(100); still = *x == was ? still + 1 : 0; was = *x; if (still > 20) break; } shot("search_crawl_again"); OK(still > 20);
      plays(s_first + 251, "Tune 251"); run(4000); OK(*x == 0); }

    /* ---- a saved one is deleted after a question */
    fresh(); tap_text("SAVED"); tap_text(LV_SYMBOL_CLOSE); OK(sees("Delete this search?")); tap_text("KEEP"); OK(sees("Bells")); tap_text(LV_SYMBOL_CLOSE); tap_text("DELETE"); run(200); OK(!sees("Bells") && !sees("SAVED")); free(filters_all(&n)); OK(!n);

    /* ---- what is there when the deck goes off */
    add("Artist", NULL); tap_text("Crew 03"); answers(); run(300); shot("search_before"); tap_parts(); answers(); shot("search_before2");

    tap(332, 24); OK(posted(TD_EVT_UI_DECK)); ui_show_deck_anim(); run(500); shot("search_left"); OK(s_w == 480 && sees("LIBRARY"));
    ui_show_find(); run(400); ui_flash("3 songs added"); run(200); shot("search_note"); OK(sees("3 songs added")); run(6000); OK(!sees("3 songs added"));
    /* ---- what goes on for long stays on the screen, on both pages, under what passes by */
    ui_progress("Import: 123 new, 4567 here already, 8 to retry", "Import: 1234 new songs", halt); run(7000); shot("search_import"); OK(sees("Import: 123 new, 4567 here already, 8 to retry"));
    ui_flash("3 songs added"); run(200); shot("search_import_note"); OK(sees("3 songs added") && sees("8 to retry")); run(6000); OK(!sees("3 songs added") && sees("8 to retry"));
    ui_show_deck_anim(); run(500); shot("deck_import"); OK(sees("Import: 1234 new songs") && !sees("STEREO"));
    tap_nth(LV_SYMBOL_CLOSE, 0); run(100); OK(s_halts == 1); ui_progress(NULL, NULL, NULL); run(300); OK(sees("STEREO CASSETTE DECK")); ui_show_find(); run(400); shot("search_import_over"); OK(!sees("to retry"));
    if (done("find")) return 1;
    run(500); fflush(NULL);
    execv(v_[0], (char *[]){ v_[0], "again", NULL });
    return 1;
}
