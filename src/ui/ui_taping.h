#pragma once
/* What is being recorded from a phone over Bluetooth, over the library screen that asked for it: the song's cover, title and artist, a bar
 * of how far it is if the phone says how long the song is, else how much has been recorded. Its X ends the recording.
 * Call under the display lock (ui.c takes it). */
#include "app/app_events.h"
#include "lib/artwork.h"
#include "lvgl.h"
#include <stdbool.h>

void ui_taping_show(lv_obj_t *screen);              /* NULL: away with it */
bool ui_taping_shown(void);
void ui_taping_track(const td_track_meta_t *m);     /* NULL: none yet */
void ui_taping_phone(const char *name);             /* the phone that is connected to the deck. NULL or "": none */
void ui_taping_position(uint32_t ms, uint32_t ago);               /* where in the song the phone says it is */
void ui_taping_rests(bool rests);                   /* the phone is paused: the tape waits for it */
void ui_taping_lamp(bool lit, bool blue);           /* its dot, as the board's lamp: blue while no phone is connected */
bool ui_taping_waits(void);                         /* it waits for a phone, and new ones are let in */
void ui_taping_new(void);                           /* a new phone is let in: one that is connected is hung up on */
void ui_taping_pairing(bool on);                    /* a new phone is let in just now */
void ui_taping_art(const artwork_t *a);             /* copied. NULL: no cover */
