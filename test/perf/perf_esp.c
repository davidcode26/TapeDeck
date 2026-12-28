/* test/perf/perf.h on a board, or in its emulator. Memory is the heap's own count, the chip's memory and PSRAM together; the most held at once comes
 * from the heap's low mark, which each part of the heap keeps for itself, so it can come out a little high. The card: whole sectors as the driver
 * reads and writes them (app/disk.c), so the file system's own reading is in it. The processor: its cycle counter has 32 bits and is around in
 * some 13 s, so every tick of the system adds what it counted since the last tick to a sum, if the test's task is the one running then: its
 * cycles, without the waiting for the card. The test stays on one core (main.c), whose counter this is */
#ifdef ESP_PLATFORM
#include "perf.h"
#include "app/disk.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_cpu.h"
#include "esp_freertos_hooks.h"
#include "esp_private/esp_clk.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static int64_t s_t, s_free;
static disk_sum_t s_card;                                   /* the card when the step began */
static TaskHandle_t s_task;
static uint32_t s_last;                                      /* the counter at the last tick, or at the beginning */
static uint64_t s_busy, s_busy0;                             /* cycles in the test's task */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static void count(bool mine)
{
    const uint32_t now = (uint32_t)esp_cpu_get_cycle_count();
    if (mine) s_busy += now - s_last;                        /* right also when it went around once */
    s_last = now;
}
static void IRAM_ATTR tick(void) { portENTER_CRITICAL_ISR(&s_mux); count(xTaskGetCurrentTaskHandleForCore(xPortGetCoreID()) == s_task); portEXIT_CRITICAL_ISR(&s_mux); }

static int64_t in_use(uint32_t caps) { return (int64_t)heap_caps_get_total_size(caps) - (int64_t)heap_caps_get_free_size(caps); }
void perf_begin(void)
{
    if (!s_task) { s_task = xTaskGetCurrentTaskHandle(); s_last = (uint32_t)esp_cpu_get_cycle_count(); esp_register_freertos_tick_hook_for_cpu(tick, (UBaseType_t)xPortGetCoreID()); }
    portENTER_CRITICAL(&s_mux); count(true); s_busy0 = s_busy; portEXIT_CRITICAL(&s_mux);
    heap_caps_monitor_local_minimum_free_size_start();
    s_free = (int64_t)heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
    disk_sum(&s_card);
    s_t = esp_timer_get_time();
    perf_locks(true);
}
void perf_end(perf_t *p)
{
    disk_sum_t d;
    perf_locks(false);
    portENTER_CRITICAL(&s_mux); count(true); p->cycles = (int64_t)(s_busy - s_busy0); portEXIT_CRITICAL(&s_mux);
    p->wall_us = esp_timer_get_time() - s_t;
    p->cpu_us = p->cycles / (esp_clk_cpu_freq() / 1000000);
    disk_sum(&d);
    p->read = d.read - s_card.read; p->written = d.written - s_card.written;
    p->asks = (int64_t)(d.reads - s_card.reads) + (d.writes - s_card.writes);
    p->peak = s_free - (int64_t)heap_caps_get_minimum_free_size(MALLOC_CAP_DEFAULT);
    p->kept = s_free - (int64_t)heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
    p->held = in_use(MALLOC_CAP_DEFAULT);
    p->chip = in_use(MALLOC_CAP_INTERNAL);
    heap_caps_monitor_local_minimum_free_size_stop();
}
const char *perf_where(void) { return "an ESP32-S31"; }

/* Who takes the locks: with -DPERF_LOCKS=1 and the linker's --wrap for each of these (emu.sh, LOCKS=1), every call from the test's core outside
 * an interrupt is noted with the address it came from, while a question is being asked. Slows everything: not for the other numbers. */
#ifdef PERF_LOCKS
#include "freertos/queue.h"
#include <pthread.h>
#include <sys/lock.h>
#include <stdio.h>
#include <string.h>
#define SLOTS 1024
static struct { uint32_t pc; uint32_t n; char kind; } s_lock[SLOTS];
static volatile bool s_noting;
static uint32_t s_kind[128];                                 /* how many of each kind since the question began */
static inline void IRAM_ATTR note(char kind, void *from)
{
    if (!s_noting || xPortGetCoreID() != 1 || xPortInIsrContext()) return;
    s_kind[(int)kind]++;
    const uint32_t pc = (uint32_t)from;
    for (uint32_t i = (pc >> 1) * 2654435761u % SLOTS, k = 0; k < SLOTS; k++, i = (i + 1) % SLOTS) {
        if (!s_lock[i].pc) { s_lock[i].pc = pc; s_lock[i].kind = kind; }
        if (s_lock[i].pc == pc && s_lock[i].kind == kind) { s_lock[i].n++; return; }
    }
}
#define WRAP(kind, ret, name, params, args) \
    ret __real_##name params; \
    ret IRAM_ATTR __wrap_##name params { note(kind, __builtin_return_address(0)); return __real_##name args; }
WRAP('C', BaseType_t, xPortEnterCriticalTimeout, (portMUX_TYPE *m, BaseType_t t), (m, t))
WRAP('Q', BaseType_t, xQueueSemaphoreTake, (QueueHandle_t q, TickType_t t), (q, t))
WRAP('R', BaseType_t, xQueueTakeMutexRecursive, (QueueHandle_t q, TickType_t t), (q, t))
WRAP('P', int, pthread_mutex_lock, (pthread_mutex_t *m), (m))
WRAP('L', void, _lock_acquire_recursive, (_lock_t *l), (l))
WRAP('A', void, _lock_acquire, (_lock_t *l), (l))
/* at the end of a question, before its row: what it took. STEP, critical sections, FreeRTOS mutexes (plain, and those that may be taken again) */
void perf_locks(bool on)
{
    s_noting = on;
    if (on) memset(s_kind, 0, sizeof s_kind);
    else printf("STEP %u %u %u\n", (unsigned)s_kind['C'], (unsigned)s_kind['Q'], (unsigned)s_kind['R']);
}
void perf_locks_print(void)
{
    s_noting = false;
    for (int i = 0; i < SLOTS; i++) if (s_lock[i].n >= 200) printf("LOCK %c %08x %u\n", s_lock[i].kind, (unsigned)s_lock[i].pc, (unsigned)s_lock[i].n);
}
#else
void perf_locks(bool on) { (void)on; }
void perf_locks_print(void) { }
#endif
#endif
