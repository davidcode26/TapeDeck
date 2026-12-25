#pragma once
/*
 * Files over 2 GB. The C library's fseek/ftell and ESP-IDF's file layer use 32-bit positions, so
 * on the device this goes to FatFs directly (64-bit with exFAT on). On a PC it uses POSIX calls.
 * One thread at a time per file.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct bigfile bf_t;

typedef enum { BF_READ, BF_UPDATE, BF_CREATE } bf_mode_t;    /* "rb", "r+b", "w+b" */

bf_t    *bf_open(const char *path, bf_mode_t mode);
size_t   bf_read(bf_t *f, void *buf, size_t n);          /* bytes read; short at the end or on an error */
size_t   bf_write(bf_t *f, const void *buf, size_t n);   /* n, or less on an error (card full or gone) */
int      bf_seek(bf_t *f, uint64_t pos);
uint64_t bf_tell(const bf_t *f);
uint64_t bf_size(bf_t *f);
int      bf_flush(bf_t *f);
int      bf_sync(bf_t *f);                               /* on the card, directory entry included */
int      bf_truncate(bf_t *f, uint64_t size);
int      bf_close(bf_t *f);                              /* 0 = everything was written */
uint64_t bf_max_size(const bf_t *f);                     /* largest file the card's format can hold */
