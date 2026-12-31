/* See who_holds.h. The heap calls the two hooks after it has let go of its lock, from any task or interrupt. */
#include "sdkconfig.h"
#if defined(TD_HEADLESS) && defined(CONFIG_HEAP_USE_HOOKS) && !defined(CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS)      /* with those, spk_out.c has the hooks */
#include "app/psram.h"
#include "board/who_holds.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_private/cache_utils.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

#define BLOCKS 4096                              /* a power of 2 */
#define SITES  1024
#define CALLS  8                                 /* of the callers, the nearest first */
#define ALIKE  4                                 /* so many of them make a place its own */
#define DEEP   200                               /* words of the stack looked through for them */
#define GONE   ((void *)1)

typedef struct { void *p; uint32_t size; uint16_t site; } block_t;
typedef struct { uint32_t from[CALLS]; char task[12]; uint32_t bytes, n, then; } site_t;     /* then: bytes at the lowest point */
static block_t s_block[BLOCKS] IN_PSRAM;
static site_t  s_site[SITES] IN_PSRAM;
static uint32_t s_sites, s_held, s_most, s_lost, s_free_then;
static bool s_on;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
extern char _instruction_reserved_start, _instruction_reserved_end, _iram_text_start, _iram_text_end;

/* from the first constructor on: PSRAM is there by then. What was asked for earlier is in the sum "from before" */
__attribute__((constructor)) static void begin(void) { s_on = true; }

/* is there a call just before this address? Then it may be one that a function returns to */
static bool returns_to(uint32_t a)
{
    const bool in = (a >= (uint32_t)&_instruction_reserved_start + 4 && a < (uint32_t)&_instruction_reserved_end) ||
                    (a >= (uint32_t)&_iram_text_start + 4 && a < (uint32_t)&_iram_text_end);
    if (!in || a & 1) return false;
    const uint16_t lo = *(const uint16_t *)(a - 4), hi = *(const uint16_t *)(a - 2);
    if (((lo & 0x7f) == 0x6f || (lo & 0x7f) == 0x67) && ((lo >> 7) & 31) == 1) return true;       /* jal ra, jalr ra */
    return (hi & 0xf07f) == 0x9002 && (hi & 0x0f80);                                              /* c.jalr */
}

static uint32_t slot_of(const void *p) { return ((uint32_t)p >> 2) * 2654435761u >> 20 & (BLOCKS - 1); }

static void drop(void *p)                        /* locked */
{
    for (uint32_t i = slot_of(p), k = 0; k < BLOCKS && s_block[i].p; i = (i + 1) & (BLOCKS - 1), k++)
        if (s_block[i].p == p) {
            site_t *t = &s_site[s_block[i].site];
            t->bytes -= s_block[i].size;
            t->n--;
            s_held -= s_block[i].size;
            s_block[i].p = GONE;
            return;
        }
}

void esp_heap_trace_free_hook(void *p)
{
    if (!s_on || !p || !esp_ptr_internal(p) || !spi_flash_cache_enabled()) return;
    portENTER_CRITICAL_SAFE(&s_mux);
    drop(p);
    portEXIT_CRITICAL_SAFE(&s_mux);
}

void esp_heap_trace_alloc_hook(void *p, size_t size, uint32_t caps)
{
    (void)caps;
    if (!s_on || !p || !esp_ptr_internal(p) || !spi_flash_cache_enabled()) return;
    uint32_t from[CALLS] = { 0 };
    const uint32_t *sp = __builtin_frame_address(0);
    for (int i = 0, n = 0; i < DEEP && n < CALLS; i++) {
        if (!(((uint32_t)&sp[i]) & 0x3ff) && !esp_ptr_internal(&sp[i]) && !esp_ptr_external_ram(&sp[i])) break;
        if (returns_to(sp[i])) from[n++] = sp[i];
    }
    const char *task = xPortInIsrContext() ? "interrupt" : xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED ? "start" : pcTaskGetName(NULL);
    size = (size + 7) & ~3u;                     /* with the heap's own word */

    portENTER_CRITICAL_SAFE(&s_mux);
    drop(p);                                     /* a realloc that stayed where it was */
    uint32_t s = 0;
    while (s < s_sites && (memcmp(s_site[s].from, from, ALIKE * sizeof *from) || strncmp(s_site[s].task, task, sizeof s_site[s].task - 1))) s++;
    if (s == s_sites && s_sites < SITES) {
        memcpy(s_site[s].from, from, sizeof from);
        strlcpy(s_site[s].task, task, sizeof s_site[s].task);
        s_sites++;
    }
    uint32_t i = slot_of(p), k = 0;
    while (k < BLOCKS && s_block[i].p && s_block[i].p != GONE) { i = (i + 1) & (BLOCKS - 1); k++; }
    if (s < SITES && k < BLOCKS) {
        s_block[i] = (block_t){ p, size, (uint16_t)s };
        s_site[s].bytes += size;
        s_site[s].n++;
        s_held += size;
        if (s_held > s_most + 512) {             /* less is free than ever: who has it? */
            s_most = s_held;
            for (uint32_t j = 0; j < s_sites; j++) s_site[j].then = s_site[j].bytes;
            s_free_then = 0;
        }
    } else s_lost++;
    const bool low = !s_free_then;
    portEXIT_CRITICAL_SAFE(&s_mux);
    if (low) s_free_then = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) + 1;
}

void who_holds_again(void)
{
    portENTER_CRITICAL_SAFE(&s_mux);
    s_most = 0;
    portEXIT_CRITICAL_SAFE(&s_mux);
}

void who_holds(who_say_t say, void *arg)
{
    char line[180];
    multi_heap_info_t h;
    heap_caps_get_info(&h, MALLOC_CAP_INTERNAL);
    snprintf(line, sizeof line, "free %u, largest %u, taken %u in %u blocks; followed %u, most %u with %u free; places %u, not followed %u\n",
             (unsigned)h.total_free_bytes, (unsigned)h.largest_free_block, (unsigned)h.total_allocated_bytes, (unsigned)h.allocated_blocks,
             (unsigned)s_held, (unsigned)s_most, (unsigned)(s_free_then ? s_free_then - 1 : 0), (unsigned)s_sites, (unsigned)s_lost);
    say(line, arg);
    for (uint32_t s = 0; s < s_sites; s++) {
        const site_t t = s_site[s];
        if (!t.bytes && !t.then) continue;
        int at = snprintf(line, sizeof line, "%u %u %u ", (unsigned)t.bytes, (unsigned)t.n, (unsigned)t.then);
        for (int i = 0; i < CALLS; i++) at += snprintf(line + at, sizeof line - (size_t)at, "%x ", (unsigned)t.from[i]);
        snprintf(line + at, sizeof line - (size_t)at, "%s\n", t.task);
        say(line, arg);
    }
}
#endif
