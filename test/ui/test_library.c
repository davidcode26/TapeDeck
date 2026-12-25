/* The library: its shelves, names, deleting, and the drawer with the speakers. */
#include "pages.h"
#include "radio/art.h"
#include "ui/ui_browse.h"

#define TAPE "Tape 07"

/* from the list under the button at the top */
static void view(const char *name)
{
    static const char *const all[] = { "ARTISTS", "ALBUMS", "GENRES", "SONGS", "MOST PLAYED", "ORIGINS", "TAPES" };
    tap(218, 24); run(200);
    for (int i = 0; i < 7; i++) if (!strcmp(name, all[i])) tap(218, 48 + 25 + 46 * i);
}

/* a soundscape of one's own: a scene, sliders, a length, a name */
static void kinds(void) { tap(240, 78); run(200); }
static void maker(void)
{
    const td_scape_t *s = WITH(td_scape_t);
    tap(218, 24); run(200); tap_text("NEW SOUNDSCAPE"); run(300); shot("scape_waves"); OK(sees("BETWEEN WAVES") && sees("Waves, 8 h") && quiet());
    tap_text("FOLLOW THE TIDE"); run(200); OK(sees("AUTO") && sees("Waves by the tide, 8 h")); shot("scape_tide");
    tap_text("SAVE & PLAY"); run(300); OK(posted(TD_EVT_UI_SCAPE) && s->play && s->sc.now && s->sc.scene == SCENE_SURF && s->sc.given == (1u << SURF_BOOM | 1u << SURF_FOAM | 1u << SURF_OPEN) && !sees("BETWEEN WAVES"));
    tap(218, 24); run(200); tap_text("NEW SOUNDSCAPE"); run(300); OK(!sees("Thunderstorm, 24 h")); kinds(); tap_text("THUNDER"); run(200); tap_text("49 DAYS"); run(200); OK(sees("Thunderstorm, 49 days") && sees("LIGHTNING AT")); shot("scape_storm");
    tap(292, 365); run(200); OK(sees("Thunderstorm, 49 days"));              /* no longer than that */
    tap(114, 365); run(200); OK(sees("Thunderstorm, 48 days")); tap_text("24 H"); tap(292, 365); run(200); OK(sees("Thunderstorm, 2 days")); tap(114, 365); tap(114, 365); run(200); OK(sees("Thunderstorm, 23 h 30 min"));
    tap_text("15 MIN"); for (int i = 0; i < 4; i++) { tap(114, 365); run(100); } OK(sees("Thunderstorm, 5 min")); tap(292, 365); run(100); OK(sees("Thunderstorm, 10 min"));
    s_last = -1; tap_text(LV_SYMBOL_OK "  SAVE"); run(300); OK(posted(TD_EVT_UI_SCAPE) && !s->play && s->sc.seconds == 600 && s->sc.scene == SCENE_RAIN && !strcmp(s->sc.title, "Thunderstorm, 10 min") && s->sc.from[RAIN_THUNDER] == 0.5f);
    tap(218, 24); run(200); tap_text("NEW SOUNDSCAPE"); run(300); OK(sees("Thunderstorm, 10 min"));        /* as the last one was */
    tap(500, 365); run(300); OK(sees("NAME THIS SOUNDSCAPE")); shot("scape_name"); tap_text("CANCEL"); run(300);
    kinds(); shot("scape_kinds"); OK(sees("STEADY RAIN")); tap(700, 440); run(200); OK(!sees("STEADY RAIN") && sees("Thunderstorm, 10 min"));     /* beside it: nothing changes */
    kinds(); tap_text("LITTLE FALL"); run(200); OK(sees("GURGLING") && !sees("FOLLOW THE TIDE") && sees("Little waterfall, 10 min")); shot("scape_fall");
    s_last = -1; tap_text("CANCEL"); run(300); OK(quiet() && !sees("GURGLING"));
}

/* each soundscape shows a cover of its own, made by the deck's own decoder */
static void scapes(void)
{
    static uint16_t s[3][THUMB_S * THUMB_S], l[THUMB_L * THUMB_L]; uint32_t id[3];
    static const char *const scene[] = { "surf", "rain", "brook" };
    mkdir(TD_LIB_DIR "/Soundscapes", 0777);
    for (int i = 0; i < 3; i++) {
        char p[200]; snprintf(p, sizeof p, TD_LIB_DIR "/Soundscapes/%s.scape", scene[i]);
        FILE *f = fopen(p, "wb"); OK(f); fprintf(f, "scene = %s\ntitle = My %s\nlength = 49 days\nseed = 5\n", scene[i], scene[i]); fclose(f);
        id[i] = library_add(p); OK(id[i] != LIB_NONE);
        while (thumbs_work()) { }                              /* what the shelves still wanted */
        thumbs_get(id[i], false, s[i]); thumbs_get(id[i], true, l); while (thumbs_work()) { }
        OK(thumbs_get(id[i], false, s[i]) == 1 && thumbs_get(id[i], true, l) == 1);
    }
    OK(memcmp(s[0], s[1], sizeof s[0]) && memcmp(s[1], s[2], sizeof s[0]));
    ui_library_changed(); view("ALBUMS"); run(500); view("SONGS"); run(500); covers(); shot("scape_songs");
    view("ORIGINS"); run(500); covers(); shot("scape_source"); OK(sees("Soundscapes") && sees("Imported"));
    for (int i = 2; i >= 0; i--) { char p[200]; snprintf(p, sizeof p, TD_LIB_DIR "/Soundscapes/%s.scape", scene[i]); remove(p); }
}

