#pragma once
/*
 * Ogg Opus (.opus, RFC 7845) writer for already-encoded Opus packets.
 *
 * Portable C (bigfile for files over 2 GB) so it can be unit-tested on a PC.
 *
 *   page 0      OpusHead
 *   pages 1..k  OpusTags, padded to a fixed size so the tags can be rewritten
 *               in place on close (late metadata / cover art) without moving audio
 *   pages k+1.. audio, a page every ~4 KB; the last page carries EOS and the
 *               exact end granule so the decoder drops encoder padding (gapless)
 *
 * Power-loss safety: Ogg pages are self-checking (CRC), so oo_recover() keeps
 * every complete page, cuts the torn tail and marks the last page EOS.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "audiofiles/bigfile.h"
#include "audiofiles/rec_tags.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OO_RATE 48000   /* granule positions always count 48 kHz samples */

typedef struct oo_writer oo_writer_t;

/* Size in bytes of the OpusTags packet these tags produce (before padding). */
size_t   oo_tags_size(const rec_tags_t *tags);

#define OO_LABEL_ROOM 512

/* input_rate is informational (OpusHead), pre_skip = encoder lookahead in 48 kHz
 * samples. The OpusTags packet is padded to max(oo_tags_size(tags), tags_reserve), plus
 * OO_LABEL_ROOM for a name given later (tag_edit.h).
 * tags->stems and 4 channels: two stereo streams (family 1), else
 * channels > 2: one mono stream per channel, with no particular place in the room (mapping family 255);
 * oo_write_packet then takes packets joined with oo_join. */
oo_writer_t *oo_open(const char *path, uint8_t channels, uint32_t input_rate, uint16_t pre_skip,
                     const rec_tags_t *tags, size_t tags_reserve);
/* samples = duration of this packet at 48 kHz (960 for 20 ms). */
int      oo_write_packet(oo_writer_t *w, const uint8_t *pkt, size_t len, uint32_t samples);
/* Appends one stream's packet to dst (room for len + 2). Every stream but the last carries its length
 * (RFC 6716 appendix B). Returns the bytes added, 0 if the packet holds more than one frame. */
size_t   oo_join(uint8_t *dst, const uint8_t *pkt, size_t len, bool last);
int      oo_sync(oo_writer_t *w);                 /* finish the page, write it to the card */
uint64_t oo_samples(const oo_writer_t *w);        /* 48 kHz samples written, excl. pre-skip */
uint32_t oo_duration_ms(const oo_writer_t *w);
uint64_t oo_room(const oo_writer_t *w);           /* bytes until the card's format allows no more (FAT32: 4 GB) */
uint64_t oo_bytes(const oo_writer_t *w);          /* audio packet bytes */
size_t   oo_tags_capacity(const oo_writer_t *w);  /* largest oo_tags_size() oo_close can still fit */
/* Writes the last page with EOS. end_samples = real audio length at 48 kHz
 * (excl. pre-skip), used to trim encoder padding; 0 = keep everything written.
 * tags != NULL rewrites the OpusTags if they fit in the reserved space;
 * *tags_fit (optional) says whether they did. Frees w. */
int      oo_close(oo_writer_t *w, const rec_tags_t *tags, uint64_t end_samples, bool *tags_fit);
void     oo_abort(oo_writer_t *w);                /* close and delete */

/* Repairs an interrupted file in place. tags != NULL: rewrite tags if they fit. */
int      oo_recover(const char *path, const rec_tags_t *tags, uint32_t *duration_ms);

/* Width/height of a baseline or progressive JPEG (0 if unknown). */
bool     oo_jpeg_size(const uint8_t *jpeg, size_t len, uint32_t *w, uint32_t *h);

/* For tag_edit: the OpusTags packet with its padding (malloc'd) and where its pages start; and those pages again
 * for a packet of the same length, to be written to the same place (malloc'd). NULL: not our kind of file. */
uint8_t *oo_tags_read(bf_t *f, uint64_t *at, size_t *len);
uint8_t *oo_tags_pages(bf_t *f, const uint8_t *pkt, size_t len, size_t *total);

#ifdef __cplusplus
}
#endif
