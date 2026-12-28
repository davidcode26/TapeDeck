/* The calendar and the diary beside it, and setting the clock. */
#include "pages.h"
#include "ui/ui_history.h"

/* listened to from start to end, or recorded, beginning at t */
static void heard(time_t t, const lib_track_t *k)
{
    hist_test_now = t;
    history_play_start(k->title, k->artist, k->album, k->path, k->duration_ms);
    for (uint32_t ms = 1000; ms < k->duration_ms; ms += 1000) history_play_pos(ms);
    hist_test_now = t + k->duration_ms / 1000;
    history_play_end();
}

static int by_pos(const void *a, const void *b) { return (int)library_pos_of(*(const uint32_t *)a) - (int)library_pos_of(*(const uint32_t *)b); }

static bool first_of(const char *a, const char *b)
{
    lv_obj_t *x = seen(a, 0, false), *y = seen(b, 0, false);
    lv_area_t p, q;
    if (!x || !y) return false;
    lv_obj_get_coords(x, &p); lv_obj_get_coords(y, &q);
    return p.y1 < q.y1;
}

/* songs of another Tape Deck: their files are there, only their IDs say what they are here */
static const char *const FAR[] = { "3f5fc00f-76c8-5b15-b434-eab50058e170", "3f5fc00f-76c8-5b15-b434-eab50058e171", "3f5fc00f-76c8-5b15-b434-eab50058e172" };
static void far_ids(const char *path, char *track, char *file)
{
    const char *n = strstr(path, "far");
    *file = 0;
    if (n && n[3] >= '0' && n[3] < '3') strcpy(track, FAR[n[3] - '0']); else *track = 0;
}

