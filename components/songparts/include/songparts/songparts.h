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
 * Or all of it at once. With songparts_spectra the library also makes what CLAP hears of a stretch, so that nobody has to read the song twice, and
 * leaves a small record of the song (songparts/record.h) that needs neither the sound nor the model any more:
 *
 *     songparts_create, songparts_spectra, songparts_feed
 *     songparts_describe       has the model hear every stretch
 *
 * The sound itself isn't kept: about 180 bytes a second are, and 13 KB with songparts_spectra. Portable C, any task, no global state.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SONGPARTS_LONGEST 10.0f                              /* seconds of a stretch, at most */
#define SONGPARTS_HUSH    1e-3f                              /* -60 dB: as loud as nothing */

#define SONGPARTS_FRAMES  1001                               /* a stretch as the model hears it: so many moments in 10 s, */
#define SONGPARTS_BANDS   64                                 /* each with so many bands, from low to high, in dB */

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

/* For songparts_describe and songparts_spectrum, before the first sound. False: no memory, or sound came already */
bool songparts_spectra(songparts_t *s);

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

/* A stretch as the model hears it: SONGPARTS_FRAMES times SONGPARTS_BANDS numbers, a moment after the other, just as CLAP's own code
 * makes them (48 kHz, mono; one shorter than 10 s is repeated). False: without songparts_spectra */
bool songparts_spectrum(songparts_t *s, const songparts_listen_t *l, float *out);

/* The model, from whoever has one. hear: a stretch's spectrum becomes a vector of dim numbers, of length 1; false: it can't, and that is the end of it.
 * mean: as for songparts_letters. base: what is kept of a vector, SONGPARTS_SOUND rows of dim numbers. version: another one for everything that changes what is kept */
typedef struct {
    bool (*hear)(void *arg, const float *spectrum, float *vector);
    void *arg;
    int dim;
    const float *mean, *base;
    uint16_t version;
} songparts_model_t;

/* After the last sound: the record of the song, to be freed. A song without any sound has one too, without parts. NULL: no memory, the model couldn't, or
 * without songparts_spectra */
uint8_t *songparts_describe(songparts_t *s, const songparts_model_t *m, size_t *size);
