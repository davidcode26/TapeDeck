/* The radio's page, which goes to the Wi-Fi page when there is none; and a station on the deck, listened to and taped. */
#include "ui/ui_parts.h"
#include "pages.h"

static station_t station(const char *name, const char *place, const char *tags, const char *codec, uint16_t kbps)
{
    station_t s = { .kbps = kbps, .fm = station_fm(name) };
    snprintf(s.name, sizeof s.name, "%s", name);
    snprintf(s.url, sizeof s.url, "http://x/%s", name);
    snprintf(s.place, sizeof s.place, "%s", place);
    snprintf(s.tags, sizeof s.tags, "%s", tags);
    snprintf(s.codec, sizeof s.codec, "%s", codec);
    return s;
}
static bool asked(dir_list_t w) { const bool y = s_asked == (int)w; s_asked = -1; return y; }
static void answer(dir_list_t w, dir_state_t s) { s_dir[w] = s; ui_stations_changed(); run(300); }

static void no_network(void)
{
    ui_show_radio(); run(500); shot("radio_wifi_off");
    OK(net_wanted().look);                                           /* that is the Wi-Fi page, over it */
    s_last = -1;
    tap_text("ALLOW"); OK(posted(TD_EVT_UI_WIFI) && WITH(td_wifi_req_t)->what == TD_WIFI_ALLOW);
    s_dir[DIR_COUNTRIES] = DIR_NO_WIFI;
    tap_text("BACK"); run(700); shot("radio_why");
    OK(!net_wanted().need && sees("that is prohibited"));
    tap_text("WI-FI"); run(300); OK(net_wanted().look);                  /* its button there */
    s_net.mode = NET_ALLOW; s_net.state = NET_IDLE; ui_net_changed(); run(700); OK(net_wanted().look);
    s_asked = -1;
    net_tell(net_wanted(), NET_NO); run(700); OK(s_asked == -1);

    /* joined, and nobody had to pick it: the page closes and asks */
    s_net_saved = true; s_net.state = NET_ONLINE; strcpy(s_net.ssid, "Juniper"); ui_net_changed();
    net_tell(net_wanted(), NET_YES); run(2000);
    OK(!net_wanted().look && net_wanted().need && asked(DIR_COUNTRIES));
    ui_stations_changed(); run(900); shot("radio_asking");
    OK(sees("Asking for"));
}

