/* The tape's case: opening it, swiping through the songs, the volume, and covers of every kind. */
#include "rig.h"

static bool at_rest(void) { return k.move == REST; }

static void covers(void)
{
    size_t n;
    uint8_t *b = cover_file("ocean", &n);
    for (size_t cut = 0; cut < n; cut += n / 60) artwork_free(artwork_make(b, cut));     /* mustn't crash; may be a part of it */
    srand(3);
    for (int i = 0; i < 150; i++) {
        uint8_t *d = malloc(n);
        memcpy(d, b, n);
        for (int j = 0; j < 8; j++) d[(size_t)rand() % (i % 2 ? n : 700)] = (uint8_t)rand();
        artwork_free(artwork_make(d, n));
        free(d);
    }
    OK(!artwork_make((const uint8_t *)"\x89PNG....", 8));
    free(b);
}

bool library_get(uint32_t id, lib_track_t *t)
{
    memset(t, 0, sizeof *t);
    if (id >= SONGS) return false;
    t->duration_ms = 200000;
    snprintf(t->title, sizeof t->title, "%s", k_song[id].title);
    snprintf(t->artist, sizeof t->artist, "%s", k_song[id].artist);
    snprintf(t->album, sizeof t->album, "%s", k_song[id].album);
    return true;
}

