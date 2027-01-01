/* Recording from a phone: the list that comes up from the player, its + for a new phone */
#include "pages.h"
#include "lib/fits.h"
#include "ui/ui_find.h"
#include "ui/ui_taping.h"
#include "lib/sounds.h"
#include "songparts/record.h"
#include "soundcategories/tags.h"
#include <sys/stat.h>
#include <unistd.h>

static bool pairs(td_pair_t how) { const bool y = s_last == TD_EVT_UI_PAIR && *WITH(uint8_t) == how; s_last = -1; return y; }
static void menu(void) { const int32_t h = lv_display_get_vertical_resolution(NULL); tap(300, h - 26); run(400); NEED(sees("Internal Speaker") || sees("This device")); }

static void songs(void) { for (int i = 0; i < 20; i++) { run(50); usleep(3000); } }     /* they are looked up by a real thread */
static lv_area_t at(const char *t) { lv_refr_now(NULL); lv_obj_t *o = seen(t, 0, true); if (!o) { printf("FAIL: \"%s\" is not there\n", t); shot("fail"); } NEED(o); lv_area_t a; lv_obj_get_coords(o, &a); return a; }

static void listened(uint32_t id)            /* what another deck found: two sections that sound different */
{
    static float x[2][SONGPARTS_SOUND];
    for (int k = 0; k < 2; k++) for (int d = 0; d < SONGPARTS_SOUND; d++) x[k][d] = (d + k) % 2 ? .04f : -.04f;
    const songparts_part_t p[2] = { { .from = 0, .to = 10 }, { .from = 10, .to = 20, .letter = 1 } };
    size_t n;
    mkdir(TD_ROOT "/Tables", 0777); NEED(sounds_open(TD_ROOT));
    uint8_t *r = songparts_record_make(TAG_MODEL, p, (int[]){ 0, 1 }, 2, x[0], 2, &n);
    NEED(r && sounds_add(library_song_key(id), 20000, TAG_MODEL, r, n));
    free(r);
}
static bool label_is(lv_obj_t *o, const char *t)
{
    if (lv_obj_check_type(o, &lv_label_class) && !strcmp(lv_label_get_text(o), t) && lv_obj_is_visible(o)) return true;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) if (label_is(lv_obj_get_child(o, (int32_t)i), t)) return true;
    return false;
}
static bool shows(const char *t) { lv_refr_now(NULL); return label_is(lv_screen_active(), t); }      /* these words, and no others with them */

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    start();
    ui_show_find(); songs();
    s_cfg.rec_source = REC_SRC_PHONE; s_cfg.output = OUT_BOARD;

    /* a phone is known: the row calls it. Nothing else is asked for meanwhile */
    s_known[0] = (known_t){ .bda = { 1 }, .kind = KNOWN_PHONE, .name = "My phone" }; s_nknown = 1;
    menu(); shot("phone_menu"); OK(sees("My phone"));
    tap_text("My phone"); OK(s_last == TD_EVT_KEY); s_last = -1; s_state = DECK_REC_STANDBY; run(800); OK(quiet() && ui_taping_shown() && !ui_taping_waits() && sees("Calling your phone")); shot("phone_calling");
    ui_set_source("My phone"); run(600); OK(quiet() && sees("My phone is connected") && !ui_taping_waits()); shot("phone_connected"); ui_taping_show(NULL); run(300);

    /* the +, although it is connected: the deck hangs up on it, and says what to do */
    menu(); { const lv_area_t a = at("My phone"); tap(164 + 300 - 34, (a.y1 + a.y2) / 2); } OK(pairs(PAIR_NEW) && ui_taping_waits() && sees("Pair a new phone") && sees("choose \"Tape Deck")); shot("phone_pairing");
    ui_set_source(NULL); ui_set_pairing(true); run(9000); OK(quiet() && ui_taping_waits() && sees("Pair a new phone"));
    ui_set_pairing(false); run(700); OK(pairs(PAIR_OPEN)); ui_set_pairing(true);         /* two minutes are over, and it still waits */
    ui_set_source("New phone"); ui_set_pairing(false); run(900); OK(quiet() && !ui_taping_waits() && sees("New phone is connected"));
    ui_set_source(NULL); run(3500); OK(pairs(PAIR_OPEN) && sees("Waiting for a phone")); ui_set_pairing(true); run(4000); OK(quiet());      /* it leaves */
    ui_set_pairing(false); ui_taping_show(NULL); s_state = DECK_STOPPED; run(300);

    /* the one that was called doesn't answer: any phone may, once the deck listens */
    menu(); tap_text("My phone"); s_state = DECK_REC_STANDBY; s_last = -1; run(7000); OK(quiet()); run(2000); OK(pairs(PAIR_OPEN) && sees("Waiting for a phone") && sees("choose \"Tape Deck")); shot("phone_waiting");
    ui_taping_show(NULL); s_state = DECK_STOPPED; run(300);

    /* a board has no ear: the key for what plays is there while it is paused, too, and leads to it from another search */
    fits_init(TD_ROOT);                      /* the search for songs has waited for this */
    { lib_track_t *l = malloc(sizeof *l); NEED(l && library_get(1, l)); td_now_playing_t np = { .id = 1, .duration_ms = 20000 }; snprintf(np.title, sizeof np.title, "%s", l->title); ui_set_now_playing(&np); state(DECK_PAUSED, TD_PLAY_PAUSED); run(500);
      tap_text("FILTER"); tap_text("Artist"); songs(); run(500); OK(sees(LV_SYMBOL_GPS) && !seen(l->title, 1, true)); shot("phone_follow_paused"); tap_text(LV_SYMBOL_GPS); for (int i = 0; i < 6; i++) songs(); run(1500); shot("phone_follow_there"); OK(seen(l->title, 1, true)); free(l); }
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(300); OK(sees(LV_SYMBOL_GPS)); tap_text(LV_SYMBOL_GPS); run(300);

    /* the recording is over: the latest albums, and the last song comes in when it is saved. Without any sound the list stays */
    tap_text("FILTER"); tap_text("Everything"); songs(); run(500);
    menu(); tap_text("My phone"); s_state = DECK_REC_STANDBY; ui_set_source("My phone"); run(600); s_state = DECK_STOPPED; run(600); OK(!ui_taping_shown() && !sees("Newest first"));
    menu(); tap_text("My phone"); s_state = DECK_REC_STANDBY; run(600); s_state = DECK_RECORDING; run(900); OK(ui_taping_shown() && sees("RECORDING")); shot("phone_records"); state(DECK_RECORDING, TD_PLAY_STOPPED); ui_phone_rests(true); run(600); OK(sees("PAUSED") && !sees("RECORDING")); shot("phone_rests"); ui_phone_rests(false); run(600); OK(sees("RECORDING")); state(DECK_STOPPED, TD_PLAY_STOPPED); s_state = DECK_RECORDING; s_last = -1; tap(s_w - 48, 24); OK(posted(TD_EVT_KEY) && !ui_taping_shown()); s_state = DECK_STOPPED;
    for (int i = 0; i < 6; i++) songs(); shot("phone_newest"); OK(sees("Newest first") && sees("Albums") && sees("Echo Park") && !sees("Fresh Tape"));
    { const uint32_t id = put("Recorded/Fresh Tape", "New One", "Somebody", "Fresh Tape", "Pop", 20, false, "ocean"); listened(id); ui_library_changed(); for (int i = 0; i < 6; i++) songs(); shot("phone_newest_saved"); OK(sees("Fresh Tape") && at("Fresh Tape").y1 < at("Echo Park").y1); }
    /* another deck has listened to it: similar songs, and what it sounds like, but nothing of its sections */
    tap_text("Fresh Tape"); for (int i = 0; i < 4; i++) songs();
    { const lv_area_t a = at("New One"); tap(s_w - 34, a.y1 + 20); } for (int i = 0; i < 6; i++) songs(); run(500); shot("phone_song");
    OK(sees("Album: Fresh Tape") && sees("SIMILAR") && !shows("A") && !sees("parts") && !sees("Looking"));
    return done("phone");
}
