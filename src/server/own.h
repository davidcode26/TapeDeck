#pragma once
/*
 * The deck's own music server: Subsonic, like the ones it plays from (server/subsonic.h), for the songs on its card. The other Tape
 * Decks of the group play from it (server/decks.h), and any player that speaks Subsonic can, with the login on the group's page.
 *
 * It only reads. A song's id is its track ID, the same on every deck; what is given out is the best file of it, as it is, from any
 * byte on. Nothing is made smaller or another format. Answers are in XML, not in JSON.
 *
 * Beside Subsonic's own requests there are some for the other decks. tapeDeckSlices?w=<0 or 1>&f=<file ID>&f=... gives the narrow (0) or wide slices of up to
 * OWN_SLICES files (lib/slicebook.h), those it has: OWN_MAGIC, then of each an own_slices_t and its blocks. Songs also say their file ID and exact length.
 * It gives those it has of other decks' songs, too. tapeDeckSliced?w=..&from=<n> says which there are, from its n-th on: OWN_LIST, an
 * own_list_t, and an own_row_t for each. File IDs are each device's own, so a song that both have is found by its track ID.
 * (Until version 2 of docs/SYNC.md there was tapeDeckPrints, with an older kind of print. Whoever asks for those is told that there are none.)
 * And tapeDeckLyrics?f=<file ID>&f=... says of up to OWN_LYRICS files whether they have lyrics, beside them or in their tags: OWN_WORDS,
 * then a line for each one that is here: its ID and 0: none, 1: just text, 2: timed.
 *
 * One request for each connection. Portable C; the connection comes from outside (net/group.c). About 6 KB of stack.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int  (*some)(void *arg, void *buf, size_t n);              /* what has come, at least a byte; 0: it is over, or takes too long */
    bool (*write)(void *arg, const void *buf, size_t n);       /* all n, or false */
    void (*calm)(void *arg);                                   /* before each piece of a file: may wait, so that what plays here isn't disturbed */
    void *arg;
} own_io_t;

#define OWN_SLICES 16
#define OWN_MAGIC  "TDslice1"
#define OWN_LYRICS 16
#define OWN_WORDS  "TDlyrics1\n"
typedef struct { uint64_t file; uint32_t ms; uint16_t blocks, none; } own_slices_t;
#define OWN_LIST "TDhave02"
#ifndef OWN_ROWS
#define OWN_ROWS 1024                        /* at once */
#endif
typedef struct { uint32_t age, next, rows; } own_list_t;      /* age: with another one the songs have other numbers. next: to go on from; 0: that was all */
typedef struct { uint64_t file, song; uint32_t ms, none; } own_row_t;

#define OWN_USER "tapedeck"
#define OWN_PASS 17                                            /* with the 0 at its end */

/* false: it broke off, or whoever it was isn't let in */
bool own_answer(const own_io_t *io, const char *pass, const char *name);
/* Someone is probably playing songs from here: for as long as the last two it got take, as the next one is fetched ahead */
bool own_lending(void);
/* An address of a home's network, or a private one (VPN), and not one of the internet */
bool own_local(const uint8_t ip[4]);
/* Changes whenever the songs on the card do */
unsigned own_stamp(unsigned *songs);