static void shelves(void)
{
    ui_show_browse(); run(900); covers(); shot("lib_first");
    OK(!net_wanted().need);
    view("ARTISTS"); run(500); covers(); shot("lib_artists");
    OK(sees("Seafoam Sister") && sees("Winter Parade"));
    tap(218, 24); run(300); OK(sees("ORIGINS") && sees("TAPES")); shot("lib_views"); tap(600, 300); run(200); OK(quiet() && !sees("ORIGINS"));       /* beside the list: away with it */
    view("ORIGINS"); run(500); covers(); shot("lib_sources"); OK(sees("Imported"));
    view("MOST PLAYED"); run(500); OK(sees("Nothing has been played yet") && !sees("A single")); shot("lib_unplayed");
    {
        const uint32_t a = library_find_song("Winter Parade", "Copper Harbour"), b = library_find_song("Analog Hearts", "Echo Park"); lib_track_t t;
        NEED(library_get(a, &t)); for (uint32_t i = 1; i < 13; i++) library_heard(t.path, "", "", "", 100 + i);
        if (b != LIB_NONE && library_get(b, &t)) library_heard(t.path, "", "", "", 300);
        view("SONGS"); run(300); view("MOST PLAYED"); run(500); covers(); shot("lib_plays"); OK(sees("12 plays") && !sees("Nothing has been played yet"));
        library_unheard(); library_heard_done();
    }
    view("GENRES"); run(500);
    OK(sees("Synthwave") && sees("2 songs"));
    tap_text("Indie"); run(500); OK(sees("Echo Park") && sees("Vetrarn") && !sees("Synthwave") && sees("ADD ALL")); shot("lib_genre");
    tap_text("ADD ALL"); run(300); OK(posted(TD_EVT_UI_MIX) && WITH(td_list_req_t)->mix && WITH(td_list_req_t)->npicks > 1 && !WITH(td_list_req_t)->n);        /* each song as a pick, no list */ OK(!sees("ADD ALL") && sees("IN YOUR MIX")); shot("lib_all");
    tap_text("IN YOUR MIX"); run(300); OK(posted(TD_EVT_UI_MIX) && !WITH(td_list_req_t)->npicks); OK(sees("ADD ALL") && sees("MIX:  tap"));           /* and out again */
    /* ALL / none turns the mix inside out: what was on it is what is left out of everything, and back. CLEAR puts all of it back */
    tap_text("ADD ALL"); run(400); shot("lib_mix_waits"); OK(!sees("DECK ") && sees("CLEAR") && sees("SAVE TAPE"));
    tap_text("ALL / none"); run(300); shot("lib_keys");
    OK(posted(TD_EVT_UI_MIX) && WITH(td_list_req_t)->npicks > 2 && WITH(td_list_req_t)->picks[0].by == PICK_ALL && !WITH(td_list_req_t)->picks[0].except && WITH(td_list_req_t)->picks[1].except);
    OK(sees("everything") && sees("ADD ALL") && !sees("IN YOUR MIX"));
    tap_text("ALL / none"); run(300); shot("lib_mix_plays");
    OK(posted(TD_EVT_UI_MIX) && WITH(td_list_req_t)->npicks > 1 && WITH(td_list_req_t)->picks[0].by != PICK_ALL && !WITH(td_list_req_t)->picks[0].except && sees("IN YOUR MIX"));
    tap_text("CLEAR"); run(300); OK(posted(TD_EVT_UI_MIX) && !WITH(td_list_req_t)->npicks && sees("ADD ALL"));
    tap_text("ADD ALL"); run(300);
    s_state = DECK_STOPPED; s_mix_in = false; tap_text("IN YOUR MIX"); run(300); s_last = -1;
    tap_text("Echo Park"); run(500); OK(sees("Analog Hearts"));
    s_last = -1; tap_text("BACK TO RACK"); run(500); OK(!sees("Analog Hearts") && sees("Vetrarn") && !sees("Synthwave"));     /* case, albums of the genre, genres */
    tap_text(LV_SYMBOL_LEFT "  Indie"); run(500); OK(sees("Synthwave") && !sees("ADD ALL") && quiet());
    tap(48, 24); run(300); OK(posted(TD_EVT_UI_DECK) && !sees(LV_SYMBOL_LEFT "  BACK")); s_last = -1;      /* the top left is DECK, with its cassette */
    tap_text("Indie"); run(500); view("GENRES"); run(500); OK(sees("Synthwave"));
    view("SONGS"); run(500); covers(); shot("lib_songs");
    OK(sees("Analog Hearts") && !sees("Synthwave"));
    view("ALBUMS"); run(500);
    OK(sees("FM Summer"));
    /* however it is swiped, it stops where something is: a gap would look as if everything was gone */
    for (int i = 1; i < 8; i++) {
        const bool left = i & 1;
        down(left ? 560 : 240, 220); drag(left ? 560 - 40 * i : 240 + 40 * i, 220, 120); up(); run(2500);
        const lv_color_t c = pixel(MID(480), 62);            /* the paper of the first tape on the side in front */
        OK(c.red > 200 && c.green > 200);
    }
    tap_text("HISTORY"); OK(posted(TD_EVT_UI_HISTORY));
    OK(!sees("SHUFFLE") && !sees("REPEAT") && !sees(LV_SYMBOL_PLAY) && !sees("NO SPEAKER"));      /* those are the deck's */

    /* a case, and back into the rack */
    tap_text("FM Summer"); run(600); covers(); shot("lib_case");
    OK(sees("Midnight Static") && sees("ADD TO MIX"));
    tap_text("Porch Light"); run(300);
    OK(posted(TD_EVT_UI_PLAY_LIST) && WITH(td_list_req_t)->n == 2 && !strcmp(library_title(WITH(td_list_req_t)->first, LIB_ROOM), "Porch Light Avenue in the Rain"));
    tap_text("ADD TO MIX"); OK(sees("IN YOUR MIX"));
    s_last = -1; tap_text("BACK TO RACK"); run(500);                              /* one step, not to the deck */
    OK(quiet() && !sees("Midnight Static") && sees("MIX:  your songs")); shot("lib_mix");
    tap_text("FM Summer"); run(600); OK(sees("Midnight Static")); view("ALBUMS"); run(500); OK(!sees("Midnight Static"));       /* the tab one is on */
    tap_text("FM Summer"); run(600); tap_text("BACK TO RACK"); run(500); OK(!sees("Midnight Static"));
    tap_text("DECK"); OK(posted(TD_EVT_UI_DECK));
    tap_text("FM Summer"); run(600); tap_text("DECK"); OK(posted(TD_EVT_UI_DECK)); tap_text("BACK TO RACK"); run(500);       /* from inside a case as well */
    tap_text("SAVE TAPE"); OK(posted(TD_EVT_UI_SAVE_LIST) && WITH(td_list_req_t)->n == 2);
    tap_text("CLEAR"); OK(posted(TD_EVT_UI_MIX) && !WITH(td_list_req_t)->npicks);
    /* ALL puts everything on the mix as one pick, not as its songs; CLEAR takes it off again */
    OK(sees("MIX:  tap")); tap_text("ALL / none"); run(300);
    OK(posted(TD_EVT_UI_MIX) && WITH(td_list_req_t)->mix && WITH(td_list_req_t)->npicks == 1 && WITH(td_list_req_t)->picks[0].by == PICK_ALL && !WITH(td_list_req_t)->n);
    OK(sees("MIX:  everything") && sees("CLEAR") && !sees("MIX:  tap") && !sees(LV_SYMBOL_OK)); shot("lib_everything");       /* the tabs say minus now */
    /* with everything on it, a tap on an artist's tick takes that artist out of it: a pick that leaves out. Again, and they are back */
    view("ARTISTS"); run(500);
    tap_nth(LV_SYMBOL_MINUS, 0); run(300);                 /* the first one: Bjork */
    OK(posted(TD_EVT_UI_MIX) && WITH(td_list_req_t)->npicks == 2 && WITH(td_list_req_t)->picks[1].by == PICK_ARTIST && WITH(td_list_req_t)->picks[1].except && !WITH(td_list_req_t)->picks[0].except);
    OK(sees("MIX:  everything, without Bjork")); shot("lib_without");
    OK(sees(LV_SYMBOL_OK) && !sees(LV_SYMBOL_PLUS));          /* taken out: a tick */
    tap_text(LV_SYMBOL_OK); run(300); OK(posted(TD_EVT_UI_MIX) && WITH(td_list_req_t)->npicks == 1 && sees("MIX:  everything") && !sees("without") && !sees(LV_SYMBOL_OK));
    tap_text("ALL / none"); run(300); OK(posted(TD_EVT_UI_MIX) && !WITH(td_list_req_t)->npicks && sees("MIX:  tap"));        /* none, and nothing was taken out: nothing is on it */
}

