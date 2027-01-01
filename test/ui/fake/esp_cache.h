#pragma once
#include "esp_err.h"
#include <stddef.h>
#define ESP_CACHE_MSYNC_FLAG_DIR_C2M   4
#define ESP_CACHE_MSYNC_FLAG_UNALIGNED 2
static inline esp_err_t esp_cache_msync(void *p, size_t n, int how) { (void)p; (void)n; (void)how; return ESP_OK; }
