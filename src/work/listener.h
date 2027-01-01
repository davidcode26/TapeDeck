#pragma once
/*
 * Listens to the songs, some at a time (hearing_at_once), and writes down what each sounds like (lib/sounds.h): where there is a model (work/hearing.h), when it may
 * work, and with nothing else to do on the workbench. The slices of a song are made of the same sound (work/borrowed.h). Then it brings the tables up to date that are made of it
 * (lib/fits.h); that happens on every device, also with what others heard.
 * Songs that only another deck of the group has are fetched for it, if that deck is there, and deleted again (server/decks.h).
 * For the workbench's task only, but for listener_count.
 */
#include <stdbool.h>
#include <stdint.h>

/* One song, or a part of the way to the next; as slicer_work */
bool listener_work(bool (*on)(void *ctx), void *ctx);
/* The workbench's: is that song still to be listened to here? Then its slices are made on the way (work/borrowed.h) */
bool listener_will(uint32_t id);
/* The tables alone, before the prints: those of thousands of new songs take hours, and without tables no search by sound finds anything. After a start,
 * and when much is new. true: it was stopped, and is to go on. And, for any task: have they been brought up to date since the start? */
bool listener_tables(bool (*on)(void *ctx), void *ctx);
bool listener_tabled(void);
/* The song that plays, before all other work: every other song waits for hours while there are thousands of new ones, and its parts are wanted now.
 * listener_first is the workbench's: true: it is at it. The others are for any task: which song; and how many of these have been listened to */
void listener_want(uint32_t id);
bool listener_first(bool (*on)(void *ctx), void *ctx);
uint32_t listener_firsts(void);
/* After it, those that something is to be compared with: in place of the ones asked for before. false: nothing here may listen now.
 * And how many of them, and of what plays, aren't done */
#define LISTENER_ASKED 12
bool listener_ask(const uint32_t *id, uint32_t n);
uint32_t listener_left(void);
/* A song whose parts somebody wants to see: right after what plays, the latest first. false: nothing here may listen now. And is it still to come? */
bool listener_open(uint32_t id);
bool listener_waits(uint32_t id);
/* Any task. How many of the songs are listened to. false: that isn't known, or nothing here listens */
bool listener_count(uint32_t *done, uint32_t *all);
/* Any task. How long the rest takes, in s, if it goes on as with the last songs; others that help make it shorter. 0: not known yet, or nothing is left */
uint32_t listener_eta(void);
