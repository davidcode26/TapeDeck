#pragma once
#include "fake.h"
#ifndef NVS_READONLY
#define NVS_READONLY 0
#endif
/* a test that needs these brings them along */
int nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n);
int nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n);
int nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n);
int nvs_set_str(nvs_handle_t h, const char *k, const char *v);
int nvs_get_i32(nvs_handle_t h, const char *k, int32_t *v);
int nvs_set_i32(nvs_handle_t h, const char *k, int32_t v);
int nvs_erase_key(nvs_handle_t h, const char *k);
