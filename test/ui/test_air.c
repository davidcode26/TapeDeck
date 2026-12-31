/* The radio on the search screen: its tab, why it is gray, the tree of stations, tuning in, favorites and their two seconds, and the way back to the songs */
#include "pages.h"
#include "lib/fits.h"
#include "radio/browse.h"
#include "ui/ui_find.h"
#include <unistd.h>

/* ---- a pretended world: 30 countries, each with 40 stations */
static bool w_on, w_open; static int w_nby, w_at, w_stations = 40; static sl_by_t w_by[3]; static uint32_t w_gen = 1; static const char *w_say = "";
static char w_name[60]; static sl_where_t w_in; static int w_want = -1;
void browse_by(const browse_t *b) { strcpy(w_name, b->name); memcpy(w_by, b->by, sizeof w_by); w_nby = b->n; w_in = b->in; w_on = true; w_open = b->opened > 0; if (w_open) w_at = atoi(b->open[0].name + 8); w_gen++; }
int browse_open(area_t o[BROWSE_LEVELS]) { memset(o, 0, sizeof *o); snprintf(o->name, sizeof o->name, "Country %02d", w_at); return w_open; }
bool browse_only(uint32_t i, sl_where_t *in, char *c, size_t n) { browse_row_t r; if (!browse_row(i, &r) || r.level < 0) return false; *in = w_in; if (w_by[0] == SL_COUNTRY) { strcpy(in->code, "C1"); snprintf(c, n, "%s", r.area.name); } else snprintf(w_by[0] == SL_STATE ? in->state : in->genre, 48, "%s", r.area.name); return true; }
void browse_want(int by) { w_want = by; w_gen++; }
int browse_values(area_t *o, int max) { if (w_want < 0) return -1; for (int i = 0; i < 25; i++) { memset(o + i, 0, sizeof *o); o[i].n = (uint32_t)(500 - i); snprintf(o[i].name, sizeof o->name, "%s %d", w_want == SL_COUNTRY ? "Land" : w_want == SL_STATE ? "State" : "Kind", i); snprintf(o[i].code, 3, "%02d", i); } return 25 < max ? 25 : max; }
void browse_over(void) { w_on = false; w_gen++; }
uint32_t browse_changes(void) { return w_gen; }
uint32_t browse_rows(void) { return !w_on ? 0 : !w_nby ? 40 : 30 + (w_open ? (uint32_t)w_stations : 0); }
uint32_t browse_shape(uint32_t *from, uint32_t *n) { *from = !w_nby ? 0 : w_open ? (uint32_t)w_at + 1 : browse_rows(); *n = !w_nby ? browse_rows() : w_open ? (uint32_t)w_stations : 0; return browse_rows(); }
void browse_say(char *o, size_t n) { snprintf(o, n, "%s", w_say); }
bool browse_row(uint32_t i, browse_row_t *o)
{
    memset(o, 0, sizeof *o);
    if (i >= browse_rows()) return false;
    const int in = w_nby ? (int)i - w_at - 1 : (int)i;
    if (w_nby && !(w_open && in >= 0 && in < w_stations)) {
        const int c = w_open && in >= w_stations ? (int)i - w_stations : (int)i;
        o->open = w_open && c == w_at;
        snprintf(o->area.name, sizeof o->area.name, c == 29 ? SL_NONE : "Country %02d", c);
        o->area.n = 40;
        return true;
    }
    o->level = -1; o->deep = w_nby;
    o->station = (station_t){ .kbps = 128, .codec = "MP3", .place = "Ohio", .tags = "pop,rock,college radio,free form,san francisco bay area" };
    snprintf(o->station.name, sizeof o->station.name, "Station %d-%02d", w_nby ? w_at : 99, in);
    snprintf(o->station.url, sizeof o->station.url, "http://x/%d/%d", w_nby ? w_at : 99, in);
    snprintf(o->station.id, sizeof o->station.id, "%d-%d", w_nby ? w_at : 99, in);
    return true;
}
int32_t browse_tap(uint32_t i)
{
    browse_row_t r;
    if (!browse_row(i, &r) || r.level < 0) return -1;
    const int c = w_open && (int)i > w_at ? (int)i - w_stations : (int)i;
    w_open = !(w_open && c == w_at); w_at = c; w_gen++;
    return c;
}