/* as from a keyboard; the list follows a moment later */
/* the blank of the filter's page whose hint begins so */
static lv_obj_t *blank(lv_obj_t *o, const char *hint)
{
    if (lv_obj_check_type(o, &lv_textarea_class) && !strncmp(lv_textarea_get_placeholder_text(o), hint, strlen(hint))) return o;
    for (int32_t i = (int32_t)lv_obj_get_child_count(o) - 1; i >= 0; i--) { lv_obj_t *t = blank(lv_obj_get_child(o, i), hint); if (t) return t; }
    return NULL;
}
/* the list of origins on the filter's screen */
static lv_obj_t *origins(lv_obj_t *o)
{
    if (lv_obj_check_type(o, &lv_dropdown_class)) return o;
    for (int32_t i = (int32_t)lv_obj_get_child_count(o) - 1; i >= 0; i--) { lv_obj_t *t = origins(lv_obj_get_child(o, i)); if (t) return t; }
    return NULL;
}
static void type_in(const char *hint, const char *w)
{
    lv_obj_t *t = blank(lv_screen_active(), hint);
    NEED(t);
    lv_obj_send_event(t, LV_EVENT_CLICKED, NULL);            /* tapped: the keyboard is its */
    for (; *w; w++) { lv_textarea_add_char(t, (uint8_t)*w); run(30); }
    run(300);
}

