#pragma once
/*
 * One artist line, several artists: "A feat. B" and "A vs B" always; "A & B", "A, B", "A with B" only if one of them is known from other songs, so that
 * Simon & Garfunkel stay together. Of two single words both have to be known, or one with many more songs alone. Portable C; the tags stay as they are.
 */
#include <stdbool.h>
#include <stdint.h>

typedef struct joint joint_t;
/* line: the name in line i, good until the next call; songs: how many have it. NULL: no memory */
joint_t        *joint_split(const char *(*line)(void *ctx, uint32_t i), const uint32_t *songs, void *ctx, uint32_t n);
void            joint_free(joint_t *j);
uint32_t        joint_artists(const joint_t *j);
const char     *joint_name(const joint_t *j, uint32_t a);                        /* the way most of the songs have it */
uint32_t        joint_find(const joint_t *j, const char *name);                  /* UINT32_MAX: nobody has it. With or without The, any case, any accents */
const uint32_t *joint_of(const joint_t *j, uint32_t line, uint32_t *n);          /* the artists of a line: at least one */
/* Any text in the same way; returns how many. feat: what comes after "feat." only. j NULL: taken apart wherever it can be, whoever that is */
int             joint_pieces(const joint_t *j, const char *t, char out[][200], int most);
int             joint_feat(const joint_t *j, const char *t, char out[][200], int most);
const uint32_t *joint_lines(const joint_t *j, uint32_t a, uint32_t *n);          /* the lines an artist is in */
