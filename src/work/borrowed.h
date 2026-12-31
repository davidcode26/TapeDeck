#pragma once
/*
 * The prints of songs that only another deck of the group has (server/decks.h), for one that makes none itself: the boards don't, they only pass on what others made. Such a song's
 * file is fetched to be listened to (work/listener.h), and its prints are made of the same file then. What is still without prints
 * after that, because somebody else has listened to it, is fetched for them. The decks pass on the older kind of print, so
 * hardly any is made twice; the slices (work/slicer.h) stay on the device that made them.
 */
#include <stdbool.h>
#include <stdint.h>

typedef struct { uint8_t *steps, *narrow, *wide; int n, blocks; bool print, slices; } borrowed_t;      /* print, slices: wanted before, there after */

#ifndef TD_NO_PRINTS
/* The workbench's task: what of the two such a song lacks. false: nothing */
bool borrowed_lacks(uint32_t id, borrowed_t *b);
/* Any task: makes them of the file. false: it was stopped */
bool borrowed_make(const char *path, borrowed_t *b, bool (*on)(void *ctx), void *ctx);
/* The workbench's: writes them down, and gives the memory back */
void borrowed_keep(uint32_t id, borrowed_t *b);
/* The workbench's, when there is nothing else to do: one song, or a part of the way to the next; as printer_work */
bool borrowed_work(bool (*on)(void *ctx), void *ctx);
#else
static inline bool borrowed_lacks(uint32_t id, borrowed_t *b) { (void)id; *b = (borrowed_t){ 0 }; return false; }
static inline bool borrowed_make(const char *path, borrowed_t *b, bool (*on)(void *), void *ctx) { (void)path; (void)b; (void)on; (void)ctx; return true; }
static inline void borrowed_keep(uint32_t id, borrowed_t *b) { (void)id; (void)b; }
static inline bool borrowed_work(bool (*on)(void *), void *ctx) { (void)on; (void)ctx; return false; }
#endif
