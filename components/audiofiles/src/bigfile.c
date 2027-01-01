#include "audiofiles/bigfile.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define READ_BUF   4096
#define WRITE_BUF  16384

/* ---- the file itself ------------------------------------------------------------------ */
/* On ESP-IDF, files go straight to FatFs, which can seek beyond 2 GB. BIGFILE_PLAIN: not there either, as in an app whose files
 * aren't FatFs'. BIGFILE_FATFS: FatFs elsewhere, as in the exFAT test. BIGFILE_ROOT: where the card is mounted, "/sdcard" if not given. */
#if (defined ESP_PLATFORM && !defined BIGFILE_PLAIN) || defined BIGFILE_FATFS
#include "ff.h"
#if defined BIGFILE_ROOT
#define ROOT BIGFILE_ROOT
#elif defined ESP_PLATFORM
#define ROOT "/sdcard"
#else
#define ROOT ""
#endif
#define MAP_MAX 16384                                      /* entries: 8000 fragments */

typedef struct { FIL *fil; DWORD *map; } raw_t;

/* With a map of its fragments, a FAT32 file can be sought without following its cluster chain
 * from the start each time. Without one (no memory, very fragmented) seeks are only slower. */
static void raw_map(raw_t *r)
{
    DWORD need = 64;
    for (int i = 0; i < 2; i++) {
        DWORD *m = realloc(r->map, need * sizeof *m);
        if (!m) break;
        r->map = m;
        m[0] = need;
        r->fil->cltbl = m;
        FRESULT res = f_lseek(r->fil, CREATE_LINKMAP);
        if (res == FR_OK) return;
        need = m[0];
        if (res != FR_NOT_ENOUGH_CORE || need > MAP_MAX) break;
    }
    r->fil->cltbl = NULL;
}

static bool raw_open(raw_t *r, const char *path, bf_mode_t mode)
{
    char p[260];
    if (snprintf(p, sizeof p, "0:%s", path + strlen(ROOT)) >= (int)sizeof p) return false;
    r->map = NULL;
    r->fil = ff_memalloc(sizeof *r->fil);
    if (!r->fil) return false;
    memset(r->fil, 0, sizeof *r->fil);
    BYTE how = mode == BF_READ ? FA_READ : FA_READ | FA_WRITE | (mode == BF_CREATE ? FA_CREATE_ALWAYS : FA_OPEN_EXISTING);
    if (f_open(r->fil, p, how) != FR_OK) { ff_memfree(r->fil); return false; }
    if (mode == BF_READ) raw_map(r);
    return true;
}
static bool raw_at(raw_t *r, uint64_t at) { return f_tell(r->fil) == at || f_lseek(r->fil, at) == FR_OK; }
static size_t raw_read(raw_t *r, uint64_t at, void *b, size_t n)
{
    UINT got = 0;
    if (at >= f_size(r->fil) || !raw_at(r, at) || f_read(r->fil, b, n, &got) != FR_OK) return 0;
    return got;
}
static bool raw_write(raw_t *r, uint64_t at, const void *b, size_t n)
{
    UINT put = 0;
    return raw_at(r, at) && f_tell(r->fil) == at && f_write(r->fil, b, n, &put) == FR_OK && put == n;
}
static uint64_t raw_size(raw_t *r) { return f_size(r->fil); }
static bool raw_sync(raw_t *r) { return f_sync(r->fil) == FR_OK; }
static bool raw_truncate(raw_t *r, uint64_t n) { return raw_at(r, n) && f_truncate(r->fil) == FR_OK; }
static bool raw_close(raw_t *r) { bool ok = f_close(r->fil) == FR_OK; ff_memfree(r->fil); free(r->map); return ok; }
static uint64_t raw_max(const raw_t *r) { return r->fil->obj.fs->fs_type == FS_EXFAT ? INT64_MAX : UINT32_MAX; }

#else
#include <fcntl.h>
#include <unistd.h>

typedef struct { int fd; } raw_t;
static bool raw_open(raw_t *r, const char *path, bf_mode_t mode)
{
    r->fd = open(path, mode == BF_READ ? O_RDONLY : mode == BF_UPDATE ? O_RDWR : O_RDWR | O_CREAT | O_TRUNC, 0644);
    return r->fd >= 0;
}
static size_t raw_read(raw_t *r, uint64_t at, void *b, size_t n)
{
    ssize_t got = pread(r->fd, b, n, (off_t)at);
    return got > 0 ? (size_t)got : 0;
}
static bool raw_write(raw_t *r, uint64_t at, const void *b, size_t n) { return pwrite(r->fd, b, n, (off_t)at) == (ssize_t)n; }
static uint64_t raw_size(raw_t *r) { return (uint64_t)lseek(r->fd, 0, SEEK_END); }
static bool raw_sync(raw_t *r) { return fsync(r->fd) == 0; }
static bool raw_truncate(raw_t *r, uint64_t n) { return ftruncate(r->fd, (off_t)n) == 0; }
static bool raw_close(raw_t *r) { return close(r->fd) == 0; }
#ifndef BIGFILE_MAX                                         /* the recorder test makes "FAT32" tiny */
#define BIGFILE_MAX INT64_MAX
#endif
static uint64_t raw_max(const raw_t *r) { (void)r; return BIGFILE_MAX; }
#endif

