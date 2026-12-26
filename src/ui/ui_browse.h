#pragma once
/*
 * The library screen: a turning cassette carousel with cover thumbnails, sorted by artist, album,
 * genre or song, plus the recorded tapes. Drag or flick to turn it, tap a tape to open it, pull
 * its tab to add it to a mix. Speakers are in a drawer on the right. Everything on screen is
 * recycled, so the library's size doesn't matter. Build and calls happen under the display lock
 * (ui.c takes it).
 */
#include "lvgl.h"
#include "app/app_events.h"

lv_obj_t *ui_browse_create(void);                 /* screen object */
void      ui_browse_mix_add(pick_by_t by, const char *name, uint32_t song);     /* one more on the mix: name, or a song (then LIB_NONE isn't it) */
void      ui_browse_reload(void);                 /* library changed */
void      ui_browse_covers(void);                 /* those without a cover ask again */
void      ui_browse_server(void);                 /* the music server was connected or disconnected */
void      ui_browse_tape_named(const char *old, const char *name);
void      ui_browse_note(const char *msg);        /* shown in the tray for a few seconds */
void      ui_browse_mark_playing(uint32_t id);    /* LIB_NONE = nothing */
void      ui_browse_set_modes(bool shuffle, uint8_t repeat);
void      ui_browse_speakers_clear(bool scanning);
void      ui_browse_speaker_found(const td_peer_t *p);
void      ui_browse_scanning(void);
void      ui_browse_scan_done(void);
bool      ui_browse_speakers_open(void);
void ui_browse_speakers_show(void);
void      ui_browse_set_output(const char *text);      /* what the deck's own output button says */
void      ui_browse_set_speaker(const char *name, bool connected);   /* name NULL: none */
