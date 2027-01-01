/* What there is to do with one song: its note, names, deleting, covers from the internet; soundscapes of one's own; finding a speaker. */
#include "pages.h"
#include "radio/art.h"
#include "ui/ui_width.h"

#define TAPE "Tape 07"

/* a soundscape of one's own: a scene, sliders, a length, a name */
static void kinds(void) { tap(280, 78); run(200); }
static void maker(void)
{
    const td_scape_t *s = WITH(td_scape_t);
    tap_text("NEW SOUNDSCAPE"); run(300); shot("scape_waves"); OK(sees("BETWEEN WAVES") && sees("Waves, 8 h") && quiet());
    tap_text("FOLLOW THE TIDE"); run(200); OK(sees("AUTO") && sees("Waves by the tide, 8 h")); shot("scape_tide");
    tap_text("SAVE & PLAY"); run(300); OK(posted(TD_EVT_UI_SCAPE) && s->play && s->sc.now && s->sc.scene == SCENE_SURF && s->sc.given == (1u << SURF_BOOM | 1u << SURF_FOAM | 1u << SURF_OPEN) && !sees("BETWEEN WAVES"));
    tap_text("NEW SOUNDSCAPE"); run(300); OK(!sees("Thunderstorm, 24 h")); kinds(); tap_text("THUNDER"); run(200); tap_text("49 DAYS"); run(200); OK(sees("Thunderstorm, 49 days") && sees("LIGHTNING AT")); shot("scape_storm");
    tap_text(LV_SYMBOL_PLUS); run(200); OK(sees("Thunderstorm, 49 days"));              /* no longer than that */
    tap_text(LV_SYMBOL_MINUS); run(200); OK(sees("Thunderstorm, 48 days")); tap_text("24 H"); tap_text(LV_SYMBOL_PLUS); run(200); OK(sees("Thunderstorm, 2 days")); tap_text(LV_SYMBOL_MINUS); tap_text(LV_SYMBOL_MINUS); run(200); OK(sees("Thunderstorm, 23 h 30 min"));
    tap_text("15 MIN"); for (int i = 0; i < 4; i++) { tap_text(LV_SYMBOL_MINUS); run(100); } OK(sees("Thunderstorm, 5 min")); tap_text(LV_SYMBOL_PLUS); run(100); OK(sees("Thunderstorm, 10 min"));
    s_last = -1; tap_text(LV_SYMBOL_OK "  SAVE"); run(300); OK(posted(TD_EVT_UI_SCAPE) && !s->play && s->sc.seconds == 600 && s->sc.scene == SCENE_RAIN && !strcmp(s->sc.title, "Thunderstorm, 10 min") && s->sc.from[RAIN_THUNDER] == 0.5f);
    tap_text("NEW SOUNDSCAPE"); run(300); OK(sees("Thunderstorm, 10 min"));        /* as the last one was */
    tap_text(LV_SYMBOL_EDIT); run(300); OK(sees("NAME THIS SOUNDSCAPE")); shot("scape_name"); tap_text("CANCEL"); run(300);
    kinds(); shot("scape_kinds"); OK(sees("STEADY RAIN")); tap(400, UI_UP_H - 60); run(200); OK(!sees("STEADY RAIN") && sees("Thunderstorm, 10 min"));     /* beside it: nothing changes */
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
    for (int i = 2; i >= 0; i--) { char p[200]; snprintf(p, sizeof p, TD_LIB_DIR "/Soundscapes/%s.scape", scene[i]); remove(p); }
}

/* an album without a picture, until a song of it is played from another deck and brings one */
static void offered(void)
{
    static uint16_t px[THUMB_L * THUMB_L];
    uint32_t id = 0;
    for (int is = 0; is != -1; id += is != -1) { OK(id < library_count()); while (thumbs_work()) { } thumbs_get(id, false, px); while (thumbs_work()) { } is = thumbs_get(id, false, px); }
    char p[300]; snprintf(p, sizeof p, "%s/sunset.jpg", getenv("COVERS"));
    FILE *f = fopen(p, "rb"); OK(f);
    static uint8_t img[200000]; const size_t len = fread(img, 1, sizeof img, f); fclose(f);
    const uint32_t n = thumbs_offered();
    thumbs_offer(id, img, len); thumbs_work();
    OK(thumbs_get(id, false, px) == 1 && thumbs_get(id, true, px) == 1 && thumbs_offered() == n + 1);
    thumbs_offer(id, img, len); thumbs_work(); OK(thumbs_offered() == n + 1);            /* it has one now */
    thumbs_offer(id, (const uint8_t *)"no picture", 10); thumbs_work(); OK(thumbs_get(id, false, px) == 1);
    const uint32_t g = thumbs_generation(); thumbs_retry_missing(); OK(thumbs_generation() != g && thumbs_offered() == n + 2);      /* rows that are on screen without one ask again */
}

