#pragma once
#include <stdbool.h>
/* What a step of test/perf/perf.c took. Each kind of machine counts its own way: perf_host.c on a computer, perf_esp.c on a board or in its emulator */
#include <stdint.h>

typedef struct {
    int64_t  wall_us;                                        /* by the clock */
    int64_t  cpu_us;                                         /* the processor's time: on a computer all tasks together, on a board the test's own. -1: can't be told */
    int64_t  cycles;                                         /* on a board: the processor's cycles in the test's task. -1: a computer doesn't say */
    int64_t  peak;                                           /* the most memory it held at once, over what was held before it began, in bytes */
    int64_t  kept;                                           /* what it still holds at its end: caches, and what the answer itself takes */
    uint64_t read, written;                                  /* bytes from and to the card */
    int64_t  asks;                                           /* in how many pieces: each is a command to the card. -1: a computer doesn't say */
    int64_t  held;                                           /* all the memory in use at its end */
    int64_t  chip;                                           /* of it, in the chip's own memory and not in PSRAM. -1: a computer has only one kind */
} perf_t;

void perf_begin(void);
void perf_end(perf_t *p);
int perf_run(const char *folder, const char *csv);          /* a folder of tools/mocklib/make.sh. 0: all went well */
void perf_scan_card(void);                                   /* after it: the look whether the card changed */
int perf_run_card(void);                                     /* the same from the deck's own card, which make_card.sh filled */
const char *perf_where(void);                                /* "a Mac", "Linux", "ESP32-S31 in esp-emu" */
/* On a board, when built to say who takes the locks (perf_esp.c): begins or ends the noting, and prints it. Otherwise nothing */
void perf_locks(bool on);
void perf_locks_print(void);
