/* As stubs.c, for the tests with all the pages: what they call, but none of these tests needs. The music server isn't there. */
#include <string.h>
#include <stdint.h>
#define NOTHING(f) intptr_t f(void); intptr_t f(void) { return 0; }

_Bool s_reach = 1;                                     /* the other Tape Decks are here */
char stub_gone[40];                                      /* a deck that isn't here */
_Bool decks_reach_name(const char *name); _Bool decks_reach_name(const char *name) { return !!strcmp(name, stub_gone); }
_Bool decks_reach(uint32_t id); _Bool decks_reach(uint32_t id) { (void)id; return s_reach; }
NOTHING(decks_song)
int s_ear;                                             /* the ear button */
void ear_ask(_Bool on); void ear_ask(_Bool on) { s_ear = on; }
int ear_asked(void); int ear_asked(void) { return s_ear; }
uint32_t s_left_n; int s_left_is;                      /* 1: so many are left, 2: none, and it is so sure */
int s_left_sure;
_Bool ear_left(uint32_t *n, int *sure); _Bool ear_left(uint32_t *n, int *sure) { *n = s_left_is == 2 ? 0 : s_left_n; *sure = s_left_is == 2 ? s_left_sure : 0; return s_left_is; }
NOTHING(app_heard_here)
NOTHING(app_volume)
NOTHING(bt_source_last_name)
NOTHING(board_backlight)
NOTHING(board_display_lock)
NOTHING(board_display_unlock)
NOTHING(board_has_volume_keys)
NOTHING(board_panel)
NOTHING(jobs_cancel)
NOTHING(jobs_clear_done)
NOTHING(jobs_hold)
NOTHING(jobs_pause)
NOTHING(jobs_paused)
NOTHING(jobs_retry)
NOTHING(radio_is_song)
NOTHING(radio_trouble)
NOTHING(rec_lamp_blue)
NOTHING(rec_lamp_set)
NOTHING(recorder_elapsed_ms)
NOTHING(recorder_saved_count)
NOTHING(recorder_track_ms)
NOTHING(sub_address)
NOTHING(sv_album)
NOTHING(sv_album_count)
NOTHING(sv_ask_albums)
NOTHING(sv_connect)
NOTHING(sv_connected)
NOTHING(sv_cover)
NOTHING(sv_disconnect)
NOTHING(sv_find)
NOTHING(sv_forget)
NOTHING(sv_found)
NOTHING(sv_found_count)
NOTHING(sv_get)
NOTHING(sv_get_info)
NOTHING(sv_get_state)
NOTHING(sv_get_stop)
NOTHING(sv_has)
NOTHING(sv_login)
NOTHING(sv_open)
NOTHING(sv_server)
NOTHING(sv_song)
NOTHING(sv_song_count)
NOTHING(sv_state)
NOTHING(sv_tape)
NOTHING(sv_tape_count)
NOTHING(sv_tape_get)
NOTHING(sv_tape_songs)
NOTHING(sv_tidy)
NOTHING(sv_tidy_count)
NOTHING(sv_tidy_gone)
NOTHING(sv_tidy_look)
NOTHING(sv_tried)

/* covers from the internet: test_song.c says how many there are, in how it goes on (art.h) */
#include "radio/art.h"
#include <stdio.h>
art_status_t test_art;
void art_status(art_status_t *o) { *o = test_art; }
bool art_picture(int i, uint16_t *px, char *title, char *about, size_t cap)
{
    if (i >= test_art.n) return false;
    for (int k = 0; px && k < THUMB_L * THUMB_L; k++) px[k] = (uint16_t)(0x1234 * (i + 1) + k / THUMB_L);
    snprintf(title, cap, i & 1 ? "Seafoam Sister (Expanded Edition, with everything)" : "Seafoam Sister");
    snprintf(about, cap, "%d  •  Album", 1994 + i);
    return true;
}

#include <stdbool.h>
uint32_t s_printed, s_toprint;
bool twins_count(uint32_t *done, uint32_t *all);
bool twins_count(uint32_t *done, uint32_t *all) { *done = s_printed; *all = s_toprint; return s_toprint != 0; }
bool slicer_count(uint32_t *done, uint32_t *all);
bool slicer_count(uint32_t *done, uint32_t *all) { return twins_count(done, all); }
bool listener_count(uint32_t *done, uint32_t *all);
bool s_tabled = true, listener_tabled(void);
bool listener_tabled(void) { return s_tabled; }
uint32_t s_firsts, listener_firsts(void);
uint32_t listener_firsts(void) { return s_firsts; }
uint32_t s_ear_left, listener_left(void);
uint32_t listener_left(void) { return s_ear_left; }
bool listener_ask(const uint32_t *id, uint32_t n);
uint32_t s_ear_open; bool listener_open(uint32_t id), listener_waits(uint32_t id);
bool listener_open(uint32_t id) { s_ear_open = id; return true; }
bool listener_waits(uint32_t id) { return id == s_ear_open; }
bool listener_ask(const uint32_t *id, uint32_t n) { (void)id; s_ear_left = n; return true; }
uint32_t s_listened, s_to_hear, s_eta;
uint32_t listener_eta(void); uint32_t listener_eta(void) { return s_eta; }
bool listener_count(uint32_t *done, uint32_t *all) { *done = s_listened; *all = s_to_hear; return s_to_hear > 0; }
NOTHING(player_cover)
NOTHING(player_voice)
NOTHING(player_can_voice)
#ifdef TD_VOCALS
int vocals_here(void) { return 1; }                          /* the phone's screen has KARAOKE among the effects */
#endif
