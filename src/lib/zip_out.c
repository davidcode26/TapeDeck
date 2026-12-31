/* See zip_out.h. The format: PKWARE's APPNOTE.TXT 6.3 */
#include "lib/zip_out.h"
#include "audiofiles/bigfile.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#if defined(ESP_PLATFORM) && !defined(__APPLE__)
#include "esp_rom_crc.h"
#endif

#define PATH_MOST 512
#define HEAD  30                                /* before a file, and its name */
#define AFTER 16                                /* after it: the checksum, which isn't known before */
#define ENTRY 46                                /* about it at the end, and its name */
#define FAR   12                                /* and where it is, if that is beyond 4 GB */
#define MOST  0xFFFFFFFFu

struct zip_out {
    char    *path;                              /* one after the other, each with its 0 */
    uint8_t *dir;                               /* the end's entries, as they are sent. The checksums come last */
    size_t   paths, path_cap, dir_n, dir_cap, from;      /* from: so much of each path isn't in the zip */
    uint32_t n;
    uint64_t dir_at;
};

static void p16(uint8_t *b, uint32_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); }
static void p32(uint8_t *b, uint32_t v) { p16(b, v); p16(b + 2, v >> 16); }
static void p64(uint8_t *b, uint64_t v) { p32(b, (uint32_t)v); p32(b + 4, (uint32_t)(v >> 32)); }
static uint32_t g32(const uint8_t *b) { return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }

static uint32_t crc_of(uint32_t c, const uint8_t *b, size_t n)
{
#if defined(ESP_PLATFORM) && !defined(__APPLE__)
    return esp_rom_crc32_le(c, b, (uint32_t)n);
#else
    static const uint32_t k[16] = { 0, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C };
    for (c = ~c; n--; ) { c ^= *b++; c = c >> 4 ^ k[c & 15]; c = c >> 4 ^ k[c & 15]; }
    return ~c;
#endif
}
static bool room(void **p, size_t *cap, size_t need)
{
    if (need <= *cap) return true;
    size_t to = *cap ? *cap : 4096;
    while (to < need) to *= 2;
    void *q = realloc(*p, to);
    if (!q) return false;
    *p = q;
    *cap = to;
    return true;
}
static uint32_t when(const char *path)          /* as MS-DOS writes it: the date in the upper half */
{
    struct stat st;
    struct tm t;
    if (stat(path, &st) || !localtime_r(&st.st_mtime, &t) || t.tm_year < 80 || t.tm_year > 207) return 1u << 21 | 1u << 16;
    return (uint32_t)(t.tm_year - 80) << 25 | (uint32_t)(t.tm_mon + 1) << 21 | (uint32_t)t.tm_mday << 16 | (uint32_t)t.tm_hour << 11 | (uint32_t)t.tm_min << 5 | (uint32_t)t.tm_sec / 2;
}
static size_t end_size(const zip_out_t *z) { return 22 + (z->dir_at + z->dir_n >= MOST || z->n >= 0xFFFF ? 56 + 20 : 0); }

