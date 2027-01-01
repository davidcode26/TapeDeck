/* The apps' mutexes (mac/chip.c) as FreeRTOS's are: one at a time, as long as they are told to, and who has one is hurried for who waits for it. mac/test/run.sh */
#include "chip.h"
#include <assert.h>
#include <pthread.h>
static SemaphoreHandle_t s_a, s_b, s_bin;
static _Atomic int s_in, s_turns, s_ends, s_stop;
static int s_plain;
static double ms(void) { return esp_timer_get_time() / 1000.0; }

static void crowd(void *arg)
{
    const int k = (int)(intptr_t)arg;
    for (int i = 0; i < 4000; i++) {
        const bool both = (i + k) % 3 == 0, try = (i + k) % 7 == 0;
        if (!xSemaphoreTakeRecursive(s_a, try ? (i % 2) : portMAX_DELAY)) { assert(try); continue; }
        if (i % 5 == 0) { xSemaphoreTakeRecursive(s_a, portMAX_DELAY); xSemaphoreGiveRecursive(s_a); }
        assert(++s_in == 1);
        s_plain++;
        if (both) { xSemaphoreTake(s_b, portMAX_DELAY); xSemaphoreGive(s_b); }
        assert(--s_in == 0);
        s_turns++;
        xSemaphoreGiveRecursive(s_a);
    }
    s_ends++;
    vTaskDelete(NULL);
}
static void burn(void *arg) { (void)arg; volatile unsigned x = 0; while (!s_stop) x++; s_ends++; vTaskDelete(NULL); }
/* Has the lock most of the time and is the work behind everything */
static void behind(void *arg)
{
    (void)arg;
    while (!s_stop) { xSemaphoreTakeRecursive(s_a, portMAX_DELAY); for (volatile int i = 0; i < 1500000; i++) {} xSemaphoreGiveRecursive(s_a); }
    s_ends++;
    vTaskDelete(NULL);
}
static double s_most, s_sum;
static int s_n;
static void screen(void *arg)
{
    (void)arg;
    const double end = ms() + 4000;
    while (ms() < end) { const double t = ms(); xSemaphoreTakeRecursive(s_a, portMAX_DELAY); const double d = ms() - t; xSemaphoreGiveRecursive(s_a); s_sum += d; s_n++; if (d > s_most) s_most = d; vTaskDelay(8); }
    s_stop = 1;
    s_ends++;
    vTaskDelete(NULL);
}
static void keeper(void *arg) { (void)arg; xSemaphoreTake(s_b, portMAX_DELAY); xSemaphoreGive(s_bin); vTaskDelay(150); xSemaphoreGive(s_b); s_ends++; vTaskDelete(NULL); }
static void go(void (*f)(void *), int k, int prio) { assert(xTaskCreatePinnedToCore(f, "t", 0, (void *)(intptr_t)k, prio, NULL, 0) == pdPASS); }
static void ended(int n) { const double t = ms(); while (s_ends < n) { assert(ms() - t < 40000); vTaskDelay(5); } s_ends = 0; }

int main(int argc, char **argv)
{
    (void)argv;
    s_a = xSemaphoreCreateRecursiveMutex(); s_b = xSemaphoreCreateMutex(); s_bin = xSemaphoreCreateBinary();
    assert(!xSemaphoreTake(s_bin, 20));
    static const int prio[] = { 1, 1, 2, 2, 4, 4, 9, 1 };
    for (int i = 0; i < 8; i++) go(crowd, i, prio[i]);
    ended(8);
    assert(s_plain == s_turns);
    printf("one at a time: %d turns\n", (int)s_turns);
    go(keeper, 0, 1);
    xSemaphoreTake(s_bin, portMAX_DELAY);
    double t = ms();
    assert(!xSemaphoreTake(s_b, 0) && ms() - t < 20);
    assert(!xSemaphoreTake(s_b, 40) && ms() - t >= 39);
    assert(xSemaphoreTake(s_b, portMAX_DELAY) && ms() - t >= 100);
    xSemaphoreGive(s_b);
    ended(1);
    puts("time limits: kept");
    if (argc > 1) return 0;                                  /* the rest measures: not beside the race detector */
    const int cores = (int)sysconf(_SC_NPROCESSORS_ONLN);
    for (int i = 0; i < cores * 2; i++) go(burn, 0, 2);
    go(behind, 0, 1);
    go(screen, 0, 4);
    ended(cores * 2 + 2);
    printf("with all %d processors busy the screen waited %.1f ms on average, %.0f at most (%d times)\n", cores, s_sum / s_n, s_most, s_n);
    return 0;
}
