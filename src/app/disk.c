#include "app/disk.h"

#ifdef __riscv                                               /* the linker puts these in front of the card driver and FatFs's lock: src/CMakeLists.txt */
#include "ff.h"
#include "sdmmc_cmd.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TASKS 4
#define FIRST_PRIO 7                                         /* the music, and what is recorded */
static _Atomic int s_first;                              /* so many of those wait for the card */
static TaskHandle_t s_back[TASKS];
static disk_use_t   s_use;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static disk_sum_t   s_sum;                               /* since switching on */

static uint64_t now(void) { return (uint64_t)esp_timer_get_time(); }
static bool in_back(void)
{
    const TaskHandle_t me = xTaskGetCurrentTaskHandle();
    for (int i = 0; i < TASKS; i++) if (s_back[i] == me) return true;
    return false;
}

void disk_back(void)
{
    if (in_back()) return;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < TASKS; i++) if (!s_back[i]) { s_back[i] = xTaskGetCurrentTaskHandle(); break; }
    portEXIT_CRITICAL(&s_mux);
}

void disk_did(uint64_t from, bool write, uint32_t bytes)
{
    const uint64_t to = now();
    const bool back = in_back();
    portENTER_CRITICAL(&s_mux);
    disk_use_did(&s_use, from, to, back, write, bytes);
    if (write) { s_sum.written += bytes; s_sum.writes++; }
    else { s_sum.read += bytes; s_sum.reads++; }
    portEXIT_CRITICAL(&s_mux);
}

esp_err_t __real_sdmmc_read_sectors(sdmmc_card_t *card, void *dst, size_t at, size_t n);
esp_err_t __wrap_sdmmc_read_sectors(sdmmc_card_t *card, void *dst, size_t at, size_t n)
{
    const uint64_t t = now();
    const esp_err_t e = __real_sdmmc_read_sectors(card, dst, at, n);
    disk_did(t, false, (uint32_t)n * 512);
    return e;
}
esp_err_t __real_sdmmc_write_sectors(sdmmc_card_t *card, const void *src, size_t at, size_t n);
esp_err_t __wrap_sdmmc_write_sectors(sdmmc_card_t *card, const void *src, size_t at, size_t n)
{
    const uint64_t t = now();
    const esp_err_t e = __real_sdmmc_write_sectors(card, src, at, n);
    disk_did(t, true, (uint32_t)n * 512);
    return e;
}
int __real_ff_mutex_take(int vol);
int __wrap_ff_mutex_take(int vol)
{
    const uint64_t t = now();
    /* FreeRTOS hands a mutex to nobody: who gives it back on one core and wants it again at once has it before whoever waited on the
     * other one is awake, over and over. The music waited for a second and more that way. So the others wait until it has had its turn */
    const bool first = uxTaskPriorityGet(NULL) >= FIRST_PRIO;
    if (first) s_first++;
    /* only at a volume's own lock. The system's lock (FF_VOLUMES) is taken by whoever holds a volume's: waiting there for the music, which
     * waits for that volume, was 10 s of silence, until FatFs gave up */
    else while (vol < FF_VOLUMES && s_first) vTaskDelay(1);
    const int ok = __real_ff_mutex_take(vol);
    if (first) s_first--;
    const uint64_t to = now();
    if (to - t > 100 && !in_back()) {
        portENTER_CRITICAL(&s_mux);
        disk_use_waited(&s_use, to, (uint32_t)(to - t));
        portEXIT_CRITICAL(&s_mux);
    }
    return ok;
}

bool disk_free(void)
{
    portENTER_CRITICAL(&s_mux);
    const bool ok = disk_use_free(&s_use, now());
    portEXIT_CRITICAL(&s_mux);
    return ok;
}
bool disk_now(disk_use_now_t *out)
{
    portENTER_CRITICAL(&s_mux);
    disk_use_now(&s_use, now(), out);
    portEXIT_CRITICAL(&s_mux);
    return true;
}
void disk_log(void)
{
    disk_use_now_t n;
    disk_now(&n);
    ESP_LOGI("disk", "card busy %u %% in front (%u KB/s), %u %% in the background (%u KB/s); longest read %u ms, write %u ms, wait in front %u ms",
             n.front, (unsigned)n.front_kb, n.back, (unsigned)n.back_kb, (unsigned)n.read_most, (unsigned)n.write_most, (unsigned)n.waited_most);
}
void disk_sum(disk_sum_t *out)
{
    portENTER_CRITICAL(&s_mux);
    *out = s_sum;
    portEXIT_CRITICAL(&s_mux);
}
#else
void disk_back(void) { }
void disk_sum(disk_sum_t *out) { *out = (disk_sum_t){ 0 }; }
bool disk_free(void) { return true; }
bool disk_now(disk_use_now_t *out) { (void)out; return false; }
void disk_log(void) { }
#endif
