#include "rec/rec_files.h"
#include "lib/library.h"
#include <dirent.h>
#include <pthread.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

void rf_sanitize(char *dst, size_t cap, const char *src, const char *fallback)
{
    size_t limit = cap - 1 < RF_NAME_MAX ? cap - 1 : RF_NAME_MAX;
    size_t o = 0;
    const unsigned char *s = (const unsigned char *)(src ? src : "");

    while (*s == ' ' || *s == '.') s++;
    while (*s) {
        unsigned char c = *s;
        size_t clen = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
        for (size_t k = 1; k < clen; k++) if ((s[k] & 0xC0) != 0x80) { clen = 1; break; }  /* invalid UTF-8 */
        /* too long for what they say, half a UTF-16 pair, past the last character: the card refuses such a name */
        if ((clen == 2 && c < 0xC2) || (clen == 3 && ((c == 0xE0 && s[1] < 0xA0) || (c == 0xED && s[1] >= 0xA0))) ||
            (clen == 4 && ((c == 0xF0 && s[1] < 0x90) || c > 0xF4 || (c == 0xF4 && s[1] >= 0x90)))) clen = 1;
        if (o + clen > limit) break;
        if (clen == 1) {
            if (c < 0x20 || c == 0x7F || strchr("/\\:*?\"<>|", c)) c = (c < 0x20 || c == 0x7F) ? ' ' : '_';
            else if (c >= 0x80) c = '_';            /* stray continuation byte */
            dst[o++] = (char)c;
        } else {
            memcpy(dst + o, s, clen);
            o += clen;
        }
        s += clen;
    }
    while (o && (dst[o - 1] == ' ' || dst[o - 1] == '.')) o--;
    dst[o] = 0;
    if (!o) {
        snprintf(dst, cap, "%s", fallback ? fallback : "Untitled");
    }
}

int rf_mkdirs(const char *dir)
{
    /* Only the last one's answer counts: FatFs says "invalid name" for the card's root, not "exists", and if one on the way
     * can't be made, the last can't either. */
    char tmp[LIB_PATH_MAX];
    size_t n = strlen(dir);
    if (n >= sizeof tmp) return -1;
    memcpy(tmp, dir, n + 1);
    for (size_t i = 1; i <= n; i++) {
        if (tmp[i] == '/' || tmp[i] == 0) {
            char save = tmp[i];
            tmp[i] = 0;
            const bool ok = mkdir(tmp, 0775) == 0 || errno == EEXIST;
            if (!save) return ok ? 0 : -1;
            tmp[i] = save;
        }
    }
    return 0;
}

bool rf_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

int rf_unique_path(char *out, size_t cap, const char *dir, const char *stem, const char *ext)
{
    for (int i = 1; i < 1000; i++) {
        int n = (i == 1) ? snprintf(out, cap, "%s/%s.%s", dir, stem, ext)
                         : snprintf(out, cap, "%s/%s (%d).%s", dir, stem, i, ext);
        if (n < 0 || (size_t)n >= cap) return -1;
        if (!rf_exists(out)) return 0;
    }
    for (unsigned long t = (unsigned long)time(NULL), i = 0; i < 100; i++) {       /* all taken: a number that is hardly */
        int n = snprintf(out, cap, "%s/%s (%lu).%s", dir, stem, t + i, ext);
        if (n < 0 || (size_t)n >= cap) return -1;
        if (!rf_exists(out)) return 0;
    }
    return -1;
}

unsigned rf_free_number(const char *dir)
{
    uint8_t had[125] = { 1 };                                /* a bit for each up to 999; there is no 0 */
    DIR *d = opendir(dir);
    for (struct dirent *e; d && (e = readdir(d));) {
        unsigned no = 0;
        int k = 0;
        for (; k < 4 && e->d_name[k] >= '0' && e->d_name[k] <= '9'; k++) no = no * 10 + (unsigned)(e->d_name[k] - '0');
        if ((k == 2 || k == 3) && e->d_name[k] == ' ') had[no / 8] |= (uint8_t)(1u << no % 8);
    }
    if (d) closedir(d);
    for (unsigned no = 1; no < 1000; no++) if (!(had[no / 8] >> no % 8 & 1)) return no;
    return 0;
}