int main(void)
{
    covers();
    start();
    shot("deck");
    OK(!lv_obj_is_hidden(u.batt));

    OK(!ui_case_is_open());
    tap_on(ui_cassette_photo(u.cassette));
    run(600);
    OK(ui_case_is_open());
    OK(lv_obj_is_hidden(u.batt));                        /* it would lie on the picture */
    shot("case_opened");
    run(6500);
    OK(lv_obj_is_hidden(u.batt));
    shot("case");
    {   /* a soundscape of many days */
        const uint32_t was = u.meta.duration_ms, at = u.play_pos;
        u.meta.duration_ms = 49u * 86400000u; u.play_pos = u.meta.duration_ms - 60000; run(500); OK(lv_obj_get_width(k.fill) >= lv_obj_get_width(k.bar) - 1); shot("case_49_days");
        u.meta.duration_ms = was; u.play_pos = at; run(500);
    }

    /* a little way, and let go: it comes back */
    down(300, 200); drag(220, 205, 400);
    shot("case_drag");
    up(); run(400);
    OK(at_rest() && !s_keys[TD_KEY_FF] && lv_obj_is_hidden(k.cue));

    /* the next song; its cover comes a little later than its name */
    down(420, 200); drag(120, 210, 200); up();
    OK(s_keys[TD_KEY_FF] == 1);
    OK(!lv_obj_is_hidden(k.cue) && k.cue_dir == 1);
    run(150); shot("case_sign_next"); play(1, false); run(200); art(k_song[1].cover); run(600);
    OK(at_rest() && !strcmp(k.title, "Midnight Static"));
    shot("case_next");

    /* the one before */
    down(60, 200); drag(360, 210, 200); up();
    OK(s_jumps == 1 && s_jump_to == 0 && !lv_obj_is_hidden(k.cue) && k.cue_dir == -1);
    run(300); shot("case_sign_back"); play(0, true); run(600);
    OK(at_rest());

    /* before the first there is none: from the beginning */
    down(60, 200); drag(360, 210, 200); up(); run(500);
    OK(s_keys[TD_KEY_REW] == 1 && s_jumps == 1 && at_rest());

    /* the next one never comes */
    down(420, 200); drag(120, 210, 200); up(); run(1000);
    OK(k.move == AWAY);
    run(2500);
    OK(at_rest() && lv_obj_get_x(k.img) == CASE_X);

    /* up and down: the volume, and that is no tap */
    down(300, 300); drag(302, 180, 300);
    OK(s_keys[TD_KEY_VOL_UP] >= 4 && s_keys[TD_KEY_VOL_UP] <= 5);
    ui_set_volume(80); run(200);
    shot("case_volume");
    const int high = k.level;
    ui_set_volume(20); run(40); OK(k.level < high && k.level > 15 * COLUMN / 100);      /* on its way */
    run(2000); OK(!lv_obj_is_hidden(k.vsign) && k.level == 16 * COLUMN / 100);         /* as long as the finger is there */
    shot("case_volume_low");
    drag(302, 300, 300); up(); run(SIGN_MS / 2); OK(!lv_obj_is_hidden(k.vsign));
    run(SIGN_MS + FADE_MS); OK(lv_obj_is_hidden(k.vsign) && lv_obj_is_hidden(k.cue));
    ui_set_volume(0); run(100); OK(!lv_obj_is_hidden(k.vsign)); shot("case_volume_none"); run(1500); OK(lv_obj_is_hidden(k.vsign));
    OK(s_keys[TD_KEY_VOL_DOWN] >= 4 && ui_case_is_open());

    tap(60, UI_UP_H - 30);
    OK(s_keys[TD_KEY_PAUSE] == 1 && ui_case_is_open());
    deck(DECK_PAUSED, TD_PLAY_PAUSED); run(1600);
    OK(lv_obj_is_hidden(u.batt));
    shot("case_paused");
    deck(DECK_PLAYING, TD_PLAY_PLAYING);

    /* small, long names, none, wide, in between */
    for (uint32_t i = 2; i < SONGS; i++) {
        char name[24];
        play(i, true); run(2200);
        OK(at_rest() && !strcmp(k.title, k_song[i].title));
        snprintf(name, sizeof name, "case_song_%u", (unsigned)i);
        shot(name);
    }
    /* after the last there is none */
    const int ff = s_keys[TD_KEY_FF];
    run(300); down(420, 200); drag(20, 210, 200); up(); run(400);
    OK(at_rest() && s_keys[TD_KEY_FF] == ff && lv_obj_is_hidden(k.cue));
    ui_flash("Use the speaker's own volume buttons"); run(300);
    shot("case_message");

    tap(400, 200); run(500);
    OK(!ui_case_is_open() && !k.pic);
    OK(!lv_obj_is_hidden(u.batt));
    shot("deck_again");

    /* without a cover its empty place opens the case, too: the insert, and how far the song is */
    play(4, true); run(300);
    OK(!k.art);
    shot("deck_no_cover");
    tap_on(ui_cassette_photo(u.cassette)); run(900);
    OK(ui_case_is_open() && !strcmp(k.title, k_song[4].title));
    shot("case_no_cover");
    tap(400, 200); run(900);
    OK(!ui_case_is_open());

    /* the tape ends while it is open */
    play(3, true); run(300);
    shot("deck_long_names");
    tap_on(ui_cassette_photo(u.cassette)); run(500);
    OK(ui_case_is_open());
    deck(DECK_SPEAKER_PICK, TD_PLAY_STOPPED); run(500);
    OK(!ui_case_is_open() && !k.pic && k.art);            /* the tape stays in the deck */

    /* and so its case can be opened, but it stays on its song; the reels play it */
    deck(DECK_STOPPED, TD_PLAY_STOPPED); run(300);
    const int was_ff = s_keys[TD_KEY_FF], was_rew = s_keys[TD_KEY_REW], jumps = s_jumps, was_pause = s_keys[TD_KEY_PAUSE];
    tap_on(ui_cassette_photo(u.cassette)); run(600);
    OK(ui_case_is_open() && !strcmp(k.title, k_song[3].title));
    shot("case_stopped");
    down(420, 200); drag(20, 210, 200); up(); run(400);
    down(40, 200); drag(440, 210, 200); up(); run(400);
    OK(at_rest() && lv_obj_is_hidden(k.cue) && s_keys[TD_KEY_FF] == was_ff && s_keys[TD_KEY_REW] == was_rew && s_jumps == jumps);
    run(6000); shot("case_stopped_later");
    OK(!strcmp(lv_label_get_text(k.text), "STOPPED"));
    tap(60, UI_UP_H - 30);
    OK(s_keys[TD_KEY_PLAY] == 1 && s_keys[TD_KEY_PAUSE] == was_pause && ui_case_is_open());
    deck(DECK_SPEAKER_PICK, TD_PLAY_STOPPED); run(200); deck(DECK_PLAYING, TD_PLAY_PLAYING); run(300);
    OK(ui_case_is_open());
    deck(DECK_STOPPED, TD_PLAY_STOPPED); run(500);
    OK(!ui_case_is_open());

    /* a song heard in the room: a microphone in place of the A, as on the label; the A again for the tape that is in */
    ui_set_nearby(k_song[1].title, k_song[1].artist, 1); art("sunset"); run(300);
    tap_on(ui_cassette_photo(u.cassette)); run(900);
    OK(ui_case_is_open() && k.heard && !strcmp(k.title, k_song[1].title));
    /* how far it is: once that is known, and then it moves with the room */
    OK(lv_obj_get_width(k.fill) == 0);
    ui_set_heard_words(NULL, FIND_CANT, 100000); run(300);
    const int half = lv_obj_get_width(k.fill); OK(abs(half - lv_obj_get_width(k.bar) / 2) <= 2); shot("case_heard");
    run(20000); OK(lv_obj_get_width(k.fill) > half);
    run(100000); OK(lv_obj_get_width(k.fill) == lv_obj_get_width(k.bar));      /* not beyond its end */
    ui_set_nearby(NULL, "", LIB_NONE); art("grey"); run(900);
    OK(ui_case_is_open() && !k.heard && !strcmp(k.title, k_song[3].title)); shot("case_heard_over");
    tap(400, 200); run(900); OK(!ui_case_is_open());

    /* and for whatever else is on: a recording, the radio, or an empty deck */
    ui_set_state(DECK_RECORDING); OK(!k.art); art("sunset"); run(300);
    shot("deck_recording");
    tap_on(ui_cassette_photo(u.cassette)); run(900);
    OK(ui_case_is_open() && !strcmp(lv_label_get_text(k.text), "RECORDING"));
    shot("case_recording");
    const int rec_ff = s_keys[TD_KEY_FF], rec_rew = s_keys[TD_KEY_REW];
    down(420, 200); drag(20, 210, 200); up(); run(3000);
    down(40, 200); drag(440, 210, 200); up(); run(3000);
    OK(at_rest() && s_keys[TD_KEY_FF] == rec_ff && s_keys[TD_KEY_REW] == rec_rew);
    tap(400, 200); run(900); OK(!ui_case_is_open());
    const uint32_t had = u.song_id;
    u.song_id = LIB_NONE; ui_set_state(DECK_STOPPED); art(NULL); run(300);
    tap_on(ui_cassette_photo(u.cassette)); run(900);
    OK(ui_case_is_open());
    shot("case_empty");
    tap(400, 200); run(900); OK(!ui_case_is_open());
    u.song_id = had;

    /* opened and closed at every moment */
    ui_set_state(DECK_PLAYING);
    for (int i = 0; i < 30; i++) { play((uint32_t)i % 4, true); run(60); tap_on(ui_cassette_photo(u.cassette)); run(i * 17 % 500); tap(400, 200); run(i * 29 % 400); }
    run(1000); ui_show_deck(); run(500);
    OK(!k.pic);

    /* from the search to the settings goes across a corner: where neither of them is, it is dark, not LVGL's white */
    u.scr_find = lv_obj_create(NULL); u.scr_settings = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(u.scr_find, C_FACE, 0); lv_obj_set_style_bg_color(u.scr_settings, C_FACE, 0);
    lv_screen_load(u.scr_find); run(100); go(u.scr_settings);
    for (int i = 0; i < 25; i++) { run(10); lv_refr_now(NULL); int light = 0; for (int p = 0; p < s_w * s_h; p++) light += s_px[p] == 0xFFFF; OK(!light); }
    OK(lv_screen_active() == u.scr_settings);

    printf("case: %s\n", s_bad ? "FAILED" : "ok");
    return s_bad != 0;
}
