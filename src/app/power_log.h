#pragma once
/*
 * What the battery had to give, for what: TapeDeck/power.csv, a line for every stretch of doing one thing,
 * at most ten minutes long. Only on battery; the fuel gauge does the measuring.
 *
 * Awake, the current is the average of readings five seconds apart. Asleep nothing may be read without
 * waking up, so it is worked out from the charge that went missing. The gauge counts whole mAh: a sleep
 * of an hour or more gives a useful figure, a short one doesn't, and the number of mAh says which it is.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PL_STRETCH_MS (10 * 60 * 1000u)
#define PL_WHAT       48

typedef struct { int mv, ma, left_mah, count, percent; } pl_reading_t;      /* ma: positive = out of the battery */

typedef struct {
    char         what[PL_WHAT];                 /* "playing,bluetooth,screen off"; "" = nothing going on */
    uint32_t     since, n;
    int64_t      sum_ma, sum_mv;
    pl_reading_t first, last;
} pl_t;

/* A reading. True: a stretch has ended with it, and `line` is what to write (with its newline, without
 * the time). what NULL: not on battery any more. */
bool pl_add(pl_t *p, const char *what, const pl_reading_t *r, uint32_t now_ms, char *line, size_t cap);
/* A sleep that has ended: before and after. False: it was charged meanwhile, or no time passed. */
bool pl_slept(const char *what, const pl_reading_t *a, const pl_reading_t *b, uint32_t ms, char *line, size_t cap);

extern const char pl_head[];

void power_log_write(const char *line);         /* with the time in front; does nothing without a card */
