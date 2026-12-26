#pragma once
/*
 * The singing apart from the music. Only the apps can tell them apart (TD_VOCALS): Apple's voice isolation finds the voice
 * (mac/vocals.m), and what is left of the song without it is the music. Added up again they are the song, to the bit. A board
 * plays files in which they are apart already: the workbench of an app makes those (work/render.h, render_vocals).
 *
 *   song ─┬─▶ isolation ─────────────▶ voice
 *         └─▶ as late as that is ──⊖─▶ music
 *
 * 16-bit stereo. Where the music alone would be louder than a file can hold, it is held back, and the voice has what is missing.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct vocals vocals_t;

#ifdef TD_VOCALS
bool      vocals_here(void);
vocals_t *vocals_open(uint32_t rate);                /* takes up to a second. NULL: it can't be had, or not at this rate */
void      vocals_close(vocals_t *v);
void      vocals_reset(vocals_t *v);                 /* other sound follows */
uint32_t  vocals_late(const vocals_t *v);            /* frames that go in before the first comes out */
/* Frames in, as many out, but for the first vocals_late(). music may be pcm */
size_t    vocals_split(vocals_t *v, const int16_t *pcm, size_t frames, int16_t *music, int16_t *voice);
#else
static inline bool      vocals_here(void) { return false; }
static inline vocals_t *vocals_open(uint32_t rate) { (void)rate; return NULL; }
static inline void      vocals_close(vocals_t *v) { (void)v; }
static inline void      vocals_reset(vocals_t *v) { (void)v; }
static inline uint32_t  vocals_late(const vocals_t *v) { (void)v; return 0; }
static inline size_t    vocals_split(vocals_t *v, const int16_t *p, size_t n, int16_t *m, int16_t *o) { (void)v; (void)p; (void)n; (void)m; (void)o; return 0; }
#endif