/* ---- one buffer, holding either bytes read ahead or bytes still to write --------------- */
struct bigfile {
    raw_t    raw;
    bf_source_t src;         /* read NULL: it is raw */
    void    *ctx;
    uint64_t pos;            /* where the next read or write goes */
    uint64_t base;           /* where buf belongs in the file */
    size_t   n, cap;
    bool     dirty, failed;
    uint8_t  buf[];
};

bf_t *bf_open(const char *path, bf_mode_t mode)
{
    size_t cap = mode == BF_READ ? READ_BUF : WRITE_BUF;
    bf_t *f = malloc(sizeof *f + cap);
    if (!f) return NULL;
    memset(f, 0, sizeof *f);
    f->cap = cap;
    if (!raw_open(&f->raw, path, mode)) { free(f); return NULL; }
    return f;
}

bf_t *bf_from(const bf_source_t *s, void *ctx)
{
    bf_t *f = malloc(sizeof *f + READ_BUF);
    if (!f) return NULL;
    memset(f, 0, sizeof *f);
    f->cap = READ_BUF;
    f->src = *s;
    f->ctx = ctx;
    f->failed = true;                                       /* so nothing is ever written to it */
    return f;
}
bool bf_far(const bf_t *f) { return f->src.read && !f->src.near; }

static size_t get(bf_t *f, uint64_t at, void *b, size_t n) { return f->src.read ? f->src.read(f->ctx, at, b, n) : raw_read(&f->raw, at, b, n); }

int bf_flush(bf_t *f)
{
    if (f->dirty) {
        if (!raw_write(&f->raw, f->base, f->buf, f->n)) f->failed = true;
        f->dirty = false;
        f->n = 0;
    }
    return f->failed ? -1 : 0;
}

size_t bf_read(bf_t *f, void *out, size_t n)
{
    if (f->dirty && bf_flush(f)) return 0;
    size_t done = 0;
    while (done < n) {
        if (f->pos >= f->base && f->pos < f->base + f->n) {
            size_t at = (size_t)(f->pos - f->base), k = f->n - at;
            if (k > n - done) k = n - done;
            memcpy((uint8_t *)out + done, f->buf + at, k);
            done += k;
            f->pos += k;
        } else if (n - done >= f->cap) {
            /* a picture of a megabyte in one go would keep the card from everybody else, a song that plays for one */
            const size_t most = f->cap > 16384 ? f->cap : 16384;
            size_t k = get(f, f->pos, (uint8_t *)out + done, n - done < most ? n - done : most);
            if (!k) break;
            done += k;
            f->pos += k;
        } else {
            f->base = f->pos;
            f->n = get(f, f->pos, f->buf, f->cap);
            if (!f->n) break;
        }
    }
    return done;
}

size_t bf_write(bf_t *f, const void *in, size_t n)
{
    if (f->failed) return 0;
    if (!f->dirty || f->pos != f->base + f->n) {
        if (bf_flush(f)) return 0;
        f->n = 0;
        f->base = f->pos;
    }
    for (size_t done = 0; done < n;) {
        if (!f->n && n - done >= f->cap) {                  /* nothing waiting: no need to copy */
            if (!raw_write(&f->raw, f->pos, (const uint8_t *)in + done, n - done)) { f->failed = true; return 0; }
            f->pos += n - done;
            f->base = f->pos;
            f->dirty = false;
            break;
        }
        size_t k = f->cap - f->n;
        if (k > n - done) k = n - done;
        memcpy(f->buf + f->n, (const uint8_t *)in + done, k);
        f->dirty = true;
        f->n += k;
        f->pos += k;
        done += k;
        if (f->n == f->cap) {
            if (bf_flush(f)) return 0;
            f->base = f->pos;
        }
    }
    return n;
}

int bf_seek(bf_t *f, uint64_t pos) { f->pos = pos; return 0; }
uint64_t bf_tell(const bf_t *f) { return f->pos; }
uint64_t bf_size(bf_t *f) { if (f->src.read) return f->src.size(f->ctx); bf_flush(f); return raw_size(&f->raw); }
uint64_t bf_max_size(const bf_t *f) { return f->src.read ? 0 : raw_max(&f->raw); }
int bf_sync(bf_t *f)
{
    if (bf_flush(f) == 0 && !raw_sync(&f->raw)) f->failed = true;
    return f->failed ? -1 : 0;
}
int bf_truncate(bf_t *f, uint64_t size)
{
    if (bf_flush(f)) return -1;
    f->n = 0;
    return raw_truncate(&f->raw, size) ? 0 : -1;
}
int bf_close(bf_t *f)
{
    if (f->src.read) { if (f->src.close) f->src.close(f->ctx); free(f); return 0; }
    bf_flush(f);
    bool ok = raw_close(&f->raw) && !f->failed;
    free(f);
    return ok ? 0 : -1;
}
