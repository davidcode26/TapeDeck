#pragma once
/*
 * Windows Media Audio, versions 1 and 2, to 16-bit PCM: up to 2 channels and 48 kHz. Not WMA Pro, Lossless or Voice.
 *
 * This library is made from FFmpeg's decoder and, unlike the rest of Tape Deck, under the GNU Lesser General Public License,
 * version 2.1 or later: COPYING.LGPLv2.1. README.md says what is changed. Portable C.
 *
 * This library is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wma wma_t;
/* In 16 bits, as many frames as wma_frame_len says; the buffer is the caller's to change until it returns */
typedef void (*wma_out_t)(void *ctx, int16_t *pcm, size_t frames, uint8_t channels);

/* A WAVEFORMATEX as it is in the file: 18 bytes, and those behind it that it counts. NULL: not one of these two kinds, or no memory */
wma_t *wma_open(const uint8_t *fmt, size_t len);
bool   wma_known(const uint8_t *fmt, size_t len);            /* would wma_open take it? */
int    wma_frame_len(const uint8_t *fmt);                    /* samples that always come together */
/* How many frames of that length are in this block. first: it is the first one, or the first after a jump: the end of a frame that began
 * before is left out */
int    wma_block_frames(const uint8_t *fmt, const uint8_t *block, size_t len, bool first);
/* One block of nBlockAlign bytes. -1: damaged; what couldn't be read is silent, so that the time stays right */
int    wma_run(wma_t *w, const uint8_t *block, size_t len, wma_out_t out, void *ctx);
/* The same, one frame at a time, where there is no room for a whole block's: that may be most of a second. 1: there are more of them in this
 * block, which has to stay as it is until wma_next has given them. 0 and -1: that was the last one */
int    wma_begin(wma_t *w, const uint8_t *block, size_t len, wma_out_t out, void *ctx);
int    wma_next(wma_t *w, wma_out_t out, void *ctx);
bool   wma_more(const wma_t *w);
void   wma_reset(wma_t *w);                                  /* after a jump */
void   wma_close(wma_t *w);

#ifdef __cplusplus
}
#endif
