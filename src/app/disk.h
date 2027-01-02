#pragma once
/*
 * lib/disk_use for this deck's card: every read and write of it is timed, and every wait for it. Where there is no card of our own
 * (the Mac and iPhone apps, the tests), the background is always free to go on and there are no numbers.
 */
#include "lib/disk_use.h"
#include <stddef.h>

void disk_back(void);                       /* the calling task works in the background, for good */
bool disk_free(void);                       /* before its next piece: false: wait 20 ms and ask again */
bool disk_now(disk_use_now_t *out);         /* false: nothing is counted here */
void disk_log(void);
uint64_t disk_asks(bool write);               /* for a stick's driver: a piece begins. What disk_did wants to know. A board's disk light is on until then */
void disk_did(uint64_t from, bool write, uint32_t bytes);      /* for a stick's driver: one piece, begun at esp_timer_get_time() == from */
typedef struct { uint64_t read, written; uint32_t reads, writes; } disk_sum_t;
void disk_sum(disk_sum_t *out);              /* what went from and to the card since switching on: bytes, in whole sectors, and in how many pieces */
bool disk_lost(int vol);                     /* the card is gone: nobody gets at its files any more. True: and nobody is at them now (app/gate.h) */
void disk_what(char *out, size_t cap);       /* the file that the calling task reads or writes right now, by name */
