#pragma once
/* The parts of the flash that src/app/update.c uses; test_update.c has the flash. */
#include "fake.h"
typedef struct { uint32_t size; int no; } esp_partition_t;
esp_err_t esp_partition_read(const esp_partition_t *p, size_t at, void *out, size_t n);
