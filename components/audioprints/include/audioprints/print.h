#pragma once
/*
 * The print of a song's sound, and finding the song that is heard in the room.
 *
 * A print is 18 bytes for each 0.48 s: 36 tones (tones.h) in 16 levels. 4 minutes are 9 KB.
 *
 * The search goes on while it listens. At first every song is possible. With each new block of sound the candidates kept so far,
 * places in songs of 12 bytes each, are compared with the new sound only, and the worst go. Until the next block comes, songs not
 * yet looked at are compared with all that was heard so far, each song only once; one gets in if it beats the worst candidate.
 * There is no answer before every song had its turn, and none if the best song isn't clearly ahead of all unrelated ones. After 49 s
 * the next search begins, with most of that: whoever listens decides (in Tape Deck, src/audio/ear.c).
 *
 *     print_find_start
 *     while listening: print_find_heard, 8 times a second, from the same task as the rest
 *     when print_find_steps >= PRINT_FIRST:  print_find_part, then print_find_song and print_find_look for some of the songs
 *     again with each block, until no song is left: print_find_all
 *     then every few seconds:                print_find_part, print_find_answer
 *
 * Nothing has a deadline: a slow card gets through fewer songs between two blocks, and the rest of the library may be read after
 * the listening has ended.
 *
 * On the S31 its SIMD instructions compare; they work on core 1 only, elsewhere plain C does the same.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "audioprints/tones.h"

#define PRINT_STEP  18                                       /* bytes */
#define PRINT_FIRST 10                                       /* steps heard before the first part: 4.8 s */
#define PRINT_LONG  102                                      /* and at most: 49 s. Tried: 29 s found fewer, and with 72 s songs heard only briefly got lost */
#define PRINT_FULL  60                                       /* 28.8 s: more than that doesn't make a lead worth more */
#define PRINT_LEAST 8                                        /* steps of the first part that must lie within the song */
#define PRINT_SPOTS 1000                                     /* places that are kept */
#define PRINT_FEW   60                                       /* and in the end */
#define PRINT_EACH  8                                        /* of one song at most */
#define PRINT_BEST  12
#define PRINT_SURE  0.29f                                    /* tried with 1,085 songs in eight kinds of rooms */
#define PRINT_TWINS 0.8f                                     /* so alike, and they are one recording. Its remixes had less */

void print_pack(const float v[TONES], uint8_t out[PRINT_STEP]);

/* like: 1 is the same sound. at: the step of the song at which the listening began; may lie before the song. from: the step heard from
 * which on it is this song (print_find_old) */
typedef struct { uint32_t song; float like; int at, from, phase; } print_hit_t;
typedef struct print_find print_find_t;
/* Up to n steps of a song's print; how many there were */
typedef int  (*print_read_t)(void *arg, uint32_t song, int step, int n, uint8_t *out);
/* The same recording in another length, or a copy: not a rival. NULL: there are none */
typedef bool (*print_kin_t)(void *arg, uint32_t a, uint32_t b);

print_find_t *print_find_create(void);                       /* about 45 KB */
void print_find_destroy(print_find_t *f);
void print_find_start(print_find_t *f);
/* Right after that, when what is given to it first was heard before: nobody knows when the song that is on now began. The search begins with
 * what comes after so many steps and goes both ways: on with what is heard, and for each good song back as far as it fits */
void print_find_old(print_find_t *f, int steps);
void print_find_heard(print_find_t *f, const float v[TONES]); /* every value tones gives; those after PRINT_LONG are ignored */
int  print_find_steps(const print_find_t *f);
/* Brings the places kept so far up to what was heard, and lets go of the worst. The songs that follow are compared with just as
 * much. False if it is too early for that. */
bool print_find_part(print_find_t *f, print_read_t read, void *arg);
/* A print, in as many pieces as it is read in: whole steps, but any number of them */
void print_find_song(print_find_t *f, uint32_t song);
void print_find_look(print_find_t *f, const uint8_t *steps, size_t n);
void print_find_all(print_find_t *f);                        /* every song was compared */
/* The best songs so far, most like it first; returns how many. sure: how far the first is ahead */
int  print_find_best(print_find_t *f, print_hit_t out[PRINT_BEST], float *sure, print_kin_t kin, void *arg);
/* read: also tells apart songs that are nearly the same recording; NULL: then there is no answer */
bool print_find_answer(print_find_t *f, print_hit_t *out, print_read_t read, print_kin_t kin, void *arg);

/* A song has its refrain more than once, and until it goes on differently nobody can tell which one is on. All places where what was
 * heard fits about as well as at the best one, which comes first; the others at least 2 steps apart. its: the song's print. Returns how many */
#define PRINT_PLACES 8
#define PRINT_ABOUT  0.7f
int  print_find_places(const print_find_t *f, const print_hit_t *best, const uint8_t *its, int steps, int at[PRINT_PLACES]);

/* The song that was found, from there on: sound is contiguous, so each step heard only has to be like the next step of the song, and
 * no place is looked for any more. */
typedef struct {
    float mean[TONES];
    float both[TONES_STEP], heard[TONES_STEP], song[TONES_STEP];             /* for each phase: products and squares, the older the less */
    int   n;
} print_go_t;
void  print_go_start(print_go_t *g, const print_find_t *f);                  /* f: that found it */
/* A value, and the step of the song it belongs to; t: values since the song began. Returns how like the last 6 s or so were:
 * PRINT_GOES_ON and more if it is still that song. Another song has that much in 1 of 100 moments. PRINT_IS_BACK: it is on again, after a
 * minute at most in which nothing fitted. Of 100 other songs 3 have that much at some moment of a minute */
#define PRINT_GOES_ON 0.25f
#define PRINT_IS_BACK 0.35f
float print_go(print_go_t *g, const float v[TONES], const uint8_t step[PRINT_STEP], uint32_t t);

/* Whether two whole songs are the same recording: which share of both, in pieces of 9.6 s, fits at one common shift of up to
 * 11 s. A copy has 0.9 and more, the instrumental of a song about 0.45, a remix or a live version next to nothing. The lengths have
 * to be about equal: an edit fits only in part. 0 if they fit nearly as well at quite another shift, as rain or a hum does: then
 * nobody can tell. Needs memory: 240 bytes a step. -1: there is none. */
#define PRINT_SAME  0.8f
float print_same(const uint8_t *a, int na, const uint8_t *b, int nb);
/* What most songs can be told apart by without reading their prints: how much there is of each tone in all of it. Copies are
 * PRINT_ALIKE and more, 2 of 1,000 other pairs of about one length are too. */
#define PRINT_ALIKE 0.95f
void  print_whole(const uint8_t *steps, int n, uint8_t out[PRINT_STEP]);
float print_alike(const uint8_t a[PRINT_STEP], const uint8_t b[PRINT_STEP]);

/* for the tests and the check at the start: the same sum in both ways. n: vectors of 16 bytes; both begin at a multiple of 16
 * and 16 more bytes can be read behind them. */
int32_t print_sum_plain(const int8_t *a, const int8_t *b, int n);
int32_t print_sum(const int8_t *a, const int8_t *b, int n);