zip_out_t *zip_plan(uint32_t n, bool (*path)(void *ctx, uint32_t i, char *out, size_t cap), void *ctx)
{
    zip_out_t *z = calloc(1, sizeof *z);
    char one[PATH_MOST];
    if (!z) return NULL;
    for (uint32_t i = 0; i < n; i++) {
        bf_t *f;
        *one = 0;
        if (!path(ctx, i, one, sizeof one) || !*one || !(f = bf_open(one, BF_READ))) continue;
        const uint64_t size = bf_size(f);
        bf_close(f);
        if (size >= MOST) continue;
        const size_t len = strlen(one) + 1;
        if (!room((void **)&z->path, &z->path_cap, z->paths + len) || !room((void **)&z->dir, &z->dir_cap, z->dir_n + 8)) goto no;
        memcpy(z->path + z->paths, one, len);
        p32(z->dir + z->dir_n, (uint32_t)size);              /* kept here until the entries are made */
        p32(z->dir + z->dir_n + 4, when(one));
        z->paths += len;
        z->dir_n += 8;
        const char *end = strrchr(one, '/');
        size_t same = end ? (size_t)(end + 1 - one) : 0;
        if (z->n++) {
            size_t k = 0;
            while (k < same && k < z->from && one[k] == z->path[k]) k++;
            while (k && one[k - 1] != '/') k--;
            same = k;
        }
        z->from = same;
    }
    if (!z->n) goto no;
    uint8_t *what = z->dir;
    z->dir = NULL;
    z->dir_n = z->dir_cap = 0;
    const char *p = z->path;
    for (uint32_t i = 0; i < z->n; i++, p += strlen(p) + 1) {
        const uint32_t size = g32(what + i * 8), at = z->dir_at < MOST ? (uint32_t)z->dir_at : MOST;
        const size_t len = strlen(p) - z->from, extra = at == MOST ? FAR : 0;
        if (!room((void **)&z->dir, &z->dir_cap, z->dir_n + ENTRY + len + extra)) { free(what); goto no; }
        uint8_t *e = z->dir + z->dir_n;
        memset(e, 0, ENTRY);
        p32(e, 0x02014b50);
        p16(e + 4, 45); p16(e + 6, extra ? 45 : 20);
        p16(e + 8, 1 << 3 | 1 << 11);                        /* the checksum comes after the file; names are UTF-8 */
        p32(e + 12, g32(what + i * 8 + 4));
        p32(e + 20, size); p32(e + 24, size);
        p16(e + 28, (uint32_t)len); p16(e + 30, (uint32_t)extra);
        p32(e + 42, at);
        memcpy(e + ENTRY, p + z->from, len);
        if (extra) { p16(e + ENTRY + len, 1); p16(e + ENTRY + len + 2, 8); p64(e + ENTRY + len + 4, z->dir_at); }
        z->dir_n += ENTRY + len + extra;
        z->dir_at += HEAD + len + size + AFTER;
    }
    free(what);
    return z;
no:
    zip_free(z);
    return NULL;
}
uint32_t zip_files(const zip_out_t *z) { return z->n; }
uint64_t zip_size(const zip_out_t *z) { return z->dir_at + z->dir_n + end_size(z); }
void zip_free(zip_out_t *z) { if (z) { free(z->path); free(z->dir); free(z); } }

bool zip_send(zip_out_t *z, void *buf, size_t cap, bool (*put)(void *ctx, const void *data, size_t n), void *ctx)
{
    uint8_t b[56 + 20 + 22];
    const char *p = z->path;
    uint8_t *e = z->dir;
    for (uint32_t i = 0; i < z->n; i++, p += strlen(p) + 1) {
        const size_t len = strlen(p) - z->from;
        const uint32_t size = g32(e + 20);
        uint32_t crc = 0;
        memset(b, 0, HEAD);
        p32(b, 0x04034b50);
        memcpy(b + 4, e + 6, 8);                             /* version, flags, method, time */
        p16(b + 10, e[12] | (uint32_t)e[13] << 8); p16(b + 12, e[14] | (uint32_t)e[15] << 8);
        p32(b + 18, size); p32(b + 22, size);
        p16(b + 26, (uint32_t)len);
        if (!put(ctx, b, HEAD) || !put(ctx, p + z->from, len)) return false;
        bf_t *f = bf_open(p, BF_READ);
        if (!f) return false;
        bool ok = bf_size(f) == size;
        for (uint32_t at = 0; ok && at < size; ) {
            const size_t k = size - at < cap ? size - at : cap;
            ok = bf_read(f, buf, k) == k;
            if (ok) { crc = crc_of(crc, buf, k); ok = put(ctx, buf, k); }
            at += (uint32_t)k;
        }
        bf_close(f);
        if (!ok) return false;
        p32(e + 16, crc);
        p32(b, 0x08074b50); p32(b + 4, crc); p32(b + 8, size); p32(b + 12, size);
        if (!put(ctx, b, AFTER)) return false;
        e += ENTRY + len + (e[30] | (size_t)e[31] << 8);
    }
    for (size_t at = 0; at < z->dir_n; at += cap) if (!put(ctx, z->dir + at, z->dir_n - at < cap ? z->dir_n - at : cap)) return false;
    memset(b, 0, sizeof b);
    uint8_t *o = b;
    if (end_size(z) > 22) {
        p32(o, 0x06064b50); p64(o + 4, 44); p16(o + 12, 45); p16(o + 14, 45);
        p64(o + 24, z->n); p64(o + 32, z->n); p64(o + 40, z->dir_n); p64(o + 48, z->dir_at);
        p32(o + 56, 0x07064b50); p64(o + 64, z->dir_at + z->dir_n); p32(o + 72, 1);
        o += 76;
    }
    p32(o, 0x06054b50);
    p16(o + 8, z->n < 0xFFFF ? z->n : 0xFFFF); p16(o + 10, z->n < 0xFFFF ? z->n : 0xFFFF);
    p32(o + 12, (uint32_t)z->dir_n);
    p32(o + 16, z->dir_at < MOST ? (uint32_t)z->dir_at : MOST);
    return put(ctx, b, end_size(z));
}
