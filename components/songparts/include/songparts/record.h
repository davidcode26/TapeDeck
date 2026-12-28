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

/* Makes one: for songparts_describe, and for tests. sounds: SONGPARTS_SOUND numbers each, of any length. sound: of each part. To be freed. NULL: no memory, or
 * more than fits */
uint8_t *songparts_record_make(uint16_t model, const songparts_part_t *parts, const int *sound, int n, const float *sounds, int different, size_t *size);
