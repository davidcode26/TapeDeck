#pragma once
/*
 * Soundscapes: a few lines of text, made into sound while they play (dsp/surf, dsp/rain, dsp/brook). To the library and the player such a file is a song:
 * play/media_read gives its samples as it gives a WAV's. Portable C, host-tested.
 *
 *   scene  = surf
 *   title  = Stinson at high tide
 *   length = 45 min               also 90 s, 8 h, 7 days; at most 49 days: a song's time is counted in ms, in 32 bits
 *   time   = 2025-10-03 09:20     the tide, wind and light swell of then, at the beach. "now": of when it begins to play. Left out: none of it
 *   size   = 0.4 > 0.9            one value, or from > to over the whole length
 *   seed   = 8841                 the same waves every time; left out: others each time
 * Settings of surf: size, period (s), peel (s), straight, rumble, foam, wind, far, highs, splash (dsp/surf.h). Of rain: rain, changes, leaves, ground, roof, puddles, drops, wind,
 * thunder, distance (km), highs (dsp/rain.h). Of brook: flow, bubbles, deep, gurgle, fall, changes, highs (dsp/brook.h). Of all: fade (s), level (dB).
 * # begins a remark. What isn't known is passed over, so files of later versions still play.
 */
#include "dsp/brook.h"
#include "dsp/rain.h"
#include "dsp/surf.h"
#include <stddef.h>

#define SCAPE_RATE 48000
#define SCAPE_TEXT 4096          /* longer files are read this far */

typedef enum { SCENE_SURF, SCENE_RAIN, SCENE_BROOK, SCENES } scape_scene_t;
#define SCAPE_CONTROLS 12         /* the most a scene has */

typedef struct {
    scape_scene_t scene;
    char     title[128];
    uint32_t seconds, seed;
    float    fade, level;
    bool     clock, now;
    double   hour;                                   /* as surf_clock has it: UTC, since 2026-12-20 */
    float    zone;                                   /* hours of the beach against UTC then */
    uint32_t given;                                  /* a bit for each control of the scene */
    float    from[SCAPE_CONTROLS], to[SCAPE_CONTROLS];
} scape_t;

#define SCAPE_LONGEST (49u * 86400u)                             /* s */
size_t scape_write(const scape_t *sc, char *text, size_t cap);    /* the other way round; how long, 0: doesn't fit */
bool scape_parse(const char *text, size_t len, scape_t *sc);     /* false: not a scene we know */

bool scape_cover(const scape_t *sc, uint8_t **jpeg, size_t *len);                /* a picture of it, 480 x 480, always the same one. malloc'd */

typedef struct scape_player scape_player_t;
scape_player_t *scape_open(const scape_t *sc);                   /* NULL: no memory */
void     scape_seek(scape_player_t *p, uint32_t ms);             /* what it is like at that moment, not the very same waves or drops */
size_t   scape_read(scape_player_t *p, int16_t *pcm, size_t frames);      /* stereo; fewer than asked, in steps of SURF_BLOCK; 0: the end */
uint64_t scape_pos(const scape_player_t *p);                     /* frames */
void     scape_close(scape_player_t *p);
