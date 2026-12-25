#pragma once
/*
 * The deck itself, with a pretended queue of songs and without the other pages (pages.h has those). ui.c and ui_case.c are
 * included, not linked, because the checks look at what is inside them.
 */
#include "ui/ui_case.c"
#undef F14
#undef F20
#include "ui/ui.c"
#include <stdio.h>
#include <stdlib.h>

#include "screen.h"

/* ---- the songs, and what the screen asks of the rest of the deck ---- */
static const struct { const char *title, *artist, *album, *cover; } k_song[] = {
    { "Low Tide Radio", "Seafoam Sister", "Saltwater Tapes", "ocean" },
    { "Midnight Static", "The Dial Tones", "FM Summer", "sunset" },
    { "Neon Glass", "Neon Arcade", "Neon Glass", "small_200" },
    { "The Extraordinarily Long Song Title That Goes On (Remastered)", "Björk & The Philharmonic Orchestra of Reykjavík", "Everything We Ever Recorded, Volume Two", "grey" },
    { "No Cover At All", "Nobody", "Nothing", NULL },
    { "Wide", "Video Rip", "Internet", "wide" },
    { "Middle", "Three Fifty", "Pixels", "middle_350" },
};
#define SONGS ((uint32_t)(sizeof k_song / sizeof *k_song))
static uint32_t s_song, s_jump_to;
static int s_keys[32], s_jumps, s_posted[256];

bool        library_has(uint32_t id) { return id < SONGS; }
bool        library_served(uint32_t id) { (void)id; return false; }
const char *library_title(uint32_t id, char *out) { snprintf(out, LIB_TITLE_MAX, "%s", id >= SONGS ? "" : k_song[id].title); return out; }
void library_reading(bool on) { (void)on; }
const char *library_text(uint32_t id, lib_text_t w) { return id >= SONGS ? "" : w == LIB_ARTIST ? k_song[id].artist : k_song[id].album; }
uint32_t    queue_pos(void) { return s_song; }
uint32_t    queue_id(uint32_t p) { return p < SONGS ? p : QUEUE_NONE; }
uint32_t    queue_next(uint8_t repeat, bool user) { (void)repeat; (void)user; return s_song + 1 < SONGS ? s_song + 1 : QUEUE_NONE; }
bool        queue_ahead(uint32_t n, uint32_t *at, uint32_t *id) { *at = *id = s_song + 1 + n; return *at < SONGS; }
void        queue_view(uint8_t repeat, queue_view_t *v) { v->len = SONGS; v->pos = s_song; v->ahead = SONGS - 1 - s_song; v->next = queue_next(repeat, false); }
void        player_look(uint32_t at, uint32_t rows) { (void)at; (void)rows; }
bool        queue_whole(void) { return true; }
void        player_jump(uint32_t at, uint32_t id) { (void)id; s_jumps++; s_jump_to = at; }
void        td_wind(int dir) { (void)dir; }
void        td_key(td_key_t k, bool held) { (void)held; s_keys[k]++; }
esp_err_t   td_post(td_event_id_t id, const void *d, size_t n) { (void)d; (void)n; if ((unsigned)id < 256) s_posted[id]++; return ESP_OK; }
bool        board_battery_read(board_battery_t *b) { memset(b, 0, sizeof *b); b->percent = 84; return true; }
deck_settings_t *app_settings(void) { static deck_settings_t s; return &s; }

static uint8_t *cover_file(const char *name, size_t *n)        /* malloc'd */
{
    char p[600];
    snprintf(p, sizeof p, "%s/%s.jpg", getenv("COVERS"), name);
    FILE *f = fopen(p, "rb");
    NEED(f);
    uint8_t *b = malloc(400000);
    *n = fread(b, 1, 400000, f);
    fclose(f);
    return b;
}

static void art(const char *name)
{
    size_t n = 0;
    uint8_t *b = name ? cover_file(name, &n) : NULL;
    ui_set_art(b, n);                                    /* takes it */
}

static void now_playing(const char *title, const char *artist, const char *album)
{
    td_now_playing_t np = { .id = s_song, .queue_pos = s_song, .queue_len = SONGS, .duration_ms = 232000 };
    snprintf(np.title, sizeof np.title, "%s", title);
    snprintf(np.artist, sizeof np.artist, "%s", artist);
    snprintf(np.album, sizeof np.album, "%s", album);
    snprintf(np.route, sizeof np.route, "AAC");
    ui_set_now_playing(&np);
}

static void play(uint32_t i, bool with_cover)
{
    s_song = i;
    now_playing(k_song[i].title, k_song[i].artist, k_song[i].album);
    if (with_cover) art(k_song[i].cover);
}

static void deck(deck_state_t s, td_play_state_t p) { ui_set_state(s); ui_set_play_state(p); }

static void start(void)
{
    NEED(ui_init() == ESP_OK);
    ui_show_deck();
    deck(DECK_PLAYING, TD_PLAY_PLAYING);
    play(0, true);
    ui_set_play_pos(134000);
    run(500);
}