static void finding(void)
{
    static const char *const country[] = { "The United States Of America", "Germany", "The Russian Federation", "France", "Greece", "China", "The United Kingdom Of Great Britain", "Mexico", "Austria", "Brazil", "Australia" };
    static const char *const state_name[] = { "California", "New York", "Texas" };
    for (int i = 0; i < 11; i++) { area_t *a = &s_area[0][i]; snprintf(a->name, sizeof a->name, "%s", country[i]); strcpy(a->code, i ? "DE" : "US"); a->n = 7000 - 600 * (uint32_t)i; }
    s_narea[0] = 11;
    answer(DIR_COUNTRIES, DIR_IDLE); shot("radio_countries");
    tap_text("United States"); OK(!strcmp(s_where.q.code, "US") && asked(DIR_STATIONS));

    const station_t k[] = {
        station("KEXP 90.3 FM Seattle", "Washington", "alternative,eclectic,indie", "AAC+", 64), station("Classic Vinyl HD", "New York", "jazz,swing,oldies", "MP3", 320),
        station("WNYC-FM 93.9", "New York", "news,public radio,talk", "MP3", 128), station("KCRW 89.9 Santa Monica", "California", "eclectic,npr", "AAC", 128),
        station("SomaFM Groove Salad", "California", "ambient,chillout", "MP3", 256),
        station("A station with a very long name that goes on and on, 101.1 FM, all the hits all day", "Texas", "hits", "MP3", 128) };
    memcpy(s_found, k, sizeof k);
    s_nfound = 6;
    s_saved[0] = k[2]; s_nsaved = 1;
    answer(DIR_STATIONS, DIR_IDLE); run(600); shot("radio_found");
    OK(sees("Classic Vinyl HD") && sees(LV_SYMBOL_OK));
    s_last = -1;
    tap_text(LV_SYMBOL_PLUS); OK(posted(TD_EVT_UI_SAVE_STATION) && !strcmp(WITH(station_t)->name, k[0].name));
    s_saved[1] = k[0]; s_nsaved = 2; ui_stations_changed(); run(200);

    tap_text("SEARCH"); run(300); shot("radio_words");
    tap_text("Jazz"); if (ui_name_open()) tap_text(LV_SYMBOL_OK "  SEARCH");
    OK(!strcmp(s_where.q.text, "Jazz") && asked(DIR_STATIONS));
    answer(DIR_STATIONS, DIR_IDLE); shot("radio_word");

    /* the word stays until its cross is tapped, or another place is picked */
    s_asked = -1;
    tap_text("Jazz"); OK(!ui_name_open() && !s_where.q.text[0] && !strcmp(s_where.q.code, "US") && asked(DIR_STATIONS) && sees("SEARCH"));
    strcpy(s_where.q.text, "Jazz"); answer(DIR_STATIONS, DIR_IDLE);

    tap_text("ALL STATES"); OK(asked(DIR_STATES));
    for (int i = 0; i < 3; i++) { snprintf(s_area[1][i].name, sizeof s_area[1][i].name, "%s", state_name[i]); s_area[1][i].n = 900 - 100 * (uint32_t)i; }
    s_narea[1] = 3;
    answer(DIR_STATES, DIR_IDLE); shot("radio_states");
    tap_text("California"); OK(!strcmp(s_where.q.state, "California") && !s_where.q.text[0]);
    s_nfound = 0; answer(DIR_STATIONS, DIR_FAILED); shot("radio_no_answer");
    OK(sees("The station directory didn't answer"));
    s_nfound = 6; answer(DIR_STATIONS, DIR_IDLE);
}

static void mine(void)
{
    tap_text("MY STATIONS"); run(300);
    net_tell(net_wanted(), NET_NO); run(700); shot("radio_not_online");
    s_last = -1;
    tap_text("WNYC"); OK(posted(TD_EVT_UI_TUNE));                    /* it may come yet: the deck waits */
    s_net_saved = false; run(700);
    s_last = -1;
    tap_text("WNYC"); run(300); OK(quiet() && net_wanted().look);    /* it can't: the Wi-Fi page */
    s_net_saved = true; run(1500); OK(!net_wanted().look);
    net_tell(net_wanted(), NET_YES); run(700);

    /* leaving the page lets go of the network */
    ui_show_deck(); s_net.mode = NET_PROHIBIT; ui_show_radio(); run(300); OK(net_wanted().look);
    ui_show_deck(); run(300); OK(!net_wanted().need);
    s_net.mode = NET_ALLOW; ui_show_radio(); run(600); net_tell(net_wanted(), NET_YES); run(600); OK(!net_wanted().look);
    shot("radio_mine");

    s_last = -1;
    tap_nth(LV_SYMBOL_TRASH, 0); OK(quiet());
    tap_text("SURE?"); OK(posted(TD_EVT_UI_SAVE_STATION) && !strcmp(WITH(station_t)->name, "WNYC-FM 93.9"));
    tap_text("KEXP"); OK(posted(TD_EVT_UI_TUNE) && !strcmp(WITH(station_t)->name, "KEXP 90.3 FM Seattle"));
}

/* how far the two reels turn in two seconds, in degrees */
static int find_hubs(lv_obj_t *o, lv_obj_t **h, int n)
{
    if (n < 2 && lv_obj_get_width(o) == 58 && lv_obj_get_height(o) == 58) h[n++] = o;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) n = find_hubs(lv_obj_get_child(o, (int32_t)i), h, n);
    return n;
}
static void turned(int deg[2])
{
    lv_obj_t *h[2];
    int was[2];
    NEED(find_hubs(lv_screen_active(), h, 0) == 2);
    for (int i = 0; i < 2; i++) { was[i] = (int)(intptr_t)lv_obj_get_user_data(h[i]); deg[i] = 0; }
    for (int k = 0; k < 40; k++) {
        run(50);
        for (int i = 0; i < 2; i++) { const int v = (int)(intptr_t)lv_obj_get_user_data(h[i]); deg[i] += (was[i] - v + 1200) % 1200; was[i] = v; }
    }
    for (int i = 0; i < 2; i++) deg[i] /= 10;
}

