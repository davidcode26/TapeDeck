/* The library: its shelves, names, deleting, and the drawer with the speakers. */
#include "pages.h"

#define TAPE "Tape 07"

static void shelves(void)
{
    ui_show_browse(); run(900); covers(); shot("lib_first");
    OK(!net_wanted().need);
    tap_text("ARTISTS"); run(500); covers(); shot("lib_artists");
    OK(sees("Seafoam Sister") && sees("Winter Parade"));
    tap_text("GENRES"); run(500);
    OK(sees("Synthwave") && sees("2 songs"));
    tap_text("SONGS"); run(500); covers(); shot("lib_songs");
    OK(sees("Analog Hearts") && !sees("Synthwave"));
    tap_text("ALBUMS"); run(500);
    OK(sees("FM Summer"));
    /* however it is swiped, it stops where something is: a gap would look as if everything was gone */
    for (int i = 1; i < 8; i++) {
        const bool left = i & 1;
        down(left ? 560 : 240, 220); drag(left ? 560 - 40 * i : 240 + 40 * i, 220, 120); up(); run(2500);
        const lv_color_t c = pixel(480, 62);            /* the paper of the first tape on the side in front */
        OK(c.red > 200 && c.green > 200);
    }
    tap_text("HISTORY"); OK(posted(TD_EVT_UI_HISTORY));
    tap_text("SHUFFLE"); OK(posted(TD_EVT_UI_SHUFFLE));

    /* a case, and back into the rack */
    tap_text("FM Summer"); run(600); covers(); shot("lib_case");
    OK(sees("Midnight Static") && sees("ADD TO MIX"));
    tap_text("Porch Light"); run(300);
    OK(posted(TD_EVT_UI_PLAY_LIST) && WITH(td_list_req_t)->n == 2 && !strcmp(library_text(WITH(td_list_req_t)->first, LIB_TITLE), "Porch Light Avenue in the Rain"));
    tap_text("ADD TO MIX"); OK(sees("IN YOUR MIX"));
    tap_text("PUT BACK"); run(500);
    OK(!sees("Midnight Static") && sees("YOUR MIX")); shot("lib_mix");
    tap_text("SAVE TAPE"); OK(posted(TD_EVT_UI_SAVE_LIST) && WITH(td_list_req_t)->n == 2);
}

/* the i in its circle: on the deck, in an album and on the shelf of songs */
static void details(uint32_t clip)
{
    static media_info_t mi;
    lib_track_t t;
    ui_show_browse(); run(400);
    tap_text("SONGS"); run(500); shot("info_songs");
    s_last = -1;
    tap(502, 224); run(200);
    OK(ui_details_shown() && posted(TD_EVT_UI_DETAILS));
    const uint32_t id = *WITH(uint32_t);
    NEED(library_get(id, &t) && sees(t.title)); shot("info_opens");
    NEED(media_probe(t.path, &mi) == 0);
    ui_details_read(clip == id ? id + 1 : clip, &mi); OK(!sees("RECORDED") && !sees("DATE"));      /* of another song: too late */
    ui_details_read(id, &mi); run(100); shot("info_read");
    OK(sees("RECORDED") || sees("DATE"));
    ui_details_read(id, NULL); OK(sees("It can't be read"));
    tap_text("CLOSE"); run(100); OK(!ui_details_shown() && quiet());
    ui_details_read(id, &mi);                                        /* it has been closed */
    tap_text("ALBUMS"); run(500);
    ui_details_open(clip); run(100); NEED(library_get(clip, &t));
    s_last = -1;
    snprintf(mi.date, sizeof mi.date, "2026-12-22T20:55:11"); snprintf(mi.source, sizeof mi.source, "KFJC 89.7");
    mi.kbps = 320; mi.vbr = true; mi.sample_rate = 44100; mi.has_cover = true;
    ui_details_read(clip, &mi); run(100); shot("info_recording");
    OK(!t.ours || sees("2026-12-22 20:55"));
    tap_text("NAME IT"); run(200); OK(!ui_details_shown() && ui_name_open());
    tap_text("CANCEL"); run(100);
    ui_details_open(clip); run(100); tap(20, 240); run(100); OK(!ui_details_shown());      /* beside it */
    s_last = -1;
}

static void names(uint32_t clip)
{
    const td_label_t *l = WITH(td_label_t);
    ui_show_history(); run(600); shot("name_history");
    tap_nth(LV_SYMBOL_EDIT, 1); run(300);                            /* the first is on WRITING */
    NEED(ui_name_open());
    s_last = -1;
    tap_text("Rehearsal"); shot("name_picked");
    tap(650, 96); run(200); shot("name_place");
    tap(60, 260); tap(120, 210); tap(190, 210);                      /* small letters, q, w */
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
    tap_text("TAPES"); run(500);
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
    tap_text("PUT BACK"); run(500);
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

    tap_text("SONGS"); run(500); shot("del_songs");
    tap_nth(LV_SYMBOL_TRASH, 0); shot("del_song_sure");
    OK(quiet() && sees("off 1 tape"));                               /* a clip: it is on the tape */
    tap_text("DELETE");
    OK(posted(TD_EVT_UI_DELETE) && !d->tape && library_find(d->path) != LIB_NONE);

    /* in a tape's case */
    tap_text("ALBUMS"); run(500);
    tap_text("FM Summer"); run(600); shot("del_case");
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
    ui_speakers_clear(true); run(300); OK(!ui_speakers_open() && sees("NO SPEAKER"));
    s_last = -1; tap(600, 24); OK(posted(TD_EVT_UI_SPEAKERS));
    const td_peer_t some[] = { { .name = "This device" }, { .bda = { 1, 2, 3, 4, 5, 6 }, .name = "Kitchen Speaker" } };
    ui_pick_speaker(some, 2); run(300); shot("lib_outputs"); OK(sees("FIND ANOTHER"));
    tap_text("This device"); OK(posted(TD_EVT_UI_CONNECT_SPEAKER) && !strcmp(WITH(td_peer_t)->name, "This device")); run(200); OK(!sees("FIND ANOTHER"));
    ui_pick_speaker(some, 2); run(200); tap_text("FIND ANOTHER"); OK(posted(TD_EVT_UI_FIND_SPEAKER));
    ui_find_speaker(); run(300); OK(ui_speakers_open());
    tap(600, 24); run(300); OK(!ui_speakers_open());                 /* the button puts the dial away */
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
    ui_last_speaker("Patio"); ui_set_speaker(NULL, false); run(300); OK(sees("Patio...") && !sees("NO SPEAKER")); shot("spk_waiting");
    ui_speakers_done(); run(5000); OK(quiet());
}

int main(void)
{
    start();
    uint32_t mic[3];
    shelves();
    clips(mic);
    ui_library_changed();
    details(mic[2]);
    names(mic[2]);
    deleting();
    speakers();
    return done("library");
}