/* the i in its circle on the deck */
static void details(uint32_t clip)
{
    static media_info_t mi;
    lib_track_t t;
    const uint32_t one = library_find_song("The Dial Tones", "Midnight Static");
    ui_set_last(one, 0); run(300); s_last = -1;
    ui_details_open(one); run(200);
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
    ui_details_open(clip); run(100); NEED(library_get(clip, &t));
    s_last = -1;
    snprintf(mi.date, sizeof mi.date, "2026-12-22T20:55:11"); snprintf(mi.source, sizeof mi.source, "KFJC 89.7");
    mi.kbps = 320; mi.vbr = true; mi.sample_rate = 44100; mi.has_cover = true;
    ui_details_read(clip, &mi, NULL); run(100); shot("info_recording");
    OK(!t.ours || sees("2026-12-22 20:55"));
    tap_text("NAME IT"); run(200); OK(!ui_details_shown() && ui_name_open());
    tap_text("CANCEL"); run(100);
    ui_details_open(clip); run(100); tap(240, 20); run(100); OK(!ui_details_shown());      /* beside it */
    s_last = -1;
}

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

/* FIND ART and FIND LYRICS on that note, and the covers to pick from */
extern art_status_t test_art;
static void finding(uint32_t clip)
{
    static media_info_t mi;
    lib_track_t t;
    ui_show_deck(); run(300);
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
    tap(340, UI_UP_H / 2 - 200); run(100); OK(posted(TD_EVT_UI_ART) && *WITH(int32_t) == 1 && !sees("Tap the right cover") && ui_details_shown());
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
    tap(240, 230); run(200); shot("name_place");
    const int k = UI_UP_H - UI_UP_KEYS;
    tap(36, k + 80); tap(72, k + 30); tap(114, k + 30);                      /* small letters, q, w */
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

}

/* off the card, from the song's note: after a question */
static void deleting(uint32_t clip)
{
    const td_delete_t *d = WITH(td_delete_t);
    ui_show_deck(); run(300);
    ui_details_open(clip); run(100); s_last = -1;
    tap_text("DELETE"); shot("del_song_sure"); OK(quiet() && sees("off 1 tape"));                /* a clip: it is on the tape */
    tap_text("KEEP IT"); OK(quiet() && !sees("KEEP IT") && ui_details_shown());
    tap_text("DELETE"); run(100); tap_text("DELETE");
    run(100); OK(posted(TD_EVT_UI_DELETE) && !d->tape && library_find(d->path) != LIB_NONE && !ui_details_shown());
}

/* it asks for a scan while the drawer is open, and for the end of it after */
static void speakers(void)
{
    s_cfg.output = OUT_BT;
    ui_set_speaker(NULL, false);
    ui_show_deck(); run(400);
    state(DECK_SPEAKER_PICK, TD_PLAY_STOPPED);
    ui_speakers_clear(true); run(300); OK(!ui_speakers_open());
    ui_find_speaker(); run(300); OK(ui_speakers_open());
    tap_text("BACK"); run(300); OK(!ui_speakers_open());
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
    ui_last_speaker("Patio"); ui_set_speaker(NULL, false); run(300); shot("spk_waiting");
    ui_speakers_done(); run(5000); OK(quiet());
}

int main(void)
{
    start();
    uint32_t mic[3];
    maker();
    clips(mic);
    ui_library_changed();
    details(mic[2]);
    finding(mic[2]);
    twins();
    names(mic[2]);
    deleting(mic[1]);
    speakers();
    scapes();
    offered();
    return done("song");
}
