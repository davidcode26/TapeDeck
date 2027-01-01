#pragma once
/*
 * The search screen: filters, what they divide the songs into, songs, and the parts of a song (lib/finder.h). The list has no end that one
 * has to ask for: only the rows in view exist, and what is under a heading is looked up when it comes near.
 * Everything is called under the display lock.
 */
#include "lib/lyrics.h"
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

lv_obj_t *ui_find_create(void);
void      ui_find_open(void);                        /* just before the screen shows */
void      ui_find_now(const char *title, const char *artist, uint32_t id, uint32_t duration_ms);     /* what plays; title NULL: nothing. id LIB_NONE: not a song of the library */
void      ui_find_playing(bool on, bool waits);      /* neither: paused, or stopped. waits: it will in a moment */
void      ui_find_heard(const char *title, uint32_t id);       /* this one is on in the room; title NULL: it is over */
void      ui_find_heard_places(const uint32_t *ms, int n, uint32_t heard_ms);      /* it may be at any of these */
void      ui_find_heard_at(uint32_t ms);             /* and there in it now */
void      ui_find_pos(uint32_t ms);
void      ui_find_modes(void);                       /* shuffle or repeat has changed */
void      ui_find_keys(void);                  /* UI_UP_KEYS has changed */
void      ui_find_library_changed(void);
void      ui_find_rest(bool rest);                   /* new firmware is being put in: no question is asked, the one being answered is broken off, and a PLAY that waits for its songs is forgotten */
void      ui_find_reach(void);                           /* another deck may have come or gone: the rows in view are compared with that */
extern bool ui_find_follows;                    /* set at the start by a phone: the list in view takes in by itself what comes into the library */
void      ui_find_back(void);                        /* the app is in front again */
void      ui_find_newest(void);                      /* all songs by album, the latest first; one that is saved in the next moments comes in, too */
void      ui_find_stations_changed(void);            /* the favorites of the radio */
/* The lyrics, in a panel between the list and the player: the list gets shorter, and what plays comes into view in what is left of it */
void      ui_find_words(bool have);                  /* the song that plays has some (ui_lyrics_set): a button for them beside its name. Once open the panel comes back with each song that has any */
void      ui_find_room_words(lyrics_t *l, const char *title, const char *artist, uint32_t ms, bool open);      /* those of what is on in the room, which is at ms. open: false changes only what is in it, if it is open. l is taken */
void      ui_find_room_words_over(void);
bool      ui_find_words_shown(void);
void      ui_find_progress(const char *msg, void (*stop)(void));         /* a line above the player that stays. NULL: gone */
void      ui_find_note(const char *msg);             /* over the player for some seconds */