int main(void)
{
    start();
    lib_track_t k[4], gone = { .title = "Lost Tape", .artist = "Nobody", .path = "/gone.mp3", .duration_ms = 200000 };
    for (uint32_t i = 0; i < 4; i++) NEED(library_at(i, &k[i]));
    const time_t day = NOON - 12 * 3600;                             /* December 22 */
    for (int d = 60; d >= 0; d -= 3) for (int i = 0; i < 1 + d % 4; i++) heard(day - d * 86400 + (8 + i) * 3600, &k[(d + i) % 4]);
    heard(day + 9 * 3600, &k[1]); heard(day + 10 * 3600, &gone);
    hist_test_now = day + 11 * 3600;
    history_recorded(k[2].title, k[2].artist, k[2].album, k[2].path, 200000, 0);
    hist_test_now = NOON;

    ui_show_history(); run(500); shot("hist_today"); OK(sees("DECK") && !sees("LIBRARY"));
    OK(sees("December") && sees("Tuesday, December 22") && sees("of music this month"));
    OK(sees(k[1].title) && sees("Lost Tape") && sees("REC"));
    const td_list_req_t *l = WITH(td_list_req_t);
    s_last = -1;
    /* today begins with the last one; RECENT turns it round. Another day begins with its first */
    OK(sees("RECENT") && first_of("11:00 AM", "9:03 AM"));
    tap_text("RECENT"); shot("hist_morning_first"); OK(quiet() && first_of("9:03 AM", "11:00 AM"));
    tap_text("RECENT"); OK(first_of("11:00 AM", "9:03 AM"));
    tap_text(LV_SYMBOL_PLAY "  DAY"); OK(posted(TD_EVT_UI_PLAY_LIST) && l->first == LIB_NONE && l->n == 3);       /* without the one that is gone */
    tap_text(k[1].title); OK(posted(TD_EVT_UI_PLAY_LIST) && l->first == k[1].id);
    tap_text("Lost Tape"); OK(quiet());
    tap_text("DECK"); OK(posted(TD_EVT_UI_DECK));
    ui_show_find(); run(500); ui_show_history(); run(500); shot("hist_from_search"); OK(!sees("DECK") && sees("LIBRARY"));      /* back to where it was opened */
    tap_text("LIBRARY"); OK(posted(TD_EVT_UI_FIND));
    s_state = DECK_RECORDING; tap_text("LIBRARY"); OK(posted(TD_EVT_UI_DECK)); s_state = DECK_STOPPED;
    ui_show_deck(); run(500); ui_show_history(); run(500); OK(sees("DECK") && !sees("LIBRARY"));
    ui_history_mark_playing(k[1].id); run(200); shot("hist_playing"); OK(sees(k[1].title) && sees("December"));
    ui_history_mark_playing(LIB_NONE);

    /* what is on now is today's last line before it is written down; a tap goes to the deck */
    td_now_playing_t np = { .id = k[0].id, .duration_ms = 200000 };
    snprintf(np.title, sizeof np.title, "%s", "Just Now"); snprintf(np.artist, sizeof np.artist, "%s", "Somebody");
    ui_set_now_playing(&np); run(300); shot("hist_now");
    OK(sees("Just Now") && sees("Playing now  \xE2\x80\xA2  Somebody") && sees("12:00 PM") && first_of("Just Now", "11:00 AM") && sees("Lost Tape"));
    s_last = -1; tap_text("Just Now"); OK(posted(TD_EVT_UI_DECK));
    tap_text("RECENT"); OK(first_of("11:00 AM", "Just Now")); tap_text("RECENT"); OK(first_of("Just Now", "11:00 AM"));
    tap_nth(LV_SYMBOL_LEFT, 0); run(300); OK(!sees("Just Now")); tap_text(LV_SYMBOL_RIGHT); run(300); OK(sees("Just Now"));
    s_cfg.history = false; ui_settings_changed(); run(300); OK(!sees("Just Now")); s_cfg.history = true; ui_settings_changed(); run(300); OK(sees("Just Now"));
    ui_set_nearby(NULL, "", LIB_NONE); run(100); OK(sees("Just Now"));            /* that is something else */
    ui_set_play_state(TD_PLAY_STOPPED); run(300); OK(!sees("Just Now") && sees("11:00 AM"));
    ui_set_nearby("From the Kitchen", "Someone", k[2].id); run(300); shot("hist_now_nearby");
    OK(sees("From the Kitchen") && sees("Nearby now  \xE2\x80\xA2  Someone"));
    s_last = -1; tap_text("From the Kitchen"); OK(posted(TD_EVT_UI_PLAY_TRACK) && *WITH(uint32_t) == k[2].id);
    ui_set_play_state(TD_PLAY_STOPPED); run(100); OK(sees("From the Kitchen"));
    ui_set_nearby(NULL, "", LIB_NONE); run(300); OK(!sees("From the Kitchen"));

    tap_text("RECENT"); OK(first_of("9:03 AM", "11:00 AM"));
    tap_nth(LV_SYMBOL_LEFT, 0); run(300); shot("hist_november");     /* DECK has a cassette, no arrow */
    OK(sees("November") && !sees("December"));
    tap_text(LV_SYMBOL_RIGHT); run(300); OK(first_of("11:00 AM", "9:03 AM"));       /* only that day was turned round */
    tap_nth(LV_SYMBOL_LEFT, 0); run(300);
    tap_text(LV_SYMBOL_RIGHT); run(300); OK(sees("December"));

    s_last = -1;
    tap_text("WRITING: ON"); OK(posted(TD_EVT_UI_SETTING) && WITH(td_setting_change_t)->which == TD_SET_HISTORY && !WITH(td_setting_change_t)->value);
    s_cfg.history = false; ui_settings_changed(); run(300); OK(sees("WRITING: OFF"));
    s_cfg.history = true; ui_settings_changed(); run(300);

    /* streamed and not recorded: the radio's songs are written down but can't be played again; a server's can, while it is connected */
    OK(history_clear());
    const lib_track_t radio = { .title = "Off the Air", .artist = "WNYC-FM 93.9", .duration_ms = 200000 };
    const lib_track_t served = { .path = LIB_SERVED "7/42", .title = "From the Cellar", .artist = "The House Server", .album = "Shelf", .duration_ms = 200000, .served = true, .mtime = 77 };
    library_serve_begin(); OK(library_serve(&served, 1) == 1); library_serve_end();
    const uint32_t id = library_find(served.path);
    heard(day + 9 * 3600, &radio); heard(day + 10 * 3600, &served);
    hist_test_now = NOON;
    ui_show_history(); run(300); shot("hist_streamed");
    OK(sees("Off the Air") && sees("From the Cellar"));
    s_last = -1;
    tap_text("Off the Air"); OK(quiet());
    ui_show_history(); run(300);
    tap_text(LV_SYMBOL_PLAY "  DAY"); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 1 && l->ids[0] == id && id != LIB_NONE);
    /* one of another Tape Deck, which goes away meanwhile */
    extern _Bool s_reach;
    const lib_track_t lent = { .path = LIB_LENT "3f5fc00f-76c8-5b15-b434-eab50058e178", .title = "From the Phone", .artist = "Somebody Else", .album = "Far", .duration_ms = 200000, .served = true, .mtime = 1 };
    library_lend_begin(); OK(library_serve(&lent, 1) == 1); library_lend_end();
    heard(day + 11 * 3600, &lent); ui_library_changed(); ui_show_history(); run(300); shot("hist_lent"); OK(sees("From the Phone"));
    s_reach = false; ui_library_changed(); run(300); shot("hist_lent_away"); s_reach = true;
    library_lend_begin(); library_lend_end();
    library_unserve(); ui_library_changed(); ui_show_history(); run(300); shot("hist_unserved");
    OK(sees("From the Cellar"));
    tap_text(LV_SYMBOL_PLAY "  DAY"); shot("hist_not_here"); OK(quiet() && sees("None are in the library now"));

    /* the radio, recorded: one line that was heard and recorded, and the day plays the recording */
    const uint32_t taped = put("WNYC-FM 93.9/2026-12-22", "On the Tape", "WNYC-FM 93.9", "WNYC-FM 93.9", "Radio", 200, false, NULL);
    const lib_track_t live = { .title = "On the Tape", .artist = "WNYC-FM 93.9", .album = "WNYC-FM 93.9", .duration_ms = 200000 };
    ui_library_changed();
    heard(day + 11 * 3600, &live);
    history_recorded(live.title, live.artist, live.album, library_path(taped, (char[LIB_PATH_MAX]){ 0 }), 200000, 200000);
    hist_test_now = NOON;
    ui_show_history(); run(300); shot("hist_radio_taped");
    OK(sees("On the Tape") && !seen("On the Tape", 1, true) && sees("REC") && sees("4 songs, 13 min") && sees("1 recorded"));
    tap_text(LV_SYMBOL_PLAY "  DAY"); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 1 && l->ids[0] == taped);

    /* new on the card: a playlist on one line, a song alone on its own; not part of the day's music, but a tap plays them */
    hist_test_now = day + 11 * 3600 + 1800;
    for (int i = 0; i < 3; i++) history_added(k[i].title, k[i].artist, k[i].album, k[i].path, k[i].duration_ms, "Road Trip");
    history_added(gone.title, gone.artist, "", gone.path, gone.duration_ms, "Road Trip");
    hist_test_now += 60;
    history_added(k[3].title, k[3].artist, k[3].album, k[3].path, k[3].duration_ms, "");
    ui_show_history(); run(300); shot("hist_added");
    OK(sees("Road Trip") && sees("4 songs") && sees("ADDED") && sees("1 rec") && sees("5 added") && sees(k[3].title) && sees("4 songs, 13 min"));
    s_last = -1;
    tap_text("Road Trip"); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 3 && l->ids[0] == k[0].id && l->ids[2] == k[2].id && l->first == LIB_NONE);
    tap_text(k[3].title); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 1 && l->ids[0] == k[3].id);
    tap_text(LV_SYMBOL_PLAY "  DAY"); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 1 && l->ids[0] == taped);
    OK(history_clear());
    hist_test_now = NOON;
    history_added(k[0].title, k[0].artist, k[0].album, k[0].path, k[0].duration_ms, "Road Trip");
    history_added(k[1].title, k[0].artist, k[1].album, k[1].path, k[1].duration_ms, "Road Trip");
    /* an album whose files were found in any order plays in its own; a song of it that was played that day goes on with it */
    uint32_t al[3];
    static const char *const names[] = { "Side One", "Side Two", "Side Three" };
    for (int i = 0; i < 3; i++) al[i] = put("Zed/Sides", names[i], "Zed", "Sides", "Rock", 200, false, NULL);
    ui_library_changed();
    qsort(al, 3, sizeof *al, by_pos);
    lib_track_t s[3]; for (int i = 0; i < 3; i++) NEED(library_get(al[i], &s[i]));
    for (int i = 2; i >= 0; i--) history_added(s[i].title, s[i].artist, s[i].album, s[i].path, s[i].duration_ms, "Sides");
    heard(NOON + 600, &s[1]); hist_test_now = NOON + 3600;
    ui_show_history(); run(300); shot("hist_album"); s_last = -1;
    tap_text("Sides"); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 3 && l->first == LIB_NONE && l->ids[0] == al[0] && l->ids[1] == al[1] && l->ids[2] == al[2]);
    tap_text(s[1].title); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 3 && l->first == al[1] && l->ids[2] == al[2]);
    /* an album and a playlist that were added on another Tape Deck play from there; the album once each, though there are two copies there */
    OK(history_clear());
    hist_test_now = NOON;
    lib_track_t f[3] = { 0 };
    for (int i = 0; i < 3; i++) {
        snprintf(f[i].path, sizeof f[i].path, LIB_LENT "%s", FAR[i]); snprintf(f[i].title, sizeof f[i].title, "Far %d", i); strcpy(f[i].artist, "Away"); strcpy(f[i].album, "Distance");
        f[i].track_no = (uint16_t)(i + 1); f[i].duration_ms = 200000; f[i].served = true; f[i].mtime = 1; f[i].format = MF_FLAC;
    }
    library_lend_begin(); OK(library_serve(f, 3) == 3); library_lend_end(); ui_library_changed();
    uint32_t at[3]; for (int i = 0; i < 3; i++) at[i] = library_find(f[i].path);
    qsort(at, 3, sizeof *at, by_pos);
    history_ids(far_ids);
    static const char *const there[] = { "Music/far2.flac", "Music/far0.flac", "Copy/far2.flac", "Music/far1.flac" };
    for (int i = 0; i < 4; i++) history_added("Far", "Away", "Distance", there[i], 200000, "Distance");
    hist_test_now += 60;
    history_added("Not anywhere", "Away", "", "Music/none.flac", 200000, "Their Tape"); history_added("Far", "Away", "", "Music/far1.flac", 200000, "Their Tape"); history_added("Far", "Away", "", "Music/far0.flac", 200000, "Their Tape");
    lib_track_t played = f[1]; strcpy(played.path, "Music/far1.flac");
    heard(NOON + 600, &played); hist_test_now = NOON + 3600;
    ui_show_history(); run(300); shot("hist_far_album"); s_last = -1;
    tap_text("Distance"); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 3 && l->ids[0] == at[0] && l->ids[1] == at[1] && l->ids[2] == at[2]);
    s_last = -1;
    tap_text("Their Tape"); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n == 2 && l->ids[0] == library_find(f[1].path) && l->ids[1] == library_find(f[0].path));
    s_last = -1;
    tap_text("Far 1"); OK(posted(TD_EVT_UI_PLAY_LIST) && l->n >= 2 && l->first == library_find(f[1].path));       /* on with what it came with */
    library_lend_begin(); library_lend_end(); library_unserve(); ui_library_changed(); ui_show_history(); run(300); s_last = -1;
    tap_text("Distance"); OK(quiet() && sees("None are in the library now"));
    history_ids(NULL);
    OK(history_clear());
    hist_test_now = NOON;
    history_added(k[0].title, k[0].artist, k[0].album, k[0].path, k[0].duration_ms, "Road Trip");
    history_added(k[1].title, k[0].artist, k[1].album, k[1].path, k[1].duration_ms, "Road Trip");
    ui_show_history(); run(300); shot("hist_added_only");
    OK(sees("Nothing played this month") && sees("2 added") && !sees(LV_SYMBOL_PLAY "  DAY") && sees("2 songs  \xE2\x80\xA2  Bjork"));

    /* heard nearby on the day it was added: its line doesn't say ADDED, only the one of the adding does */
    hist_test_now = NOON + 1200;
    history_nearby(k[0].title, k[0].artist, k[0].album, k[0].path, k[0].duration_ms, 100000, 100);
    ui_show_history(); run(300); shot("hist_nearby_added");
    OK(sees("Nearby  \xE2\x80\xA2  Bjork") && seen("ADDED", 0, true) && !seen("ADDED", 1, true));

    /* only recordings: that isn't nothing */
    OK(history_clear());
    ui_show_history(); run(300); OK(sees("Nothing written down this month"));
    history_recorded(k[2].title, k[2].artist, k[2].album, k[2].path, 200000, 0);
    ui_show_history(); run(300); OK(sees("Nothing played this month") && sees("1 recorded"));

    /* the clock was never set */
    s_clock = false; hist_test_now = 0;
    heard(0, &k[1]);
    ui_show_history(); run(300); shot("hist_no_clock");
    OK(sees("Before the clock was set") && sees(k[1].title));
    tap_text("SET CLOCK"); run(300); shot("hist_clock");
    OK(sees("What day is it?"));
    s_last = -1;
    tap_nth(LV_SYMBOL_UP, 0); tap_text("SET"); OK(posted(TD_EVT_UI_SET_CLOCK));
    const time_t set = (time_t)*WITH(int64_t);
    struct tm t;
    gmtime_r(&set, &t);
    OK(t.tm_year == 126 && t.tm_mon == 1 && t.tm_hour == 12);        /* it began at January 1, 2026 */
    tap_text("DECK"); OK(posted(TD_EVT_UI_DECK));
    /* a long day ends at its last song, however far it is pulled */
    s_clock = true;
    for (int i = 0; i < 30; i++) heard(day + 12 * 3600 + i * 60, &k[i % 4]);
    snprintf(gone.title, sizeof gone.title, "The Very Last"); heard(day + 13 * 3600, &gone);
    hist_test_now = day + 14 * 3600;
    ui_show_history(); run(500); OK(sees("The Very Last"));
    tap_text("RECENT"); OK(!sees("The Very Last"));
    lv_point_t in = { 240, 620 };
    lv_obj_t *list = lv_indev_search_obj(lv_screen_active(), &in);
    while (list && !(lv_obj_is_scrollable(list) && lv_obj_get_scroll_bottom(list) > 0)) list = lv_obj_get_parent(list);
    NEED(list);
    const int32_t most = lv_obj_get_scroll_bottom(list);
    for (int i = 0; i < 80; i++) { lv_obj_scroll_by_bounded(list, 0, -90, LV_ANIM_OFF); run(20); }
    shot("hist_end"); OK(lv_obj_get_scroll_y(list) == most && lv_obj_get_scroll_bottom(list) == 0 && sees("The Very Last"));
    if (lv_obj_get_scroll_y(list) != most) fprintf(stderr, "at %d of %d\n", (int)lv_obj_get_scroll_y(list), (int)most);

    return done("history");
}
