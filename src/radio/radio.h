#pragma once
/*
 * The tuner: one station at a time, kept a few seconds ahead of what is heard, so that a hiccup of the network isn't.
 * A task fetches; the player takes the frames (and gives them to the recorder too, when REC is down). While it
 * is tuned in it holds the network and the deck awake. When the connection breaks it tries again by itself.
 *
 * It also gets songs from a music server (server/server.h), which have an end: one after the other without a gap.
 *
 * Changes are announced as TD_EVT_RADIO.
 */
#include "musicweb/air.h"
#include "musicweb/stations.h"
#include "audiofiles/media_read.h"

typedef enum { RADIO_OFF, RADIO_JOINING, RADIO_TUNING, RADIO_ON, RADIO_AGAIN, RADIO_DONE } radio_state_t;     /* waits for Wi-Fi; for the station; plays; lost it; all of the song is here */
typedef enum { RADIO_FINE, RADIO_NO_WIFI, RADIO_NO_ANSWER, RADIO_REFUSED, RADIO_CANT_PLAY, RADIO_NO_MEMORY } radio_trouble_t;
typedef struct { char artist[AIR_TEXT], title[AIR_TEXT]; uint32_t ms; } radio_song_t;       /* title "": the station doesn't say; ms 0: nor how long, or it was already on */

/* A song on the server. fmt: what its file is, which is played as it is; MF_UNKNOWN, or if that fails: as an MP3 the server makes of it.
 * at: the byte a frame begins at, if that is known (radio_at); from_ms has to be right as well */
typedef struct { char id[72]; uint8_t fmt; uint32_t from_ms, at; uint64_t size; } radio_file_t;

void            radio_tune(const station_t *s);
void            radio_play(const radio_file_t *f);     /* instead of a station, or another song */
bool            radio_follow(const radio_file_t *f);   /* after that one. false: not yet, ask again when it is DONE */
void            radio_off(void);
radio_state_t   radio_state(void);
radio_trouble_t radio_trouble(void);         /* OFF: why it gave up; JOINING: NO_WIFI if there is none for now */
bool            radio_is_song(void);         /* what state and trouble are about */
void            radio_station(station_t *out);         /* the one tuned in, or last */

/* ---- for the player's task only ---- */
typedef enum { RADIO_NOTHING, RADIO_FRAME, RADIO_SONG, RADIO_TRIM, RADIO_INFO, RADIO_END } radio_got_t;     /* TRIM: see radio_trim; INFO: see radio_info; END: of a song */
uint32_t        radio_ahead_ms(void);        /* so much is waiting */
bool            radio_enough(uint32_t ms);   /* so much is, or as much as there is room for: sound that isn't compressed is large */
bool            radio_any(void);             /* … or an END */
radio_got_t     radio_read(uint8_t *buf, size_t cap, size_t *len, air_fmt_t *f, radio_song_t *song);
void            radio_trim(uint32_t *skip, uint64_t *total);        /* samples the encoder put in front of the song, and how long it is without them */
/* A song that comes as it is: what it is, and where it begins, before its first frame. Those have codec AIR_NONE, and are what mr_read gives.
 * Stays until the next one is read */
typedef struct { media_info_t mi; uint64_t raw; bool exact; uint32_t at_ms, from_ms; uint8_t vorbis[]; } radio_info_t;    /* mr_raw_samples, mr_pos_exact, mr_pos_ms, and what was asked for */
const radio_info_t *radio_info(void);
uint32_t        radio_at(void);              /* mr_byte after the last frame read; 0: not known */
