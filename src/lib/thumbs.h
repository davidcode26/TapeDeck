#pragma once
/*
 * Small covers for lists, one per album (name + folder). Each is made once from the full
 * picture, in the background, and kept on the card (thumbs.bin, thumbs.idx), so scrolling through
 * thousands of tapes only ever reads ready-made ones. Baseline JPEG only: PNG and progressive JPEG
 * covers count as "no cover" (LVGL's decoder can't read them).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define THUMB_S 44           /* pixels, square, RGB565 */
#define THUMB_L 144

void     thumbs_init(const char *dir);                      /* folder for the two cache files */
/* Copies the cover of a song's album. 1 = done, 0 = not ready yet (now requested), -1 = it has none. */
int      thumbs_get(uint32_t song_id, bool large, uint16_t *px);
uint32_t thumbs_generation(void);                           /* changes when a requested one is ready */
void     thumbs_again(void);                                /* a music server's cover has come: whoever waits asks again */
bool     thumbs_first(void (*job)(void));                    /* a board: this job, on the same task, before any more covers. false: there is no task */
/* A song of another Tape Deck's plays, and its picture came with it: its album has one from now on, if it had none. Any task; img stays the caller's */
void     thumbs_offer(uint32_t song_id, const uint8_t *img, size_t len);
uint32_t thumbs_offered(void);                              /* changes with that: an album that was said to have none may have one */
void     thumbs_retry_missing(void);                        /* look again for albums that had no cover; lists on screen do so, too */

/* JPEG → both sizes, centre-cropped. false if it can't be decoded. */
bool     thumb_make(const uint8_t *jpeg, size_t len, uint16_t *s, uint16_t *l);
