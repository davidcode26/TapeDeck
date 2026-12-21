#pragma once
/*
 * The browse screen: the library on the left (scrolls through any number of
 * tracks with a small pool of recycled rows), speakers on the right, and
 * SHUFFLE / REPEAT / DECK along the top. Build and calls happen under the
 * display lock (ui.c takes it).
 */
#include "lvgl.h"
#include "app/app_events.h"

lv_obj_t *ui_browse_create(void);                 /* screen object */
void      ui_browse_reload(void);                 /* library changed */
void      ui_browse_mark_playing(uint32_t id);    /* LIB_NONE = nothing */
void      ui_browse_set_modes(bool shuffle, uint8_t repeat);
void      ui_browse_speakers_clear(bool scanning);
void      ui_browse_speaker_found(const td_peer_t *p);
void      ui_browse_scan_done(void);
void      ui_browse_set_speaker(const char *name, bool connected);   /* name NULL: none */
