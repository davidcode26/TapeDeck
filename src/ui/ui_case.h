#pragma once
/*
 * The case of the tape that plays, held up in front of the deck: upright, the cover as wide as the screen allows, behind clear
 * plastic, with the spine beside it and the paper insert below; without a cover the insert is as high as the case. It has no buttons; a large sign shows what a swipe did:
 *   swipe left / right   the next / previous song: the case goes with the finger
 *   swipe up / down      the volume
 *   tap                  puts it away; on the reels below: pause
 * It opens for whatever is on: a song, the radio, a recording, or nothing. With the tape stopped it stays on its song, and the reels start it.
 * Call under the display lock.
 */
#include "lib/artwork.h"
#include "lvgl.h"

typedef struct {
    const char *title, *artist, *album, *track;      /* "3 / 12" */
    bool        heard;               /* in the room: a microphone in place of the side */
} case_label_t;

typedef struct {
    uint32_t    pos_ms, duration_ms; /* pos_ms UINT32_MAX: not known */
    bool        turning, paused;
    const char *next;                /* the song that comes next, or NULL */
    const char *what;                /* what is on if it isn't a song of the tape, or NULL */
    const char *say;                 /* a passing message, or NULL */
    bool        can_next, stopped;
} case_now_t;

#ifndef TD_NO_DECK
lv_obj_t *ui_case_create(void (*put_away)(void), bool (*song)(int step), void (*volume)(int step), void (*pause)(void));   /* a screen. song: false if no other one will come */
#else
static inline lv_obj_t *ui_case_create(void (*put_away)(void), bool (*song)(int step), void (*volume)(int step), void (*pause)(void)) { (void)put_away; (void)song; (void)volume; (void)pause; return lv_obj_create(NULL); }
#endif
#ifndef TD_NO_DECK
void      ui_case_set_art(artwork_t *art);           /* takes ownership; NULL: none */
#else
static inline void      ui_case_set_art(artwork_t *art) { artwork_free(art); }
#endif
#ifndef TD_NO_DECK
void      ui_case_set_label(const case_label_t *l);
#else
static inline void      ui_case_set_label(const case_label_t *l) { (void)l; }
#endif
#ifndef TD_NO_DECK
bool      ui_case_open(void);                        /* false: no memory for it */
#else
static inline bool      ui_case_open(void) { return false; }
#endif
#ifndef TD_NO_DECK
bool      ui_case_is_open(void);
#else
static inline bool      ui_case_is_open(void) { return false; }
#endif
#ifndef TD_NO_DECK
void      ui_case_now(const case_now_t *n);          /* a few times a second while it is open */
#else
static inline void      ui_case_now(const case_now_t *n) { (void)n; }
#endif
#ifndef TD_NO_DECK
void      ui_case_volume(int percent);
#else
static inline void      ui_case_volume(int percent) { (void)percent; }
#endif
