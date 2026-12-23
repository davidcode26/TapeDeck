/* The animated picture in the README: the deck playing, then recording a phone. The song and the sound are made up. See film.sh. */
#include "pages.h"

#define FRAME_MS 80
static uint32_t s_total, s_track;
uint32_t recorder_elapsed_ms(void) { return s_total; }
uint32_t recorder_track_ms(void)   { return s_track; }

/* 0.1 dBFS: a beat twice a second, a stronger one every other time, and something in between */
static int16_t sound(uint32_t ms, int loud)
{
    const uint32_t beat = ms / 500, in = ms % 500, off = (ms + 250) % 500;
    const int a = -(beat & 1 ? 45 : 5) - (int)in / 3, b = -90 - (int)(beat * 7 % 5) * 12 - (int)off / 4;
    return (int16_t)((a > b ? a : b) - loud);
}
static void film(int frames, int loud, bool rec)
{
    static int no;
    static uint32_t ms;
    for (int i = 0; i < frames; i++) {
        for (int k = 0; k < FRAME_MS / 10; k++) { ms += 10; s_level = sound(ms, loud); if (rec) { s_total += 10; s_track += 10; } run(10); }
        if (!rec) ui_set_play_pos(s_heard += FRAME_MS);
        char name[16];
        snprintf(name, sizeof name, "%03d", no++);
        shot(name);
    }
}
static void cover(const char *name)
{
    char p[600];
    snprintf(p, sizeof p, "%s/%s.jpg", getenv("COVERS"), name);
    FILE *f = fopen(p, "rb");
    NEED(f);
    uint8_t *jpg = malloc(400000);
    ui_set_art(jpg, fread(jpg, 1, 400000, f));
    fclose(f);
}

int main(void)
{
    start();
    s_cfg.output = OUT_BT; s_cfg.rec_source = REC_SRC_PHONE; ui_settings_changed();
    ui_set_speaker("Kitchen Speaker", true);
    const uint32_t id = library_find_song("The Dial Tones", "Midnight Static");
    NEED(id != LIB_NONE);
    td_now_playing_t np = { .id = id, .title = "Midnight Static", .artist = "The Dial Tones", .album = "FM Summer", .duration_ms = 201000, .queue_pos = 0, .queue_len = 2 };
    uint32_t *q = malloc(2 * sizeof *q);
    q[0] = id; q[1] = library_find_song("The Dial Tones", "Porch Light Avenue in the Rain");
    queue_set(q, 2, id);
    ui_set_now_playing(&np); cover("sunset"); s_heard = 65000;
    state(DECK_PLAYING, TD_PLAY_PLAYING); s_level = -100; run(1500);
    film(56, 20, false);

    s_total = 754000; s_track = 41000;
    ui_set_source("My Phone");
    state(DECK_REC_STANDBY, TD_PLAY_STOPPED); state(DECK_RECORDING, TD_PLAY_STOPPED);
    ui_set_track(&(td_track_meta_t){ .title = "Low Tide Radio", .artist = "Seafoam Sister", .album = "Saltwater Tapes", .duration_ms = 214000, .position_known_from_start = true }); cover("ocean");
    run(700);
    film(56, 0, true);
    return s_bad;
}