static void on_the_deck(void)
{
    int d[2];
    s_station = s_saved[0]; s_radio = RADIO_TUNING;
    ui_show_deck(); run(300); OK(!net_wanted().need);                /* the page's: the tuner has its own */
    td_now_playing_t r = { .id = LIB_NONE, .radio = true, .route = "MP3 128 kbit/s" };
    snprintf(r.album, sizeof r.album, "%s", s_station.name);
    ui_set_speaker("Kitchen Speaker", true);
    state(DECK_PAUSED, TD_PLAY_WAITING); ui_set_now_playing(&r); run(600); shot("radio_tuning");
    OK(sees("TUNING"));
    s_radio = RADIO_ON; state(DECK_PLAYING, TD_PLAY_PLAYING); ui_radio_changed(); ui_set_play_pos(5000); run(600); shot("radio_on_air");
    OK(sees("PLAYING"));
    turned(d); OK(!d[0] && !d[1]);                                   /* no tape runs */
    strcpy(r.title, "Paper Lanterns"); strcpy(r.artist, "Juniper Heights"); ui_set_now_playing(&r); run(600); shot("radio_song");
    OK(!sees("SPLIT") && !sees("VOL+") && sees("VOLUME") && sees(LV_SYMBOL_SHUFFLE));          /* the volume is in the window; SHUFFLE has SPLIT's place */
    ui_set_taping(true, false); run(900); shot("radio_taping");
    OK(sees("RECORDING"));
    /* SPLIT has its place, and the volume is in the window */
    OK(sees("SPLIT") && !sees(LV_SYMBOL_SHUFFLE) && sees("VOLUME"));
    s_last = -1; tap_text("SPLIT"); OK(posted(TD_EVT_KEY) && WITH(td_key_event_t)->key == TD_KEY_SPLIT);
    s_last = -1; tap_text(LV_SYMBOL_MINUS); OK(posted(TD_EVT_KEY) && WITH(td_key_event_t)->key == TD_KEY_VOL_DOWN);
    turned(d); OK(d[0] > 0 && d[1] > 0 && d[0] != d[1]);             /* one reel is fuller */
    /* a station that says how long the song is: the tape winds over as it plays */
    strcpy(r.title, "Second Song"); r.duration_ms = 40000; ui_set_now_playing(&r); run(300); turned(d); OK(d[0] < d[1]);
    run(34000); turned(d); OK(d[0] > d[1]); shot("radio_song_ends");
    run(20000); turned(d); OK(d[0] > d[1]);                          /* longer than it said: wound over, and no further */
    r.duration_ms = 0;
    ui_set_taping(true, true); run(400); OK(sees("REC PAUSE"));
    ui_set_taping(false, false); run(300); OK(!sees("SPLIT") && sees("VOLUME")); ui_notice("The SD card is full: the tape has ended"); run(6500); shot("radio_card_full");
    OK(sees("The SD card is full"));                                 /* stays */
    ui_notice(NULL); run(300); OK(!sees("The SD card is full"));
    s_last = -1;
    tap_text("STATIONS"); OK(posted(TD_EVT_UI_RADIO));
    ui_show_radio(); run(900); shot("radio_page_on"); OK(sees("ON AIR"));
    ui_show_deck(); s_radio = RADIO_OFF; state(DECK_STOPPED, TD_PLAY_STOPPED);
    OK(sees("STOPPED") && sees(UP_AIR "  RADIO"));
}

int main(void)
{
    start();
    no_network();
    finding();
    mine();
    on_the_deck();
    return done("radio");
}
