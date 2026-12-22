#pragma once
/* The parts of ESP-TLS that src/radio/fetch.c uses; test_fetch.c plays the server. */
#include "fake.h"
#include <sys/types.h>
typedef struct { int state; } esp_tls_t;
typedef struct { esp_err_t (*crt_bundle_attach)(void *); bool is_plain_tcp, non_block; int timeout_ms; } esp_tls_cfg_t;
#define ESP_TLS_ERR_SSL_WANT_READ  -0x6900
#define ESP_TLS_ERR_SSL_WANT_WRITE -0x6880
esp_tls_t *esp_tls_init(void);
int        esp_tls_conn_new_async(const char *host, int n, int port, const esp_tls_cfg_t *c, esp_tls_t *t);
ssize_t    esp_tls_conn_write(esp_tls_t *t, const void *p, size_t n);
ssize_t    esp_tls_conn_read(esp_tls_t *t, void *p, size_t n);
int        esp_tls_conn_destroy(esp_tls_t *t);
ssize_t    esp_tls_get_bytes_avail(esp_tls_t *t);
esp_err_t  esp_tls_get_conn_sockfd(esp_tls_t *t, int *fd);
