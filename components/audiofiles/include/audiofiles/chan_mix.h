#pragma once
/*
 * Any number of channels to any other number, chosen without asking: a file knows (or implies) which
 * speaker each of its channels is for, the output knows which speakers it has, and this fills in the rest.
 *
 *   - A channel goes to its own speaker if there is one. If not, to the nearest: centre to left and right,
 *     side to back and back to side, back to the front; the subwoofer channel is dropped, as is usual.
 *   - Stereo and mono stay in front on a surround set.
 *   - Channels without a place (a many-microphone recording) go one to one if the output has no places
 *     either and room for them all; otherwise in pairs, odd ones left and even ones right.
 *   - One output: the stereo version, both sides together.
 *   - Folding turns everything down by the same amount, and a limiter catches the peaks that are left.
 *     Channels that only change places are copied bit for bit.
 *
 * 16-bit PCM, interleaved. Portable C.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CM_MAX 32

/* Speakers, numbered as the bits of a WAV file's channel mask and of a USB Audio channel cluster */
enum { CP_FL, CP_FR, CP_FC, CP_LFE, CP_BL, CP_BR, CP_FLC, CP_FRC, CP_BC, CP_SL, CP_SR, CP_TC,
       CP_TFL, CP_TFC, CP_TFR, CP_TBL, CP_TBC, CP_TBR, CP_COUNT, CP_NONE = 0xFF };

typedef struct { uint8_t n, pos[CM_MAX]; } cm_map_t;        /* pos: a CP_ for each channel */

void cm_default(cm_map_t *m, uint8_t n);                    /* the usual order: 6 = 5.1, 8 = 7.1; over 8: no places */
void cm_unplaced(cm_map_t *m, uint8_t n);                   /* 1 and 2 are still mono and stereo */
void cm_from_mask(cm_map_t *m, uint8_t n, uint32_t mask);   /* in the order of the bits; channels left over: no place */
void cm_opus(cm_map_t *m, uint8_t n);                       /* Ogg's order (mapping family 1), up to 8 */
bool cm_same(const cm_map_t *a, const cm_map_t *b);
void cm_name(const cm_map_t *m, char *out, size_t cap);     /* "mono", "stereo", "5.1", "8 ch" */

typedef struct {
    cm_map_t in, out;
    bool     copy;                       /* the same channels in the same order */
    bool     limit;                      /* it can come out too loud */
    float    g[CM_MAX][CM_MAX];          /* [out][in] */
    uint8_t  nt[CM_MAX];                 /* the inputs each output really takes */
    uint8_t  from[CM_MAX][CM_MAX];
    float    gain, release;              /* the limiter's */
} cm_t;

void cm_setup(cm_t *c, const cm_map_t *in, const cm_map_t *out, uint32_t rate);
void cm_run(cm_t *c, const int16_t *in, size_t frames, int16_t *out);       /* not in place */