/* FILTER: the lists show only what has what the blanks say, on every one of them, until it is tapped again */
static void searching(void)
{
    ui_show_browse(); run(400); view("ALBUMS"); run(400);
    s_last = -1; tap_text("FILTER"); run(300); OK(sees("The lists show only") && sees("Origin") && sees("Genre")); shot("filter_blanks");
    tap_text(LV_SYMBOL_OK "  FILTER"); run(200); OK(sees("Fill in a blank first"));
    type_in("Artist", "dial"); shot("filter_typed");
    tap_text(LV_SYMBOL_OK "  FILTER"); run(500);
    OK(sees("FM Summer") && !sees("Echo Park") && !sees("Saltwater") && sees("Artist: \"dial\"") && !sees("The lists show only")); shot("filter_albums");
    view("ARTISTS"); run(500); OK(sees("The Dial Tones") && !sees("Winter Parade") && sees("Artist: \"dial\""));       /* it stays, whichever list */
    view("SONGS"); run(500); OK(sees("Midnight Static") && !sees("Breakwater")); shot("filter_songs");
    view("GENRES"); run(500); OK(sees("Synthwave") && !sees("Indie"));
    tap_text("Artist: \"dial\""); run(500); OK(sees("Indie") && sees("FILTER") && !sees("Artist: \"dial\""));          /* again: off */
    view("SONGS"); run(500);
    tap_text("FILTER"); run(300); type_in("Title", "porch"); tap_text(LV_SYMBOL_OK "  FILTER"); run(500);                /* the words had stayed: both have to be so */
    OK(sees("Porch Light") && !sees("Midnight Static") && sees("Title: \"porch\"") && sees("Artist: \"dial\"")); shot("filter_two");
    tap_text("ALL / none"); run(300);                        /* with the filter on, everything is what the lists show: two blanks, so its songs */
    OK(posted(TD_EVT_UI_MIX) && WITH(td_list_req_t)->npicks == 1 && WITH(td_list_req_t)->picks[0].by == PICK_SONGS && WITH(td_list_req_t)->picks[0].n >= 1);
    tap_text("ALL / none"); run(300); OK(posted(TD_EVT_UI_MIX) && !WITH(td_list_req_t)->npicks);        /* and none again */
    tap_text("ALL / none"); run(300);
    tap_text("CLEAR"); run(300);
    tap_text("Title: \"porch\""); run(400);
    tap_text("FILTER"); run(300); tap_text(LV_SYMBOL_CLOSE "  EMPTY"); run(100);
    {                                                       /* the origin is picked, not typed */
        char now[40];
        lv_obj_t *d = origins(lv_screen_active()); NEED(d);
        lv_dropdown_get_selected_str(d, now, sizeof now); OK(!strcmp(now, "Any origin") && strstr(lv_dropdown_get_options(d), "Soundscapes"));
        tap_on(d); run(400); shot("filter_origins"); OK(lv_dropdown_is_open(d));
        lv_dropdown_set_selected(d, 4); lv_dropdown_close(d); run(200);
        lv_dropdown_get_selected_str(d, now, sizeof now); OK(!strcmp(now, "Imported"));
    }
    tap_text(LV_SYMBOL_OK "  FILTER"); run(500);
    OK(sees("Origin: \"Imported\"") && sees("Breakwater") && !sees("Artist:"));
    tap_text("Origin: \"Imported\""); run(400);
    tap_text("FILTER"); run(300); tap_text(LV_SYMBOL_CLOSE "  EMPTY"); run(100); type_in("Genre", "zzz"); tap_text(LV_SYMBOL_OK "  FILTER"); run(500);
    OK(sees("Nothing here has that")); shot("filter_none");
    tap_text("Genre: \"zzz\""); run(400); OK(!sees("Nothing here has that") && sees("Breakwater"));
    s_last = -1; tap_text("FILTER"); run(300); tap_text(LV_SYMBOL_LEFT "  BACK"); run(300); OK(quiet() && !sees("The lists show only") && sees("Breakwater"));
    tap_text("FILTER"); run(300); OK(sees("The lists show only")); s_last = -1; tap(48, 24); run(300); OK(quiet() && !sees("The lists show only"));      /* BACK is at the left edge, as in the library */
    s_last = -1; ui_browse_mark_playing(LIB_NONE);
}

