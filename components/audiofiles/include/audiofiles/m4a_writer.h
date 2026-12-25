#pragma once
/*
 * Minimal MPEG-4 audio (.m4a) writer for raw AAC access units.
 *
 * Portable C (stdio + POSIX) so it can be unit-tested on a PC:
 *   ftyp · mdat (AUs appended as they arrive) · moov written on close
 *
 * Power-loss safety: every AU size is also appended to "<path>.idx". If the
 * device loses power mid-track, m4a_recover() rebuilds the moov from that
 * journal and the bytes already in mdat.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "audiofiles/rec_tags.h"

#ifdef __cplusplus
extern "C" {
#endif

#define M4A_SAMPLES_PER_AU 1024   /* AAC-LC */

typedef rec_tags_t m4a_tags_t;

typedef struct m4a_writer m4a_writer_t;

/* asc = MPEG-4 AudioSpecificConfig (2 bytes for AAC-LC). */
m4a_writer_t *m4a_open(const char *path, uint32_t sample_rate, uint8_t channels,
                       const uint8_t *asc, uint8_t asc_len);
int      m4a_write_au(m4a_writer_t *w, const uint8_t *au, uint16_t len);
int      m4a_sync(m4a_writer_t *w);                 /* fflush + fsync data and journal */
uint32_t m4a_au_count(const m4a_writer_t *w);
uint32_t m4a_duration_ms(const m4a_writer_t *w);
uint64_t m4a_bytes(const m4a_writer_t *w);
/* Writes moov (+ tags), closes the file, deletes the journal, frees w. */
int      m4a_close(m4a_writer_t *w, const m4a_tags_t *tags);
/* Closes and deletes the file and its journal, frees w. */
void     m4a_abort(m4a_writer_t *w);

/* Rebuilds an interrupted file from "<path>.idx". 0 on success. */
int      m4a_recover(const char *path, const m4a_tags_t *tags, uint32_t *duration_ms);

/* Build a 2-byte AAC-LC AudioSpecificConfig. Returns 0 on unsupported rate. */
uint8_t  m4a_aac_lc_asc(uint32_t sample_rate, uint8_t channels, uint8_t out[2]);
uint8_t m4a_aac_plus_asc(uint32_t core_rate, uint8_t ch, uint8_t out[7]);      /* AAC+: core_rate is half of what is heard. ch 1 can be stereo (version 2) */

#ifdef __cplusplus
}
#endif
