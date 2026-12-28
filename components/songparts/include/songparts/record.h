#pragma once
/*
 * What is kept of a song: its parts, and how each different one sounds, in SONGPARTS_SOUND bytes. About 1.2 KB for most songs.
 *
 * It is made where a model runs (songparts_describe) and read anywhere: nothing here takes memory or needs the rest of the library.
 * The bytes are the same on every computer.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "songparts/songparts.h"

#define SONGPARTS_SOUND 256

/* False if this isn't a whole record. Ask this first of all; the others trust it */
bool songparts_record_ok(const uint8_t *rec, size_t size);
uint16_t songparts_record_model(const uint8_t *rec);         /* the version of the model: only sounds of the same one can be compared */
int  songparts_record_parts(const uint8_t *rec);
int  songparts_record_sounds(const uint8_t *rec);            /* how many different ones there are */
/* Returns which of the sounds the part has */
int  songparts_record_part(const uint8_t *rec, int part, songparts_part_t *out);
const int8_t *songparts_record_sound(const uint8_t *rec, int sound);
float songparts_record_secs(const uint8_t *rec, int sound);  /* how long the song has that sound, all its parts together */

/* 1: the same sound, 0: nothing in common, below: the opposite */
float songparts_alike(const int8_t *a, const int8_t *b);

/* The same for one sound against many, which is what a search does: the one is made ready once, and of each of the others its own sum is taken
 * once, however many it is compared with. Gives exactly what songparts_alike gives.
 *     songparts_ask_t q; songparts_ask(&q, mine);
 *     for each other one: int32_t sum = songparts_sum(other); float x = songparts_alike_ask(&q, other, sum);
 * On the ESP32-S31 its SIMD does the comparing, on core 1, which alone has it; on Apple's chips NEON; elsewhere, and if the S31's check against
 * plain C fails, plain C. There up to 16 bytes behind the other sound are read too, so it mustn't end where memory ends. */
typedef struct { _Alignas(16) int8_t v[SONGPARTS_SOUND]; int32_t sum; } songparts_ask_t;
void    songparts_ask(songparts_ask_t *q, const int8_t *sound);
int32_t songparts_sum(const int8_t *sound);
float   songparts_alike_ask(const songparts_ask_t *q, const int8_t *other, int32_t other_sum);
/* In plain C, to check the fast ways against */
float songparts_alike_plain(const int8_t *a, const int8_t *b);

/* Makes one: for songparts_describe, and for tests. sounds: SONGPARTS_SOUND numbers each, of any length. sound: of each part. To be freed. NULL: no memory, or
 * more than fits */
uint8_t *songparts_record_make(uint16_t model, const songparts_part_t *parts, const int *sound, int n, const float *sounds, int different, size_t *size);