/* the i in its circle: on the deck, in an album and on the shelf of songs */
static void details(uint32_t clip)
{
    static media_info_t mi;
    lib_track_t t;
    ui_show_browse(); run(400);
    view("SONGS"); run(500); shot("info_songs");
    s_last = -1;
    tap(MID(502) + (W - 800) / 4, 224); run(200);
    OK(ui_details_shown() && posted(TD_EVT_UI_DETAILS));
    const uint32_t id = *WITH(uint32_t);
    NEED(library_get(id, &t) && sees(t.title)); shot("info_opens");
    NEED(media_probe(t.path, &mi) == 0);
    ui_details_read(clip == id ? id + 1 : clip, &mi, NULL); OK(!sees("RECORDED") && !sees("DATE"));      /* of another song: too late */
    ui_details_read(id, &mi, NULL); run(100); shot("info_read");
    OK(sees("RECORDED") || sees("DATE"));
    ui_details_read(id, NULL, NULL); OK(sees("It can't be read"));
    tap_text("CLOSE"); run(100); OK(!ui_details_shown() && quiet());
    ui_details_read(id, &mi, NULL);                                        /* it has been closed */
    view("ALBUMS"); run(500);
    ui_details_open(clip); run(100); NEED(library_get(clip, &t));
    s_last = -1;
    snprintf(mi.date, sizeof mi.date, "2026-12-22T20:55:11"); snprintf(mi.source, sizeof mi.source, "KFJC 89.7");
    mi.kbps = 320; mi.vbr = true; mi.sample_rate = 44100; mi.has_cover = true;
    ui_details_read(clip, &mi, NULL); run(100); shot("info_recording");
    OK(!t.ours || sees("2026-12-22 20:55"));
    tap_text("NAME IT"); run(200); OK(!ui_details_shown() && ui_name_open());
    tap_text("CANCEL"); run(100);
    ui_details_open(clip); run(100); tap(20, 240); run(100); OK(!ui_details_shown());      /* beside it */
    s_last = -1;
}

/* FIND ART and FIND LYRICS on that note, and the covers to pick from */
extern art_status_t test_art;
/* a song with two files: the note is about one of them */
static void twins(void)
{
    static media_info_t mi; static lib_track_t t; char c[700], to[300];
    const uint32_t one = library_find_song("Winter Parade", "Copper Harbour");
    NEED(library_get(one, &t));
    snprintf(to, sizeof to, "%s/twin%s", TD_LIB_DIR, strrchr(t.path, '.')); snprintf(c, sizeof c, "cp '%s' '%s'", t.path, to);
    NEED(system(c) == 0); const uint32_t two = library_add(to); NEED(two != LIB_NONE && media_probe(to, &mi) == 0);
    uint32_t *f; NEED(library_files(one, &f) == 2); free(f);
    ui_details_open(two); run(100); OK(sees("FILE 2 OF 2") && sees("PLAY"));
    const lib_origin_t o = { .what = FROM_RADIO, .from = "WNYC", .when = "2026-12-22T20:55:11", .device = "deck-3f2a" };
    library_heard(to, "", "", "", 50); library_heard(to, "", "", "", 90);
    ui_details_read(two, &mi, &o); run(100); OK(sees("ORIGIN") && sees("Radio: WNYC,  2026-12-22"));
    tap_text("FILE 2 OF 2"); run(100); OK(sees("FILE 1 OF 2") && posted(TD_EVT_UI_DETAILS) && *WITH(uint32_t) == one);
    ui_details_read(one, &mi, &o); run(100); covers(); run(300); shot("info_two_files"); OK(sees("2 times") && sees("COPIES") && sees("Library/"));
    tap_text("COPIES"); run(100); OK(sees("FILE 2 OF 2")); tap_text("FILE 2 OF 2"); run(100);          /* the list has the other one, and opens it */
    tap_text("FILE 1 OF 2"); run(100); s_last = -1; tap_text(LV_SYMBOL_PLAY "  PLAY"); run(100); OK(posted(TD_EVT_UI_PLAY_TRACK) && *WITH(uint32_t) == two && !ui_details_shown());
    library_unheard(); library_heard_done(); library_remove(to); remove(to); ui_library_changed(); run(200);
    ui_details_open(one); run(100); OK(!sees("FILE 1") && !sees("COPIES")); tap_text("CLOSE"); run(100);
}