static void songs(void) { for (int i = 0; i < 20; i++) { run(50); usleep(3000); } }     /* they are looked up by a real thread */
static void push_up(int y1, int y2) { down(240, y1); drag(240, y2, 200); run(60); up(); run(900); }
static lv_area_t at(const char *t) { lv_refr_now(NULL); lv_obj_t *o = seen(t, 0, true); if (!o) { printf("FAIL: \"%s\" is not there\n", t); shot("fail"); } NEED(o); lv_area_t a; lv_obj_get_coords(o, &a); return a; }
static void check(const char *t) { const lv_area_t a = at(t); tap(s_w - 80, a.y1 + 14); run(100); }
static void keep_it(void)                    /* what the event task does with TD_EVT_UI_SAVE_STATION */
{
    station_t t = *WITH(station_t);
    OK(posted(TD_EVT_UI_SAVE_STATION));
    const int i = saved_find(&t);
    if (i < 0) s_saved[s_nsaved++] = t; else { memmove(s_saved + i, s_saved + i + 1, (size_t)(--s_nsaved - i) * sizeof *s_saved); }
    ui_stations_changed(); run(100);
}
static void radio_tab(void) { tap_text("FILTER"); if (sees("Everything")) tap_text("Radio"); run(100); }

static void info(const char *t) { const lv_area_t a = at(t); tap(s_w - 32, a.y1 + 20); run(200); }        /* the i of a header or heading */
static void header_gone(const char *t) { info(t); tap_text("REMOVE"); run(300); }
static void push_out(const char *t, int by) { const lv_area_t a = at(t); down(a.x1 + 20, a.y1 + 10); drag(a.x1 + 20 + by, a.y1 + 12, 200); run(60); up(); run(400); }
static void to_top(void) { for (int i = 0; i < 12 && !sees("Radio"); i++) { push_up(300, 700); run(1500); } for (int i = 0; i < 2; i++) { push_up(300, 700); run(1500); } }
static const char *some_station(void)         /* of country 3, one in the middle of what is in view */
{
    static char b[16];
    for (int i = 0; i < 40; i++) { snprintf(b, sizeof b, "Station 3-%02d", i); if (sees(b) && at(b).y1 > 300) return b; }
    return NULL;
}
static bool type_in(lv_obj_t *o, const char *t)
{
    if (lv_obj_check_type(o, &lv_textarea_class) && reached(o, true)) { lv_textarea_add_text(o, t); return true; }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) if (type_in(lv_obj_get_child(o, (int32_t)i), t)) return true;
    return false;
}
int main(int argc, char **argv)
{
    if (argc > 1) {                          /* the same card after a restart: the stations as they were left */
        setenv("TZ", "UTC", 1);
        library_init_at(TD_LIB_DIR, TD_ROOT "/index.bin"); history_init(TD_ROOT); thumbs_init(TD_ROOT); labels_init(TD_ROOT "/labels.txt"); hist_test_now = NOON;
        NEED(ui_init() == ESP_OK); ui_show_deck(); state(DECK_STOPPED, TD_PLAY_STOPPED); run(500);
        s_clock = true; s_qr = true;
        ui_show_find(); songs(); run(700); shot("air_restarted"); OK(w_on && w_nby == 2 && w_open && w_at == 3 && !sees("Radio") && some_station());
        tap(187, 24); run(300); OK(sees("Popular") && sees("Artist")); shot("air_restarted_earlier");
        return done("air after a restart");
    }
    start();
    ui_show_find(); songs();
    s_qr = false;
    tap_text("FILTER"); OK(sees("Songs") && sees("Radio") && sees("Artist") && !sees("Favorites")); shot("air_tabs");
    /* gray, and why; it follows what changes */
    tap_text("Radio"); run(100); OK(sees("Popular") && sees("Radio needs a Wi-Fi network with internet") && !sees("Artist") && !sees("Favorites")); shot("air_offline");
    tap_text("Location"); run(300); OK(sees("Popular") && !w_on);
    s_own = true; run(700); OK(sees("a Wi-Fi network of its own now")); s_own = false; s_qr = true; s_clock = false; run(700); OK(sees("pick a time zone")); s_zone = true; run(700); OK(sees("Waiting for the time"));
    s_clock = true; run(700); OK(!sees("Waiting for the time") && sees("Popular")); shot("air_filters");
    tap_text("Songs"); run(100); OK(sees("Artist")); tap_text("Artist"); songs(); OK(sees("Artist"));      /* a search, to be cleared */

    /* country: the songs and what works on them are away */
    radio_tab(); tap_text("Location"); run(700); OK(sees("Tap the header to filter")); shot("air_hint"); run(3500); OK(!sees("Tap the header")); radio_tab(); tap_text("Genre"); run(700); OK(sees("Tap the header to filter")); shot("air_hint_genre"); run(3500); radio_tab(); tap_text("Popular"); run(700); OK(!sees("Tap the header")); tap_text("FILTER"); tap_text("Songs"); run(100); tap_text("Artist"); songs(); run(3500);
    radio_tab(); w_say = "Asking the station directory..."; tap_text("Location"); run(400);
    OK(w_on && w_nby == 2 && sees("Country 00") && sees("Asking the station") && !sees("+/-") && !sees(LV_SYMBOL_SHUFFLE) && !sees("Artist") && !sees("All your songs") && sees("All stations")); shot("air_countries");
    w_say = ""; run(200); OK(!sees("Asking"));
    { const int y = at("Country 03").y1; tap_text("Country 03"); run(300); OK(at("Country 03").y1 == y && sees("Station 3-00") && !sees("Ohio")); shot("air_open");
      /* another one under it: that one stays under the finger, too, though all over it goes */
      while (!sees("Country 05") || at("Country 05").y1 > s_h - 140) { push_up(500, 250); }
      const int y2 = at("Country 05").y1; tap_text("Country 05"); run(300); OK(sees("Station 5-00")); shot("air_other"); OK(at("Country 05").y1 <= y2); }

    /* tuning in, and the row of what is on */
    tap_text("Station 5-01"); OK(!strcmp(WITH(station_t)->id, "5-1") && posted(TD_EVT_UI_TUNE));
    s_station = (station_t){ .name = "Station 5-01", .url = "http://x/5/1", .id = "5-1" }; s_radio = RADIO_ON; run(700);
    { td_now_playing_t np = { .id = LIB_NONE, .radio = true, .queue_len = 1 }; strcpy(np.album, "Station 5-01"); strcpy(np.artist, "Miles Davis"); strcpy(np.title, "So What"); ui_set_now_playing(&np); }
    ui_set_play_state(TD_PLAY_PLAYING); run(300); OK(sees("Miles Davis - So What")); shot("air_plays");
    tap_nth("Station 5-01", 0); run(100); OK(!posted(TD_EVT_UI_TUNE));                             /* it is on already */

    /* favorites */
    /* what is checked stands under Favorites, at the top of any list, and what was checked stays under the finger */
    { const int y = at("Country 05").y1; check("Station 5-01"); keep_it(); OK(at("Country 05").y1 == y && sees("Favorites")); }
    push_up(500, 440); run(3000); { const int y = at("Station 5-03").y1; check("Station 5-02"); keep_it(); OK(s_nsaved == 2 && at("Station 5-03").y1 == y); } shot("air_checked");
    check("Station 5-02"); keep_it(); OK(s_nsaved == 1); check("Station 5-02"); keep_it();
    to_top(); OK(at("Radio").y1 < at("Favorites").y1 && at("Favorites").y1 < at("Station 5-01").y1 && at("Station 5-01").y1 < at("Station 5-02").y1 && at("Station 5-02").y1 < at("Location").y1 && at("Location").y1 < at("Country 00").y1 && sees("2 stations")); shot("air_favorites");
    tap_text("Station 5-02"); OK(posted(TD_EVT_UI_TUNE) && !strcmp(WITH(station_t)->id, "5-2"));
    /* closed, and open again */
    { const int d = at("Location").y1; tap_text("Favorites"); run(200); OK((!sees("Station 5-02") || at("Station 5-02").y1 > at("Location").y1) && at("Location").y1 == d - 2 * 58 && sees("2 stations")); shot("air_favorites_shut"); tap_text("Country 00"); run(300); OK(sees("Station 0-00")); tap_text("Country 00"); run(300); tap_text("Favorites"); run(200); OK(at("Location").y1 == d); }
    /* a tap on a heading under them opens that one; the i of one of them */
    tap_text("Country 01"); run(300); OK(w_open && w_at == 1 && sees("Station 1-00")); tap_text("Country 01"); run(300); info("Station 5-01"); OK(sees("college radio") && at("Station 5-02").y1 - at("Station 5-01").y1 > 130 && at("Station 5-02").y1 < at("Location").y1); shot("air_favorites_i"); info("Station 5-01");
    s_last = -1; check("Station 5-02"); OK(quiet() && sees("Station 5-02")); shot("air_unchecked"); run(1000); check("Station 5-02"); run(3000); OK(quiet() && sees("Station 5-02") && s_nsaved == 2);       /* it was checked again in time */
    check("Station 5-02"); run(1500); OK(quiet() && sees("Station 5-02")); run(1000); OK(!sees("Station 5-02")); keep_it(); OK(s_nsaved == 1 && !sees("Station 5-02") && sees("1 station"));
    /* over any filter. The two seconds go on over another one; the songs end them */
    s_last = -1; check("Station 5-01"); radio_tab(); tap_text("Popular"); run(300); OK(w_on && !w_nby && sees("most popular") && sees("Station 99-00") && sees("Favorites")); shot("air_popular"); run(2500); keep_it(); OK(s_nsaved == 0 && sees("Check the box beside a station"));
    /* many: what is asked for begins at the top, and they are over it */
    for (int i = 0; i < 20; i++) { s_saved[i] = (station_t){ .kbps = 64, .codec = "AAC" }; snprintf(s_saved[i].name, sizeof s_saved[i].name, "Mine %02d", i); snprintf(s_saved[i].id, sizeof s_saved[i].id, "m%d", i); snprintf(s_saved[i].url, sizeof s_saved[i].url, "http://m/%d", i); } s_nsaved = 20;
    ui_stations_changed(); run(300); OK(sees("Mine 00")); radio_tab(); tap_text("Location"); run(500); OK(!sees("Mine 00") && !sees("Mine 19") && at("Location").y1 < 120 && sees("Country 03")); shot("air_many_below"); to_top(); OK(sees("Mine 00") && sees("20 stations")); shot("air_many");
    radio_tab(); tap_text("Location"); run(300); OK(!w_nby);
    s_nsaved = 0; ui_stations_changed(); run(300); radio_tab(); tap_text("Popular"); run(300);

    /* both, one under the other; each goes with its x */
    radio_tab(); OK(!sees("State") && !sees("Country")); tap_text("Location"); run(300); OK(w_nby == 2 && w_by[0] == SL_COUNTRY && w_by[1] == SL_STATE && sees("Location") && sees("All stations")); shot("air_location");
    radio_tab(); tap_text("Genre"); run(300); OK(w_nby == 3 && w_by[2] == SL_GENRE && at("Genres").y1 > at("Location").y1 && at("Location").y1 > at("Radio").y1); shot("air_both");
    header_gone("Location"); OK(w_nby == 1 && w_by[0] == SL_GENRE && !sees("Location"));
    header_gone("Genres"); OK(!w_nby && w_on && sees("most popular"));

    /* by name: over whatever divides them; changed, emptied, gone */
    radio_tab(); tap_text("Location"); run(300); radio_tab(); tap_text("Name"); run(300); NEED(type_in(lv_screen_active(), " jazz ")); shot("air_typing"); tap(435, s_h - 35); run(400);
    OK(!strcmp(w_name, "jazz") && w_nby == 2 && at("jazz").y1 < at("Location").y1 && sees("The stations that fit")); shot("air_name");
    radio_tab(); tap_text("Genre"); run(300); OK(w_nby == 3 && !strcmp(w_name, "jazz"));
    /* pushed aside: a little, and it glides back and is no tap; far, and it goes. Radio itself stays */
    { const int x = at("jazz").x1; push_out("jazz", 40); OK(at("jazz").x1 == x && !strcmp(w_name, "jazz") && !sees("CLOSE")); }
    push_out("Genres", 260); OK(w_nby == 2 && !sees("Genres") && sees("jazz")); push_out("jazz", 260); OK(!*w_name && w_nby == 2 && sees("Location")); push_out("Radio", 260); OK(w_on && sees("Radio") && w_nby == 2);
    push_up(600, 300); run(3000); OK(!sees("Radio")); for (int i = 0; i < 4 && !sees("Radio"); i++) { push_up(300, 700); run(3000); } OK(sees("Radio"));      /* the list still scrolls */
    radio_tab(); tap_text("Name"); run(300); NEED(type_in(lv_screen_active(), "jazz")); tap(435, s_h - 35); run(400); radio_tab(); tap_text("Genre"); run(300);
    tap_text("jazz"); run(300); OK(sees("BACK") && sees("CLOSE")); tap_text("BACK"); run(200); OK(sees("Popular")); tap_text("BACK"); run(200);
    header_gone("jazz"); OK(!*w_name && w_nby == 3 && !sees("jazz"));
    radio_tab(); tap_text("Name"); run(300); NEED(type_in(lv_screen_active(), "blues")); tap(435, s_h - 35); run(400); OK(!strcmp(w_name, "blues"));
    radio_tab(); tap_text("Popular"); run(300); OK(!*w_name && !w_nby && sees("most popular"));

    /* the i of a heading: only this. Then it is a header, and what stood under it divides what is left */
    radio_tab(); tap_text("Location"); run(300); info("Country 02"); OK(sees("ONLY THIS")); shot("air_i"); { const int y = at("Country 03").y1; OK(y - at("Country 02").y1 > 100); info("Country 02"); OK(!sees("ONLY THIS") && at("Country 03").y1 == y - 44); }
    info("Country 02"); info("Country 04"); OK(sees("ONLY THIS")); tap_text("Country 04"); run(300); OK(!sees("ONLY THIS") && sees("Station 4-00")); tap_text("Country 04"); run(300);
    info("Country 02"); tap_text("ONLY THIS"); run(300); OK(!strcmp(w_in.code, "C1") && w_nby == 1 && w_by[0] == SL_STATE && at("States").y1 > at("Country 02").y1 && sees("The stations that fit") && !sees("ONLY THIS")); shot("air_only");
    /* the i of a station: its tags, and all stations of one of them. The others stand below what is open */
    tap_text("Country 05"); run(300); push_up(560, 340); run(3000); info("Station 5-01"); shot("air_tags"); OK(sees("pop") && sees("college radio") && sees("san francisco bay area")); { const int d = at("Station 5-02").y1 - at("Station 5-01").y1; OK(d > 130 && at("san francisco bay area").y2 < at("Station 5-02").y1); }
    check("Station 5-02"); keep_it(); check("Station 5-02"); keep_it();
    tap_nth("college radio", 2); run(300);                   /* the button: before it are the lines of two stations */ OK(!strcmp(w_in.genre, "college radio") && !strcmp(w_in.code, "C1") && w_nby == 1 && sees("college radio")); header_gone("college radio"); OK(!*w_in.genre && !strcmp(w_in.code, "C1"));
    radio_tab(); tap_text("Popular"); run(300); info("Station 99-01"); OK(sees("free form")); info("Station 99-01"); OK(!sees("free form"));
    /* any other kind of music, typed */
    radio_tab(); tap_text("Genre"); run(300); tap_text("Genres"); run(700); NEED(type_in(lv_screen_active(), "kind 1")); run(200); OK(sees("Kind 1") && sees("Kind 10") && !sees("Tagged")); NEED(type_in(lv_screen_active(), "x")); run(200); shot("air_tag_typed"); OK(sees("Tagged \"kind 1x\"") && !sees("Kind 10")); tap(435, s_h - 35); run(400);
    OK(!strcmp(w_in.genre, "kind 1x") && !w_nby);
    /* Location comes to what is there, and goes again: the kind of music stays */
    radio_tab(); tap_text("Location"); run(300); OK(w_nby == 2 && w_by[0] == SL_COUNTRY && !strcmp(w_in.genre, "kind 1x") && sees("kind 1x") && sees("Location")); shot("air_tag_location");
    radio_tab(); tap_text("Location"); run(300); OK(!w_nby && !strcmp(w_in.genre, "kind 1x"));
    radio_tab(); tap_text("Popular"); run(300); radio_tab(); tap_text("Location"); run(300); info("Country 02"); tap_text("ONLY THIS"); run(300);

    /* the i of a header: another value, all of them again, or none */
    info("States"); OK(sees("Filter States by...") && sees("REMOVE")); shot("air_head_i"); tap_text("Filter States by..."); run(700); OK(w_want == SL_STATE && sees("State 0") && sees("500") && !sees("GROUP BY")); shot("air_values");
    NEED(type_in(lv_screen_active(), "ate 7")); run(200); OK(sees("State 7") && !sees("State 0")); tap_text("State 7"); run(300); OK(w_want == -1 && !strcmp(w_in.state, "State 7") && !strcmp(w_in.code, "C1") && !w_nby && sees("State 7")); shot("air_state");
    tap_text("State 7"); run(700); OK(sees("GROUP BY") && sees(LV_SYMBOL_OK "  State 7")); tap_text("GROUP BY"); run(300); OK(!*w_in.state && w_nby == 1 && w_by[0] == SL_STATE);
    radio_tab(); tap_text("Genre"); run(300); tap_text("Genres"); run(700); tap_text("Kind 3"); run(300); OK(!strcmp(w_in.genre, "Kind 3") && w_nby == 1); header_gone("Country 02"); OK(!*w_in.code && !strcmp(w_in.genre, "Kind 3") && !w_nby);
    tap_text("Kind 3"); run(700); tap_text("GROUP BY"); run(300); OK(!*w_in.genre && w_nby == 1 && w_by[0] == SL_GENRE);
    radio_tab(); tap_text("Popular"); run(300);

    /* the network goes: the stations stay, gray */
    s_qr = false; run(800); OK(sees("Radio needs a Wi-Fi") && sees("Station 99-03")); shot("air_gone"); tap_text("Station 99-03"); run(100); OK(!posted(TD_EVT_UI_TUNE)); s_qr = true; run(6000); OK(!sees("Radio needs a Wi-Fi"));

    /* the key for what plays: always there. To the station, from other stations and from the songs; to a song, from the stations; not when nothing plays */
    radio_tab(); tap_text("Location"); run(300); tap_text("Country 03"); run(300); run(300); while (!sees("Station 3-07") || at("Station 3-07").y1 > s_h - 160) { push_up(500, 400); run(1000); } tap_text("Station 3-07"); { const station_t t = *WITH(station_t); OK(posted(TD_EVT_UI_TUNE)); s_station = t; } run(700);
    { td_now_playing_t np = { .id = LIB_NONE, .radio = true, .queue_len = 1 }; strcpy(np.album, "Station 3-07"); ui_set_now_playing(&np); } ui_set_play_state(TD_PLAY_PLAYING); run(200);
    push_up(600, 100); push_up(600, 100); push_up(600, 100); run(3000); OK(!seen("Station 3-07", 1, true)); tap_text(LV_SYMBOL_GPS); run(500); OK(seen("Station 3-07", 1, true)); shot("air_follow");
    radio_tab(); tap_text("Popular"); run(300); OK(!seen("Station 3-07", 1, true)); tap_text(LV_SYMBOL_GPS); run(700); OK(w_nby == 2 && w_open && w_at == 3 && seen("Station 3-07", 1, true));
    tap_text("FILTER"); tap_text("Songs"); run(100); tap_text("Everything"); songs(); OK(!w_on && sees(LV_SYMBOL_GPS)); tap_text(LV_SYMBOL_GPS); run(700); OK(w_on && w_at == 3 && seen("Station 3-07", 1, true));
    { station_t t = { .name = "Elsewhere FM", .url = "http://e/1", .id = "e1" }; s_station = t; td_now_playing_t np = { .id = LIB_NONE, .radio = true, .queue_len = 1 }; strcpy(np.album, t.name); ui_set_now_playing(&np); run(300); tap_text(LV_SYMBOL_GPS); run(500); OK(!strcmp(w_name, "Elsewhere FM"));
      s_saved[0] = t; s_nsaved = 1; ui_stations_changed(); radio_tab(); tap_text("Popular"); run(300); push_up(600, 100); push_up(600, 100); run(3000); OK(!seen("Elsewhere FM", 1, true)); tap_text(LV_SYMBOL_GPS); run(500); OK(!*w_name && seen("Elsewhere FM", 1, true)); s_nsaved = 0; ui_stations_changed(); run(300); }
    fits_init(TD_ROOT);                      /* the search for songs has waited for this */
    s_radio = RADIO_OFF; { lib_track_t *l = malloc(sizeof *l); NEED(l && library_get(1, l)); td_now_playing_t np = { .id = 1, .duration_ms = 20000 }; snprintf(np.title, sizeof np.title, "%s", l->title); ui_set_now_playing(&np); ui_set_play_state(TD_PLAY_PLAYING); run(700); OK(w_on); tap_text(LV_SYMBOL_GPS); for (int i = 0; i < 6; i++) songs(); run(1500); shot("air_follow_song"); OK(!w_on && seen(l->title, 1, true)); free(l); }
    ui_set_play_state(TD_PLAY_STOPPED); run(300); radio_tab(); tap_text("Popular"); run(300);

    /* back to the songs, three ways; what was searched for is among the earlier ones */
    { const lv_area_t a = at("Radio"); tap(s_w - 36, a.y1 + 20); } songs(); OK(sees("All your songs") && !sees("most popular")); OK(!w_on && !sees("Station 99") && sees("+/-")); shot("air_songs");
    radio_tab(); tap_text("Popular"); run(300); tap_text("FILTER"); tap_text("Songs"); run(100); tap_text("Everything"); songs(); OK(!w_on && sees("All your songs") && !sees("Everything"));
    tap_text("FILTER"); tap_text("Artist"); songs();            /* the one of the beginning is no longer among the last 24 */
    radio_tab(); tap_text("Popular"); run(300); tap(187, 24); run(300); OK(sees("Earlier searches")); shot("air_earlier"); for (int i = 0; i < 9 && !seen("Artist", 0, true); i++) push_up(600, 300); tap_text("Artist"); songs(); OK(!w_on && sees("Artist"));

    /* what is left is among the earlier ones with what is open and how far it is scrolled, once each, and there again as it was */
    radio_tab(); tap_text("Location"); run(300); tap_text("Country 03"); run(300); push_up(600, 200); run(3000); OK(!sees("Radio")); { const char *t = some_station(); const int y = at(t).y1;
      radio_tab(); tap_text("Popular"); run(300); OK(!w_nby && !sees(t)); tap(187, 24); run(300); shot("air_earlier_radio"); OK(sees("Location") && sees("Genres") && sees("Artist"));
      tap_text("Location"); run(500); OK(w_on && w_open && w_at == 3 && at(t).y1 == y);
      /* and over songs in between */
      tap_text("FILTER"); tap_text("Songs"); run(100); tap_text("Everything"); songs(); tap(187, 24); run(300); tap_text("Location"); run(500); OK(at(t).y1 == y); shot("air_back");
      run(12000); printf("left with %s at %d\n", t, y); }
    if (done("air")) return 1;
    fflush(stdout); execl(argv[0], argv[0], "again", (char *)NULL);
    return 1;
}
