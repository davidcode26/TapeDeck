#pragma once
/*
 * The parts of a song: where its sound changes, and which of its parts are the same sound again. A, B, A, C, A'.
 *
 * It is given the song's sound (PCM) and knows nothing of files, names or libraries. It works in two halves:
 *
 *     songparts_create
 *     songparts_feed           the whole song, in pieces of any size
 *     songparts_listens        where the sound changes, and which stretches of up to 10 s are worth listening to
 *
 * That much needs no model. A model that turns a stretch of sound into a vector (CLAP or another) is not part of this library:
 * whoever uses it has the stretches heard, gives their vectors, and gets the song's parts with their letters:
 *
 *     songparts_letters        one vector for each stretch
 *     songparts_sound          the sound of a part, as one vector: to compare it with parts of other songs
 *
 * The sound itself isn't kept: about 180 bytes a second are. Portable C, any task, no global state.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SONGPARTS_LONGEST 10.0f                              /* seconds of a stretch, at most */
#define SONGPARTS_HUSH    1e-3f                              /* -60 dB: as loud as nothing */

typedef struct songparts songparts_t;

/* One settled piece of the song: within it the sound stays about the same. Between two pieces there may be a transition of some
 * seconds, or a fade, which belongs to neither. So the first piece may begin after 0 and the last one end before the song does. That is for finding
 * and comparing parts only: whoever plays the song plays all of it */
typedef struct { float from, to; } songparts_piece_t;

/* A stretch to listen to; it never reaches across a change. loud: 0 to 1, below SONGPARTS_HUSH there is nothing to hear, and its vector
 * doesn't count */
typedef struct { float from, secs, loud; int piece; } songparts_listen_t;

/* letter: 0 is A. A part that comes back, but changed, has a form: 0 is A, 1 is A', 2 is A''. song: 0, or more if there is a long
 * silence in the file and another song behind it, whose letters begin at A again */
typedef struct { float from, to; int letter, form, song; } songparts_part_t;

songparts_t *songparts_create(uint32_t rate, int channels);  /* 8 to 192 kHz, 1 or 2 channels. NULL: no memory, or not that */
void songparts_destroy(songparts_t *s);
bool songparts_feed(songparts_t *s, const int16_t *pcm, size_t frames);      /* false: no memory, and the song can't be done */

/* After the last sound. Both return how many there are, -1 without memory. What they point to stays as long as s does */
int songparts_pieces(songparts_t *s, const songparts_piece_t **out);
int songparts_listens(songparts_t *s, const songparts_listen_t **out);

/* vectors: one of dim numbers for each stretch, one after the other, in their order. mean: what all music has in common, as the average
 * vector of many songs, or NULL. It is taken away first: without that everything sounds alike */
int songparts_letters(songparts_t *s, const float *vectors, int dim, const float *mean, const songparts_part_t **out);

/* The sound of a part, made of all parts of its song with the same letter and form; of length 1. After songparts_letters, and as long as
 * `vectors` and `mean` are still there. False: no such part, or no memory */
bool songparts_sound(const songparts_t *s, int part, float *out);

/* A, B ... Z, 27, 28 ..., with as many ' as its form. Returns to */
#define SONGPARTS_NAME 16
char *songparts_name(const songparts_part_t *p, char to[SONGPARTS_NAME]);