int rf_write_file(const char *path, const void *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int rc = fwrite(data, 1, len, f) == len ? 0 : -1;
    if (fclose(f) != 0) rc = -1;
    return rc;
}

static pthread_mutex_t s_playlists = PTHREAD_MUTEX_INITIALIZER;
void rf_playlists_lock(bool take) { if (take) pthread_mutex_lock(&s_playlists); else pthread_mutex_unlock(&s_playlists); }

int rf_playlists_repair(const char *dir)
{
    int saved = 0;
    char name[128], tmp[384], path[384];
    for (int i = 0; i < 1000; i++) {                   /* one at a time: a folder isn't changed while it is being read */
        DIR *d = opendir(dir);
        struct dirent *e;
        name[0] = 0;
        while (d && !name[0] && (e = readdir(d))) {
            const size_t l = strlen(e->d_name);
            if (l > 9 && l < sizeof name && !strcasecmp(e->d_name + l - 9, ".m3u8.tmp")) strcpy(name, e->d_name);
        }
        if (d) closedir(d);
        if (!name[0]) break;
        snprintf(tmp, sizeof tmp, "%s/%s", dir, name);
        snprintf(path, sizeof path, "%.*s", (int)(strlen(tmp) - 4), tmp);
        /* the old one is only removed once the new one is complete and on the card */
        if (rf_exists(path)) { if (remove(tmp) != 0) break; }
        else if (rename(tmp, path) == 0) saved++;
        else break;
    }
    return saved;
}

/* a line break in a title would start an entry of its own */
static void one_line(FILE *f, const char *s)
{
    for (; s && *s; s++) fputc((unsigned char)*s < 0x20 ? ' ' : *s, f);
}

static int m3u_append(const char *playlist, const char *entry, uint32_t secs, const char *artist, const char *title)
{
    bool fresh = !rf_exists(playlist);
    FILE *f = fopen(playlist, "a");
    if (!f) return -1;
    if (fresh) fputs("#EXTM3U\n", f);
    fprintf(f, "#EXTINF:%u,", (unsigned)secs);
    one_line(f, artist);
    fputs(" - ", f);
    one_line(f, title);
    fprintf(f, "\n%s\n", entry);
    return fclose(f) == 0 ? 0 : -1;
}

int rf_m3u_append(const char *playlist, const char *entry, uint32_t secs, const char *artist, const char *title)
{
    rf_playlists_lock(true);
    int rc = m3u_append(playlist, entry, secs, artist, title);
    rf_playlists_lock(false);
    return rc;
}

int rf_tape_append(const char *dir, unsigned no, const char *entry, uint32_t secs, const char *artist, const char *title)
{
    char path[384], want[24];
    const size_t n = (size_t)snprintf(want, sizeof want, "Tape %02u", no);
    rf_playlists_lock(true);                           /* nobody renames it between the look and the writing */
    snprintf(path, sizeof path, "%s/%s.m3u8", dir, want);
    if (!rf_exists(path)) {
        DIR *d = opendir(dir);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            const size_t l = strlen(e->d_name);
            if (l <= n + 5 || strncmp(e->d_name, want, n) || e->d_name[n] != ' ' || strcasecmp(e->d_name + l - 5, ".m3u8")) continue;
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
            break;
        }
        if (d) closedir(d);
    }
    int rc = m3u_append(path, entry, secs, artist, title);
    rf_playlists_lock(false);
    return rc;
}

uint64_t rf_fnv1a64(uint64_t h, const void *data, size_t len)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < len; i++) { h ^= p[i]; h *= 0x100000001b3ULL; }
    return h;
}