static void finding(uint32_t clip)
{
    static media_info_t mi;
    lib_track_t t;
    ui_show_browse(); run(300);
    const uint32_t with = library_find_song("Winter Parade", "Echo Park") != LIB_NONE ? library_find_song("Winter Parade", "Echo Park") : 0;
    ui_details_open(with); run(100); covers(); run(300); shot("info_cover"); OK(!sees("no cover")); tap_text("CLOSE"); run(100);
    ui_details_open(clip); run(100); covers(); run(300); OK(sees("no cover")); OK(!sees("FIND ART") && !sees("FIND LYRICS"));        /* not known yet */
    NEED(library_get(clip, &t) && media_probe(t.path, &mi) == 0);
    ui_details_read(clip, &mi, NULL);
    ui_details_find(clip + 1, UI_ART, FIND_CAN, NULL); run(100); OK(!sees("FIND ART"));       /* another song's */
    ui_details_find(clip, UI_WORDS, FIND_CANT, "Timed"); run(100); OK(sees("Timed") && !sees("FIND LYRICS"));
    ui_details_find(clip, UI_WORDS, FIND_CAN, "none"); ui_details_find(clip, UI_ART, FIND_CAN, NULL); run(100); shot("find_both");
    s_last = -1; tap_text("FIND LYRICS"); OK(posted(TD_EVT_UI_FIND_WORDS) && *WITH(uint32_t) == clip);
    tap_text("FIND ART"); OK(posted(TD_EVT_UI_FIND_ART) && *WITH(uint32_t) == clip);
    ui_details_find(clip, UI_ART, FIND_BUSY, NULL); run(100); OK(!sees("FIND ART") && sees("SEARCHING")); tap_text("SEARCHING"); OK(quiet());
    test_art = (art_status_t){ ART_BUSY, clip, 0, false }; ui_art_show(); run(100); OK(!sees("Tap the right cover"));
    test_art.n = 2; ui_art_show(); run(100); shot("find_two"); OK(sees("Tap the right cover") && sees("Looking for more") && sees("1995") && !sees("1996"));
    test_art = (art_status_t){ ART_DONE, clip, ART_PICS, false }; ui_art_show(); run(100); shot("find_six"); OK(sees("1999") && !sees("Looking for more"));
    tap(MID(400), 150); run(100); OK(posted(TD_EVT_UI_ART) && *WITH(int32_t) == 1 && !sees("Tap the right cover") && ui_details_shown());
    ui_art_show(); run(100); tap_text("NONE OF THEM"); run(100); OK(posted(TD_EVT_UI_ART) && *WITH(int32_t) == -1);
    ui_details_find(clip, UI_ART, FIND_CANT, "Beside the song"); run(100); OK(sees("Beside the song") && !sees("SEARCHING"));
    ui_details_find(clip, UI_ART, FIND_BUSY, NULL); tap_text("CLOSE"); run(100); OK(!ui_details_shown() && posted(TD_EVT_UI_ART) && *WITH(int32_t) == -1);      /* nobody waits for it */
    ui_covers_changed(); run(200); OK(quiet());
    test_art = (art_status_t){ 0 };
}

static void names(uint32_t clip)
{
    const td_label_t *l = WITH(td_label_t);
    ui_show_history(); run(600); shot("name_history");
    tap_nth(LV_SYMBOL_EDIT, 1); run(300);                            /* the first is on WRITING */
    NEED(ui_name_open());
    s_last = -1;
    tap_text("Rehearsal"); shot("name_picked");
    tap(MID(650), 96); run(200); shot("name_place");
    tap(WIDE(60), 260); tap(WIDE(120), 210); tap(WIDE(190), 210);                      /* small letters, q, w */
    tap_text("SAVE"); run(300);
    OK(!ui_name_open());
    OK(posted(TD_EVT_UI_LABEL) && l->new_name && !l->tape && !strcmp(l->name, "Rehearsal") && !strcmp(l->place, "qw"));
    OK(library_find(l->path) != LIB_NONE);
    OK(library_label(l->path, l->name, "Kitchen", false));
    labels_used(LABEL_PLACE, "Kitchen");
    ui_library_changed(); run(300); shot("name_given");
    OK(sees("Rehearsal"));

    /* CANCEL changes nothing; neither does a name that is the same */
    ui_name_song(clip); run(300);
    OK(ui_name_open());
    s_last = -1;
    tap_text("CANCEL"); OK(!ui_name_open() && quiet());

    /* a tape */
    ui_show_browse(); run(400);
    view("TAPES"); run(500);
    tap_text(TAPE); run(600); shot("name_tape_case");
    tap_text(LV_SYMBOL_EDIT); run(300);
    OK(ui_name_open());
    s_last = -1;
    tap_text("Rehearsal"); tap_text("SAVE"); run(300);
    OK(posted(TD_EVT_UI_LABEL) && l->tape && !strcmp(l->path, TAPE) && !strcmp(l->name, "Rehearsal"));
    playlist_t made;
    NEED(playlist_rename(TD_TAPE_DIR, l->path, l->name, &made) == 0);
    OK(!strcmp(made.name, TAPE " Rehearsal"));
    ui_tape_named(l->path, made.name); run(300); shot("name_tape");
    tap_text("BACK TO RACK"); run(500);
    OK(sees("Rehearsal"));
}

