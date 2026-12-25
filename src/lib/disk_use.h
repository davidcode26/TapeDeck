#pragma once
/*
 * How busy the card is, and with whose work, so that the work in the background can take what is left and no more. A card does one
 * thing at a time, whatever the priorities of the tasks: a read that was begun is finished first, and a write can stop everything for
 * a tenth of a second and more while the card erases a block of some MB. So reads and writes are counted apart, and so is how long
 * the tasks in front had to wait. Only counting here; board/disk.c brings the numbers. Portable C, one caller at a time.
 */
#include <stdbool.h>
#include <stdint.h>

#define DU_SLOT_US 500000u
#define DU_SLOTS   6                                         /* looks back 2.5 to 3 s */
#define DU_FULL    70                                        /* percent: the background waits while more than that is in use */

typedef struct { uint32_t busy_us[2][2], bytes[2][2], longest_us[2], waited_us; } du_part_t;   /* [background][write]; longest: [write]; waited: in front, at most */
typedef struct { uint64_t slot; du_part_t s[DU_SLOTS], ever; uint64_t busy[2]; } disk_use_t;

typedef struct {
    uint8_t  front, back;                                    /* percent of the last 3 s */
    uint32_t front_kb, back_kb;                              /* KB a second */
    uint32_t read_ms, write_ms, waited_ms;                   /* the longest of each, in the last 3 s */
    uint32_t read_most, write_most, waited_most;             /* and ever, ms */
} disk_use_now_t;

void disk_use_did(disk_use_t *d, uint64_t from_us, uint64_t to_us, bool back, bool write, uint32_t bytes);
void disk_use_waited(disk_use_t *d, uint64_t now_us, uint32_t us);      /* a task in front, for the card to be free */
void disk_use_now(disk_use_t *d, uint64_t now_us, disk_use_now_t *out);
/* For the work in the background, before its next piece: may it, or shall it wait a little and ask again? */
bool disk_use_free(disk_use_t *d, uint64_t now_us);
