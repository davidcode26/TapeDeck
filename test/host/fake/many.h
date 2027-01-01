#pragma once
#ifndef _GNU_SOURCE
#define _GNU_SOURCE                          /* memmem, on Linux */
#endif
/* For test_idle.c, put before everything else (-include): several Tape Decks at once, each a process of its own, on a clock that runs SPEED times as fast.
 * Each task has its own bell, what is sent and which files are opened is counted, and the log goes to a file. */
#include "fake.h"
#include <sys/socket.h>
#ifndef SPEED
#define SPEED 10
#endif
int      many_task(void (*fn)(void *), void *arg, TaskHandle_t *h);
void     many_log(const char *tag, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
FILE    *many_fopen(const char *path, const char *how);
ssize_t  many_send(int fd, const void *p, size_t n, int flags);
TickType_t many_ticks(void);
#define xTaskCreatePinnedToCore(fn, n, st, a, pr, h, core) many_task(fn, a, h)
#define xTaskGetTickCount many_ticks
#undef vTaskDelay
#define vTaskDelay(ms) usleep((useconds_t)((ms) * 1000ull / SPEED))
#undef ESP_LOGI
#undef ESP_LOGW
#undef ESP_LOGE
#define ESP_LOGI(t, ...) many_log(t, __VA_ARGS__)
#define ESP_LOGW ESP_LOGI
#define ESP_LOGE ESP_LOGI
#define fopen many_fopen
#define send  many_send
#ifndef ESP_ERR_NVS_NOT_FOUND
#define ESP_ERR_NVS_NOT_FOUND 0x1102
#endif
static inline void esp_fill_random(void *b, size_t n) { arc4random_buf(b, n); }
