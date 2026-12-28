#pragma once
/* How much memory is taken, and how much a block takes, as the computer the tests run on says it: macOS or Linux.
 * Under Linux's address checks the first is 0, so limits on it hold there without saying anything. */
#include <stddef.h>
#ifdef __APPLE__
#include <malloc/malloc.h>
static inline size_t heap_in_use(void) { malloc_statistics_t s; malloc_zone_statistics(NULL, &s); return s.size_in_use; }
#else
#include <malloc.h>
#define malloc_size malloc_usable_size
static inline size_t heap_in_use(void) { const struct mallinfo2 m = mallinfo2(); return m.uordblks + m.hblkhd; }
#endif
