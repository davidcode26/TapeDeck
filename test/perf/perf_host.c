/* test/perf/perf.h on a computer. Memory: every malloc, calloc, realloc, strdup and free of the deck's code comes through here (run.sh renames them when it
 * compiles that code), and is counted by what the system's allocator really set aside. The card: every fread and fwrite, and bigfile's reads and writes.
 * What the C library takes for itself, as for an open file, isn't counted */
#include "perf.h"
#include "audiofiles/bigfile.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __APPLE__
#include <malloc/malloc.h>
#define ROOM(p) malloc_size(p)
#else
#include <malloc.h>
#define ROOM(p) malloc_usable_size(p)
#endif

static atomic_llong s_held, s_most;
static atomic_ullong s_read, s_written;
static int64_t s_wall, s_cpu, s_held0;

static void took(void *p)
{
    if (!p) return;
    const long long now = atomic_fetch_add(&s_held, (long long)ROOM(p)) + (long long)ROOM(p);
    for (long long most = atomic_load(&s_most); now > most && !atomic_compare_exchange_weak(&s_most, &most, now); ) { }
}
static void gave(void *p) { if (p) s_held -= (int64_t)ROOM(p); }
void *perf_malloc(size_t n) { void *p = malloc(n); took(p); return p; }
void *perf_calloc(size_t a, size_t b) { void *p = calloc(a, b); took(p); return p; }
void *perf_realloc(void *o, size_t n) { const int64_t was = o ? (int64_t)ROOM(o) : 0; void *p = realloc(o, n); if (p || !n) { s_held -= was; took(p); } return p; }
char *perf_strdup(const char *s) { char *p = strdup(s); took(p); return p; }
void perf_free(void *p) { gave(p); free(p); }
size_t perf_fread(void *b, size_t size, size_t n, FILE *f) { const size_t got = fread(b, size, n, f); s_read += got * size; return got; }
size_t perf_fwrite(const void *b, size_t size, size_t n, FILE *f) { const size_t put = fwrite(b, size, n, f); s_written += put * size; return put; }
size_t perf_bf_read(bf_t *f, void *b, size_t n) { const size_t got = bf_read(f, b, n); s_read += got; return got; }
size_t perf_bf_write(bf_t *f, const void *b, size_t n) { const size_t put = bf_write(f, b, n); s_written += put; return put; }

static int64_t clock_us(clockid_t c) { struct timespec t; clock_gettime(c, &t); return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
void perf_begin(void) { s_held0 = s_held; s_most = s_held; s_read = s_written = 0; s_wall = clock_us(CLOCK_MONOTONIC); s_cpu = clock_us(CLOCK_PROCESS_CPUTIME_ID); }
void perf_end(perf_t *p)
{
    p->wall_us = clock_us(CLOCK_MONOTONIC) - s_wall;
    p->cpu_us = clock_us(CLOCK_PROCESS_CPUTIME_ID) - s_cpu;
    p->peak = s_most - s_held0;
    p->kept = s_held - s_held0;
    p->read = s_read; p->written = s_written;
    p->held = s_held; p->chip = -1; p->cycles = -1; p->asks = -1;
}
const char *perf_where(void)
{
#ifdef __APPLE__
    return "a Mac";
#else
    return "Linux";
#endif
}

void perf_locks(bool on) { (void)on; }
void perf_locks_print(void) { }
