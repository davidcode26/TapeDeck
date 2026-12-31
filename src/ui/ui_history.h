#pragma once
/*
 * The history screen: a spiral-bound paper calendar with a highlighter stroke for each day's
 * listening, and a diary open at the chosen day. One month is in memory at a time.
 * Everything is called under the display lock.
 */
#include "lvgl.h"
#include <stdint.h>

#ifndef TD_NO_DECK
lv_obj_t *ui_history_create(void);
#else
static inline lv_obj_t *ui_history_create(void) { return lv_obj_create(NULL); }
#endif
#ifndef TD_NO_DECK
void      ui_history_open(bool library);    /* at today, just before the screen shows; library: it was opened from there, so it goes back there */
#else
static inline void      ui_history_open(bool library) { (void)library; }
#endif
#ifndef TD_NO_DECK
void      ui_history_mark_playing(uint32_t id);    /* LIB_NONE = nothing */
#else
static inline void      ui_history_mark_playing(uint32_t id) { (void)id; }
#endif
/* What is on right now: today's page has it as its last line, which isn't written down yet. title NULL: nothing any more. nearby: it plays in
 * the room; the two only end their own */
#ifndef TD_NO_DECK
void      ui_history_now(const char *title, const char *artist, uint32_t id, bool nearby);
#else
static inline void      ui_history_now(const char *title, const char *artist, uint32_t id, bool nearby) { (void)title; (void)artist; (void)id; (void)nearby; }
#endif
#ifndef TD_NO_DECK
void      ui_history_names_changed(void);   /* the library was changed */
#else
static inline void      ui_history_names_changed(void) { }
#endif
#ifndef TD_NO_DECK
void      ui_history_refresh(void);         /* the clock or the on/off setting changed */
#else
static inline void      ui_history_refresh(void) { }
#endif

/* The page for setting the clock, laid over the given screen. */
void      ui_clock_open(lv_obj_t *screen);
