/* For measuring only: AGAIN=1 CACHE=... sh android/build.sh makes an app that hears some of the phone's own songs again and again, each time another way:
 * how many at once, on which cores, with or without the matrix unit. Nothing of it is kept or sent to others, and the usual listening is off. The log says how
 * long each way took, and from when to when in ms since the phone was started, as its energy meter counts (perfetto, android.power). Part of hearing.c */
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lib/library.h"
#include "songparts/record.h"
#include "songparts/songparts.h"
#include "work/render.h"
#include <sched.h>
#include <stdlib.h>
#include <time.h>

#define SONGS 8
extern bool songparts_net_plain;
static const struct { const char *name; bool plain; int at_once; unsigned long cores; } WAYS[] = {      /* 0-1: small cores, 2-5: middle, 6: big. What matters twice, in another order */
    { "unit 2 middle", false, 2, 0x3c }, { "unit 1 any", false, 1, 0x7f }, { "unit 1 middle", false, 1, 0x3c }, { "unit 2 small", false, 2, 0x03 },
    { "unit 1 any", false, 1, 0x7f }, { "unit 1 small", false, 1, 0x03 }, { "unit 2 middle", false, 2, 0x3c }, { "unit 1 middle", false, 1, 0x3c },
};
static struct { uint32_t id, ms; } s_again[SONGS];
static int s_agains;
static _Atomic int s_next, s_left;
static _Atomic uint32_t s_audio, s_good;
static const songparts_model_t *s_with;

static int64_t boot_ms(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }
static bool on_and_on(void *c, uint32_t p) { (void)c; (void)p; return true; }
static void one_of_them(void *arg)
{
    const unsigned long cores = (unsigned long)(uintptr_t)arg;
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int i = 0; i < 7; i++) if (cores >> i & 1) CPU_SET(i, &set);
    sched_setaffinity(0, sizeof set, &set);                  /* where there are fewer cores it stays as it is */
    for (int i; (i = s_next++) < s_agains;) {
        char path[LIB_PATH_MAX];
        songparts_t *s = NULL;
        size_t size;
        if (!*library_path(s_again[i].id, path) || render_sound(path, &s, NULL, on_and_on, NULL) != RN_OK) continue;
        uint8_t *rec = songparts_describe(s, s_with, &size);
        songparts_destroy(s);
        if (rec) { s_audio += s_again[i].ms / 1000; s_good++; }
        free(rec);
    }
    s_left--;
    vTaskDeleteWithCaps(NULL);
}
static void again(void *arg)
{
    (void)arg;
    lib_status_t st;
    do { vTaskDelay(pdMS_TO_TICKS(1000)); library_status(&st); } while (st.scanning || !library_files_between(0, LIB_NONE) || !s_assets || !s_fine || !s_plugged);
    ESP_LOGI(TAG, "again: idle from %lld", (long long)boot_ms());
    vTaskDelay(pdMS_TO_TICKS(75000));                        /* the start takes energy, too, and this is what the phone takes without us */
    uint64_t file;
    uint32_t id, ms, n = 0;
    for (uint32_t from = 0; (id = library_next_file(from, &file, &ms)) != LIB_NONE; from = id + 1) n += ms > 150000 && ms < 400000 && !library_lent(id);
    const uint32_t step = n / SONGS ? n / SONGS : 1;
    n = 0;
    for (uint32_t from = 0; s_agains < SONGS && (id = library_next_file(from, &file, &ms)) != LIB_NONE; from = id + 1)
        if (ms > 150000 && ms < 400000 && !library_lent(id) && n++ % step == 0) { s_again[s_agains].id = id; s_again[s_agains++].ms = ms; }
    s_with = hearing_open();
    ESP_LOGI(TAG, "again: %d songs", s_agains);
    for (size_t w = 0; s_with && s_agains && w < sizeof WAYS / sizeof *WAYS; w++) {
        while (!s_fine) vTaskDelay(pdMS_TO_TICKS(1000));
        songparts_net_plain = WAYS[w].plain;
        s_next = 0; s_audio = s_good = 0;
        s_left = WAYS[w].at_once;
        const int64_t from = boot_ms();
        for (int i = 0; i < WAYS[w].at_once; i++) if (xTaskCreatePinnedToCoreWithCaps(one_of_them, "ear_song", 16 * 1024, (void *)(uintptr_t)WAYS[w].cores, 1, NULL, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) s_left--;
        while (s_left > 0) vTaskDelay(pdMS_TO_TICKS(50));
        const int64_t to = boot_ms();
        ESP_LOGI(TAG, "again: %s | %u songs, %u s of music in %lld ms | %lld %lld", WAYS[w].name, (unsigned)s_good, (unsigned)s_audio, (long long)(to - from), (long long)from, (long long)to);
        vTaskDelay(pdMS_TO_TICKS(10000));                    /* so that each begins alike */
    }
    ESP_LOGI(TAG, "again: that was all");
    vTaskDeleteWithCaps(NULL);
}
static void hearing_again(void) { static bool on; if (!on) { on = true; xTaskCreatePinnedToCoreWithCaps(again, "again", 16 * 1024, NULL, 1, NULL, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); } }
