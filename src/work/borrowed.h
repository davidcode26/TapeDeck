#pragma once
/*
 * The slices (lib/slicebook.h) that are made while a song is listened to for what it sounds like (work/listener.h): its file is decoded once for both.
 * Songs of this deck that somebody has listened to before get theirs from work/slicer.h.
 * And those of songs that only another deck of the group has (server/decks.h), for one that makes none itself: the boards don't, they only pass on what
 * others made. What is still without them after the listening is fetched for them: only from a deck that makes none. All others make those of
 * their own songs, and the decks pass them on, so hardly any are made twice.
 */
#include <stdbool.h>
#include <stdint.h>
#include "work/render.h"

typedef struct { uint8_t *narrow, *wide; int blocks; bool wanted; } borrowed_t;      /* wanted before, there after */

#ifndef TD_NO_PRINTS
/* The workbench's task: does such a song, or one that is here, lack them? */
bool borrowed_lacks(uint32_t id, borrowed_t *b);
/* Any task: render_sound, and they are made on the way if they are wanted */
rn_result_t borrowed_sound(const char *path, songparts_t **out, borrowed_t *b, rn_tick_t on, void *ctx);
/* The workbench's: writes them down, and gives the memory back */
void borrowed_keep(uint32_t id, borrowed_t *b);
/* The workbench's, when there is nothing else to do: one song, or a part of the way to the next; as slicer_work */
bool borrowed_work(bool (*on)(void *ctx), void *ctx);
#else
static inline bool borrowed_lacks(uint32_t id, borrowed_t *b) { (void)id; *b = (borrowed_t){ 0 }; return false; }
static inline rn_result_t borrowed_sound(const char *path, songparts_t **out, borrowed_t *b, rn_tick_t on, void *ctx) { (void)b; return render_sound(path, out, NULL, on, ctx); }
static inline void borrowed_keep(uint32_t id, borrowed_t *b) { (void)id; (void)b; }
static inline bool borrowed_work(bool (*on)(void *), void *ctx) { (void)on; (void)ctx; return false; }
#endif
