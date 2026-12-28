#pragma once
/* What a step of test/perf/perf.c took. Each kind of machine counts its own way: perf_host.c on a computer, perf_esp.c on a board or in its emulator */
#include <stdint.h>

typedef struct {
    int64_t  wall_us;                                        /* by the clock */
    int64_t  cpu_us;                                         /* the processor's time, all tasks together. -1: can't be told here */
    int64_t  peak;                                           /* the most memory it held at once, over what was held before it began, in bytes */
    int64_t  kept;                                           /* what it still holds at its end: caches, and what the answer itself takes */
    uint64_t read, written;                                  /* bytes from and to the card */
} perf_t;

void perf_begin(void);
void perf_end(perf_t *p);
const char *perf_where(void);                                /* "a Mac", "Linux", "ESP32-S31 in esp-emu" */
