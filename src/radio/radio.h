#pragma once
/*
 * The tuner: one station at a time, kept a few seconds ahead of what is heard, so that a hiccup of the network isn't.
 * A task fetches; the player takes the frames (and gives them to the recorder too, when REC is down). While it
 * is tuned in it holds the network and the deck awake. When the connection breaks it tries again by itself.
 *
 * Changes are announced as TD_EVT_RADIO.
 */
#include "radio/air.h"
#include "radio/stations.h"

typedef enum { RADIO_OFF, RADIO_JOINING, RADIO_TUNING, RADIO_ON, RADIO_AGAIN } radio_state_t;     /* waits for Wi-Fi; for the station; plays; lost it */
typedef enum { RADIO_FINE, RADIO_NO_WIFI, RADIO_NO_ANSWER, RADIO_REFUSED, RADIO_CANT_PLAY, RADIO_NO_MEMORY } radio_trouble_t;
typedef struct { char artist[AIR_TEXT], title[AIR_TEXT]; } radio_song_t;                          /* title "": the station doesn't say */

void            radio_tune(const station_t *s);
void            radio_off(void);
radio_state_t   radio_state(void);
radio_trouble_t radio_trouble(void);         /* OFF: why it gave up; JOINING: NO_WIFI if there is none for now */
void            radio_station(station_t *out);         /* the one tuned in, or last */

/* ---- for the player's task only ---- */
typedef enum { RADIO_NOTHING, RADIO_FRAME, RADIO_SONG } radio_got_t;
uint32_t        radio_ahead_ms(void);        /* so much is waiting */
radio_got_t     radio_read(uint8_t *buf, size_t cap, size_t *len, air_fmt_t *f, radio_song_t *song);