static void deleting(void)
{
    const td_delete_t *d = WITH(td_delete_t);
    s_last = -1;
    tap_text(LV_SYMBOL_TRASH); run(300); shot("del_tapes");          /* on: every row has a bin */
    tap_nth(LV_SYMBOL_TRASH, 0); shot("del_tape_sure");
    OK(quiet() && sees("Delete " TAPE) && sees("3 songs"));
    tap_text("KEEP IT"); OK(quiet() && !sees("KEEP IT"));
    tap_nth(LV_SYMBOL_TRASH, 0); tap_text("ONLY THE TAPE");
    OK(posted(TD_EVT_UI_DELETE) && d->tape && !d->songs && !strcmp(d->path, TAPE " Rehearsal"));
    tap_nth(LV_SYMBOL_TRASH, 0); tap_text("TAPE AND SONGS");
    OK(posted(TD_EVT_UI_DELETE) && d->tape && d->songs);

    view("SONGS"); run(500); shot("del_songs");
    tap_nth(LV_SYMBOL_TRASH, 0); shot("del_song_sure");
    OK(quiet() && sees("off 1 tape"));                               /* a clip: it is on the tape */
    tap_text("DELETE");
    OK(posted(TD_EVT_UI_DELETE) && !d->tape && library_find(d->path) != LIB_NONE);

    /* in a tape's case */
    view("ALBUMS"); run(500); shot("del_albums");
    OK(sees("Open one: each song in it has a") && !sees("Tap a  "));        /* albums aren't deleted whole: it says where the bins are */
    tap_text("FM Summer"); run(600); shot("del_case"); OK(sees("Tap a  "));
    tap_nth(LV_SYMBOL_TRASH, 0); OK(quiet() && sees("Midnight Static?"));
    tap_text("DELETE");
    OK(posted(TD_EVT_UI_DELETE) && strstr(d->path, "Midnight Static"));
    OK(library_remove(d->path));
    ui_library_changed(); run(400); shot("del_after");
    OK(!sees("Midnight Static") && sees("Porch Light"));
}

/* it asks for a scan while the drawer is open, and for the end of it after */
static void speakers(void)
{
    s_cfg.output = OUT_BT;
    ui_set_speaker(NULL, false);
    ui_show_browse(); run(400);
    state(DECK_SPEAKER_PICK, TD_PLAY_STOPPED);
    /* its button has the deck's list; only FIND ANOTHER opens the dial */
    ui_speakers_clear(true); run(300); OK(!ui_speakers_open() && !sees("NO SPEAKER"));          /* no button for them here: the deck has it */
    const td_peer_t some[] = { { .name = "This device" }, { .bda = { 1, 2, 3, 4, 5, 6 }, .name = "Kitchen Speaker" } };
    ui_pick_speaker(some, 2); run(300); shot("lib_outputs"); OK(sees("FIND ANOTHER"));
    tap_text("This device"); OK(posted(TD_EVT_UI_CONNECT_SPEAKER) && !strcmp(WITH(td_peer_t)->name, "This device")); run(200); OK(!sees("FIND ANOTHER"));
    ui_pick_speaker(some, 2); run(200); tap_text("FIND ANOTHER"); OK(posted(TD_EVT_UI_FIND_SPEAKER));
    ui_find_speaker(); run(300); OK(ui_speakers_open());
    tap(600, 24); run(300); OK(!ui_speakers_open());                 /* while the dial is open its button shows, and puts it away */
    ui_find_speaker(); run(300);
    const td_peer_t kitchen = { .bda = { 1, 2, 3, 4, 5, 6 }, .rssi = -60, .name = "Kitchen Speaker" }, me = { .name = "This device", .rssi = -40 };
    td_peer_t porch = { .bda = { 9, 8, 7, 6, 5, 4 }, .rssi = -70 };
    ui_speaker_found(&me); ui_speaker_found(&kitchen);
    ui_speaker_found(&porch);                                        /* without a name at first */
    strcpy(porch.name, "Porch"); ui_speaker_found(&porch);
    run(1200); shot("spk_found");
    OK(sees("Kitchen Speaker") && sees("Porch") && sees("This device"));
    s_last = -1;
    run(9000); OK(quiet());
    ui_speakers_done(); run(700); OK(quiet());
    run(1000); OK(posted(TD_EVT_UI_SCAN) && *WITH(bool));
    for (int i = 0; i < 3; i++) { ui_speakers_scanning(); run(200); ui_speaker_found(&kitchen); run(9500); ui_speakers_done(); }
    run(300); shot("spk_one_gone");
    OK(sees("Kitchen Speaker") && !sees("Porch") && sees("This device"));
    s_last = -1;
    tap_text("Kitchen Speaker"); OK(posted(TD_EVT_UI_CONNECT_SPEAKER) && !strcmp(WITH(td_peer_t)->name, "Kitchen Speaker"));
    ui_speakers_scanning(); run(2000);
    ui_set_speaker("Kitchen Speaker", true); run(300);
    OK(!ui_speakers_open()); shot("spk_connected");
    s_last = -1; run(1500); OK(posted(TD_EVT_UI_SCAN) && !*WITH(bool));
    /* it drops out: its name stays, for it is waited for */
    ui_last_speaker("Patio"); ui_set_speaker(NULL, false); run(300); OK(!sees("NO SPEAKER")); shot("spk_waiting");
    ui_speakers_done(); run(5000); OK(quiet());
}

/* an album with songs of several artists says whose each one is; one artist's doesn't */
static void several(void)
{
    put("KIIS FM", "Man I Need", "Olivia Dean", "KIIS FM", "Radio", 190, false, NULL); put("KIIS FM", "Babydoll", "Jamie Miller with a name that is far too long for it", "KIIS FM", "Radio", 200, false, NULL);
    ui_library_changed(); ui_show_browse(); run(500); view("ALBUMS"); run(500);
    tap_text("KIIS FM"); run(600); shot("lib_case_several"); OK(sees("Various artists") && sees("Olivia Dean") && sees("Jamie Mil"));
    tap_text("BACK TO RACK"); run(500);
    tap_text("Saltwater Tapes"); run(600); OK(sees("Harbour Lights") && !sees("\xC2\xB7  Seafoam Sister")); tap_text("BACK TO RACK"); run(500);
}

