#pragma once
/*
 * Only where TD_SLICES is set (SLICES=1 sh mac/build.sh, or sh ios/build.sh): makes the third kind of print (audioprints/slices.h)
 * of every song, the narrow one a library is scanned with and the wide one a song is confirmed with, when the workbench has made
 * the prints of the first kind and before it listens to the songs. They go into one file beside the library, slices.bin: SLICER_MARK,
 * the bytes of a narrow block and of a wide one (2 each), then for each song its file ID (8), its length in ms (4), how many blocks
 * of 5 s (4), the narrow blocks, the wide blocks. About 11 KB for a song of 4 minutes. Songs that are in it are left out, so it
 * goes on where it stopped. On a phone or a computer several songs are made at once, on as many cores. audio/ear_slices.c
 * listens with it. As printer_work.
 *
 * A slice may lie where a phone's microphone and a small speaker both carry sound. Prints made for another range are in a file
 * with another mark, and such a file is begun anew.
 */
#define SLICER_LOW  300
#define SLICER_HIGH 3500
#define SLICER_MARK "TDS2"
#include <stdbool.h>
#include <stdint.h>
#define SLICER_LONG 720                                      /* blocks: an hour of a song at most */
bool slicer_work(bool (*on)(void *ctx), void *ctx);
bool slicer_count(uint32_t *done, uint32_t *all);            /* any task. false: there are no songs */
/* For the songs of other decks (work/borrowed.h), the workbench's task: are there slices of that file, how many bytes a block of each width has
 * (after slicer_has, any task), and writes some down. n 0: it can't be listened to */
bool slicer_has(uint64_t file);
void slicer_sizes(uint16_t *narrow, uint16_t *wide);
bool slicer_add(uint64_t file, uint32_t ms, const uint8_t *narrow, const uint8_t *wide, uint32_t n);
/* Any task. Since the start: songs made, the ms that took by the clock, and of the work the percent that went to reading and decoding,
 * to bringing the sound to 8 kHz, and to the prints. false: none was made yet */
bool slicer_speed(uint32_t *songs, uint32_t *ms, int percent[4]);      /* percent[3]: how many songs at once, the last time */