/* an album of another Tape Deck: paler while that one isn't here */
extern _Bool s_reach;
static void lent(void)
{
    lib_track_t *l = calloc(1, sizeof *l);
    snprintf(l->path, sizeof l->path, LIB_LENT "3f5fc00f-76c8-5b15-b434-eab50058e178"); strcpy(l->title, "Far away"); strcpy(l->artist, "Aaa Other"); strcpy(l->album, "Aaa Lent"); l->duration_ms = 61000; l->mtime = 1; l->format = 3; l->served = true;
    library_lend_begin(); OK(library_serve(l, 1) == 1); library_lend_end();
    view("ALBUMS"); run(500); shot("lent"); OK(sees("Aaa Lent") && sees("Aaa Other"));
    s_reach = false; ui_library_changed(); run(300); shot("lent_away"); OK(sees("Aaa Lent"));
    tap_text("Aaa Lent"); run(400); shot("lent_case"); OK(sees("Far away") && !sees("DOWNLOAD"));
    s_reach = true; library_lend_begin(); library_lend_end(); ui_library_changed(); run(300); view("ALBUMS"); run(300); OK(!sees("Aaa Lent"));
    free(l);
}

/* More artists than the rack holds at once: it reads on as it turns, both ways, entered at a letter or at the start, and rests at the ends */
static void long_rack(void)
{
    char n[40], t[40];
    for (int i = 0; i < 60; i++) { snprintf(n, sizeof n, "Zed %02d", i); snprintf(t, sizeof t, "Zed Song %02d", i); put("Zeds", t, n, "Zed Album", "Zed", 100 + i, false, NULL); }
    ui_library_changed(); ui_show_browse(); run(500); view("ARTISTS"); run(500);
    OK(!sees("Zed 20"));
    tap(WIDE(737), 408); run(600); shot("rack_letter"); OK(sees("Zed 00") && sees("Zed 06") && sees("Winter Parade") && !sees("Zed 14"));        /* Z; the sides beside it show too */
    for (int i = 1; i <= 5; i++) { tap(MID(700), 220); run(900); snprintf(n, sizeof n, "Zed %02d", 7 * i); snprintf(t, sizeof t, "Zed %02d", 7 * i + 6); OK(sees(n) && sees(t)); }
    shot("rack_on");
    for (int i = 4; i >= 0; i--) { tap(MID(100), 220); run(900); snprintf(n, sizeof n, "Zed %02d", 7 * i); snprintf(t, sizeof t, "Zed %02d", 7 * i + 6); OK(sees(n) && sees(t)); }
    tap(MID(100), 220); run(900); OK(!sees("Zed 14") && sees("Winter Parade"));                     /* before the letter: what is filed before it */
    for (int i = 0; i < 12; i++) { tap(MID(100), 220); run(500); }                                  /* at the start it rests */
    shot("rack_start"); OK(!sees("Zed 20") && pixel(MID(480), 62).red > 200);
    tap(WIDE(737), 408); run(600);
    for (int i = 0; i < 14; i++) { tap(MID(700), 220); run(500); }                                  /* and at the end */
    shot("rack_end"); OK(sees("Zed 59") && sees("Zed 56") && !sees("Zed 48"));
    tap(WIDE(61), 408); run(600); OK(!sees("Zed 20") && pixel(MID(480), 62).red > 200);               /* #: the first of all */
    view("SONGS"); run(500); tap(WIDE(737), 408); run(600); OK(sees("Zed Song 00") && sees("Zed Song 06"));
    tap(MID(700), 220); run(900); OK(sees("Zed Song 07"));
    tap_text("Zed Song 08"); run(300);
    OK(posted(TD_EVT_UI_PLAY_LIST) && WITH(td_list_req_t)->npicks == 1 && WITH(td_list_req_t)->picks[0].by == PICK_ALL && !strcmp(library_title(WITH(td_list_req_t)->first, LIB_ROOM), "Zed Song 08"));
    view("ALBUMS"); run(500); tap(WIDE(737), 408); run(600); OK(sees("Zed Album") && sees("Various artists"));
    view("GENRES"); run(500); tap(WIDE(737), 408); run(600); OK(sees("60 songs"));
    shot("rack_genre"); OK(pixel(MID(480), 62).red > 200);                 /* few of them: the side in front has them */
    tap_text("Zed"); run(600); OK(sees("Zed Song 0"));                           /* its one album, opened */
}

int main(void)
{
    start();
    uint32_t mic[3];
    shelves(); view("ALBUMS"); run(500); maker();
    searching();
    clips(mic);
    ui_library_changed();
    details(mic[2]);
    finding(mic[2]);
    twins();
    names(mic[2]);
    deleting();
    several();
    speakers();
    scapes();
    lent();
    long_rack();
    return done("library");
}
