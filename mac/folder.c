/* A folder of the Mac in the place of the card, laid out as in the iPhone app:
 *
 *   0:/TapeDeck/Library/...   the folder: any music in it is in the library, and what the deck records goes there
 *   0:/TapeDeck/Tapes/...     its folder Tapes, which isn't shown as part of the library
 *   all else                  the app's private folder: the index, covers, history, half-made recordings
 *
 * FatFs's structures are used for ordinary files, so that the deck's code needn't know. Dates are kept as FatFs has them, to two
 * seconds: that way a card that was copied here looks unchanged to the library, and nothing has to be read again. */
#include "folder.h"
#include <CoreFoundation/CoreFoundation.h>
#include <copyfile.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LIB   "0:/TapeDeck/Library"
#define TAPES "0:/TapeDeck/Tapes"
#define LONG  1400
static char s_dir[1024], s_own[256];
static bool s_on;
static FATFS s_none = { .fs_type = FS_EXFAT };          /* files of any size */

static bool in(const char *p, const char *dir, const char **rest)
{
    const size_t n = strlen(dir);
    if (strncasecmp(p, dir, n) || (p[n] && p[n] != '/')) return false;
    *rest = p + n;
    return true;
}
static const char *where(char o[LONG], const char *p, const char *dir, const char *own)
{
    const char *r;
    if (in(p, LIB, &r)) snprintf(o, LONG, "%s%s", dir, r);
    else if (in(p, TAPES, &r)) snprintf(o, LONG, "%s/Tapes%s", dir, r);
    else snprintf(o, LONG, "%s%s", own, p + 2);
    return o;
}
static const char *at(char o[LONG], const char *p) { return where(o, p, s_dir, s_own); }
static FRESULT is(bool ok)
{
    if (ok) return FR_OK;
    switch (errno) {
    case ENOENT: return FR_NO_FILE;
    case ENOTDIR: return FR_NO_PATH;
    case EEXIST: return FR_EXIST;
    case EACCES: case EPERM: case ENOTEMPTY: case EISDIR: return FR_DENIED;
    case EROFS: return FR_WRITE_PROTECTED;
    case EINVAL: case ENAMETOOLONG: case EILSEQ: return FR_INVALID_NAME;
    case EMFILE: case ENFILE: return FR_TOO_MANY_OPEN_FILES;
    default: return FR_DISK_ERR;
    }
}

/* ---- files ---- */
#define FD(f) ((int)(f)->obj.sclust)
FRESULT dk_open(FIL *f, const TCHAR *path, BYTE how)
{
    if (!s_on) return f_open(f, path, how);
    char p[LONG];
    const bool put = how & FA_WRITE;
    const int fd = open(at(p, path), (put ? O_RDWR : O_RDONLY) | O_CLOEXEC | (how & (FA_CREATE_NEW | FA_CREATE_ALWAYS | FA_OPEN_ALWAYS) ? O_CREAT : 0)
                        | (how & FA_CREATE_NEW ? O_EXCL : 0) | (how & FA_CREATE_ALWAYS ? O_TRUNC : 0), 0644);
    if (fd < 0) return is(false);
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) { close(fd); return FR_NO_FILE; }
    memset(f, 0, sizeof *f);
    f->obj.fs = &s_none;
    f->obj.sclust = (DWORD)fd;
    f->obj.objsize = (FSIZE_t)st.st_size;
    f->flag = how;
    return FR_OK;
}
FRESULT dk_close(FIL *f) { if (!s_on) return f_close(f); const int fd = FD(f); f->obj.fs = NULL; return is(!close(fd)); }
FRESULT dk_read(FIL *f, void *b, UINT n, UINT *got)
{
    if (!s_on) return f_read(f, b, n, got);
    *got = 0;
    while (*got < n) {
        const ssize_t k = pread(FD(f), (char *)b + *got, n - *got, (off_t)f->fptr);
        if (k < 0) { if (errno == EINTR) continue; return is(false); }
        if (!k) break;
        *got += (UINT)k;
        f->fptr += (FSIZE_t)k;
    }
    return FR_OK;
}
FRESULT dk_write(FIL *f, const void *b, UINT n, UINT *put)
{
    if (!s_on) return f_write(f, b, n, put);
    *put = 0;
    if (!(f->flag & FA_WRITE)) return FR_DENIED;
    while (*put < n) {
        const ssize_t k = pwrite(FD(f), (const char *)b + *put, n - *put, (off_t)f->fptr);
        if (k < 0) {
            if (errno == EINTR) continue;
            if (errno == ENOSPC || errno == EDQUOT) break;                      /* as FatFs says it: fewer were written */
            return is(false);
        }
        *put += (UINT)k;
        f->fptr += (FSIZE_t)k;
        if (f->fptr > f->obj.objsize) f->obj.objsize = f->fptr;
    }
    return FR_OK;
}
FRESULT dk_lseek(FIL *f, FSIZE_t to)
{
    if (!s_on) return f_lseek(f, to);
    if (f->cltbl && to == CREATE_LINKMAP) return FR_OK;                         /* the Mac finds its way */
    if (to > f->obj.objsize) {
        if (!(f->flag & FA_WRITE)) to = f->obj.objsize;
        else if (ftruncate(FD(f), (off_t)to)) return is(false);
        else f->obj.objsize = to;
    }
    f->fptr = to;
    return FR_OK;
}
FRESULT dk_truncate(FIL *f)
{
    if (!s_on) return f_truncate(f);
    if (!(f->flag & FA_WRITE)) return FR_DENIED;
    if (ftruncate(FD(f), (off_t)f->fptr)) return is(false);
    f->obj.objsize = f->fptr;
    return FR_OK;
}
FRESULT dk_sync(FIL *f) { return s_on ? is(!fsync(FD(f))) : f_sync(f); }

/* ---- folders and names ---- */
static void about(FILINFO *i, const struct stat *st)
{
    struct tm m;
    gmtime_r(&st->st_mtimespec.tv_sec, &m);
    if (m.tm_year < 80) { m = (struct tm){ .tm_year = 80, .tm_mday = 1 }; }
    i->fsize = S_ISDIR(st->st_mode) ? 0 : (FSIZE_t)st->st_size;
    i->fdate = (WORD)((m.tm_year - 80) << 9 | (m.tm_mon + 1) << 5 | m.tm_mday);
    i->ftime = (WORD)(m.tm_hour << 11 | m.tm_min << 5 | m.tm_sec / 2);
    i->fattrib = S_ISDIR(st->st_mode) ? AM_DIR : AM_ARC;
}
/* The Finder may write an é as two characters, which the screens can't show; macOS finds the file by either */
static void one_way(char *o, size_t cap, const char *name)
{
    CFMutableStringRef s = CFStringCreateMutable(NULL, 0);
    CFStringAppendCString(s, name, kCFStringEncodingUTF8);
    CFStringNormalize(s, kCFStringNormalizationFormC);
    if (!CFStringGetLength(s) || !CFStringGetCString(s, o, (CFIndex)cap, kCFStringEncodingUTF8)) snprintf(o, cap, "%s", name);
    CFRelease(s);
}
FRESULT dk_opendir(FF_DIR *d, const TCHAR *path)
{
    if (!s_on) return f_opendir(d, path);
    char p[LONG];
    const char *rest;
    memset(d, 0, sizeof *d);
    d->dir = (BYTE *)opendir(at(p, path));
    if (!d->dir) return errno == ENOENT ? FR_NO_PATH : is(false);
    d->dptr = in(path, LIB, &rest) && (!*rest || !strcmp(rest, "/"));
    return FR_OK;
}
FRESULT dk_closedir(FF_DIR *d) { if (!s_on) return f_closedir(d); DIR *m = (DIR *)(void *)d->dir; d->dir = NULL; return is(!closedir(m)); }
FRESULT dk_readdir(FF_DIR *d, FILINFO *i)
{
    if (!s_on) return f_readdir(d, i);
    DIR *m = (DIR *)(void *)d->dir;
    if (!i) { rewinddir(m); return FR_OK; }
    for (;;) {
        errno = 0;
        const struct dirent *e = readdir(m);
        if (!e) { i->fname[0] = 0; return is(!errno); }
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || (d->dptr && !strcasecmp(e->d_name, "Tapes"))) continue;
        if (fstatat(dirfd(m), e->d_name, &st, 0) || !(S_ISDIR(st.st_mode) || S_ISREG(st.st_mode))) continue;
        if (e->d_type == DT_LNK && S_ISDIR(st.st_mode)) continue;               /* it might lead back to where it is */
        about(i, &st);
        one_way(i->fname, sizeof i->fname, e->d_name);
        return FR_OK;
    }
}
FRESULT dk_mkdir(const TCHAR *path) { char p[LONG]; return s_on ? is(!mkdir(at(p, path), 0755)) : f_mkdir(path); }
FRESULT dk_unlink(const TCHAR *path) { char p[LONG]; return s_on ? is(!remove(at(p, path))) : f_unlink(path); }
FRESULT dk_stat(const TCHAR *path, FILINFO *i)
{
    if (!s_on) return f_stat(path, i);
    char p[LONG];
    struct stat st;
    if (stat(at(p, path), &st)) return is(false);
    if (!i) return FR_OK;
    about(i, &st);
    const char *slash = strrchr(p, '/');
    one_way(i->fname, sizeof i->fname, slash ? slash + 1 : p);
    return FR_OK;
}
static bool put_at(const char *from, const char *to)    /* never over one that is there */
{
    if (!renamex_np(from, to, RENAME_EXCL)) return true;
    if (errno != ENOTSUP && errno != EINVAL) return false;                      /* a drive that doesn't know of it */
    struct stat a, b;
    if (!lstat(to, &b) && (lstat(from, &a) || a.st_ino != b.st_ino)) { errno = EEXIST; return false; }
    return !rename(from, to);
}
FRESULT dk_rename(const TCHAR *from, const TCHAR *to)
{
    if (!s_on) return f_rename(from, to);
    char p[LONG], q[LONG], part[LONG + 8];
    at(p, from);
    at(q, to);
    if (put_at(p, q)) return FR_OK;
    struct stat st;
    if (errno != EXDEV || stat(p, &st) || !S_ISREG(st.st_mode)) return is(false);
    if (!lstat(q, &st)) return FR_EXIST;                /* the folder is on another drive than the private one: a copy, whole before it has its name */
    snprintf(part, sizeof part, "%.*s/.%s.part", (int)(strrchr(q, '/') - q), q, strrchr(q, '/') + 1);
    bool ok = !copyfile(p, part, NULL, COPYFILE_DATA | COPYFILE_STAT);
    const int fd = ok ? open(part, O_RDONLY | O_CLOEXEC) : -1;
    ok = fd >= 0 && !fsync(fd);
    if (fd >= 0) close(fd);
    ok = ok && put_at(part, q);
    const int e = errno;
    unlink(ok ? p : part);
    errno = e;
    return is(ok);
}

/* ---- in use ---- */
static bool folders(const char *dir, const char *own)
{
    char p[LONG];
    if (mkdir(own, 0700) && errno != EEXIST) return false;
    snprintf(p, sizeof p, "%s/TapeDeck", own);
    if (mkdir(p, 0700) && errno != EEXIST) return false;
    snprintf(p, sizeof p, "%s/Tapes", dir);
    return !mkdir(p, 0755) || errno == EEXIST;
}
bool folder_use(const char *dir, const char *own)
{
    DIR *d = opendir(dir);
    if (!d) return false;
    closedir(d);
    if (access(dir, W_OK) || !folders(dir, own)) return false;
    snprintf(s_dir, sizeof s_dir, "%s", dir);
    snprintf(s_own, sizeof s_own, "%s", own);
    return s_on = true;
}
bool folder_space(uint64_t *total, uint64_t *free_bytes)
{
    struct statfs s;
    if (statfs(s_dir, &s)) return false;
    *total = (uint64_t)s.f_blocks * s.f_bsize;
    *free_bytes = (uint64_t)s.f_bavail * s.f_bsize;
    return true;
}

/* ---- a card's songs and all into it ---- */
typedef struct { const char *dir, *own; uint64_t done, all; int *kept; void (*part)(double); BYTE *b; } fill_t;
#define PIECE (1 << 20)
static bool fill_file(fill_t *t, const char *from, const FILINFO *i)
{
    char to[LONG], part[LONG + 8];
    struct stat st;
    where(to, from, t->dir, t->own);
    if (!lstat(to, &st)) {
        if (!S_ISREG(st.st_mode) || (uint64_t)st.st_size != i->fsize) (*t->kept)++;
        t->done += i->fsize;
        return true;
    }
    snprintf(part, sizeof part, "%.*s/.%s.part", (int)(strrchr(to, '/') - to), to, strrchr(to, '/') + 1);
    FIL *f = calloc(1, sizeof *f);
    bool ok = f && f_open(f, from, FA_READ) == FR_OK;
    const int fd = ok ? open(part, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644) : -1;
    for (UINT n = PIECE; fd >= 0 && ok && n == PIECE;) {
        ok = f_read(f, t->b, PIECE, &n) == FR_OK && write(fd, t->b, n) == (ssize_t)n;
        t->done += n;
        t->part(t->all ? (double)t->done / (double)t->all : 0);
    }
    if (ok) f_close(f);
    free(f);
    struct tm m = { .tm_mday = i->fdate & 31, .tm_mon = (i->fdate >> 5 & 15) - 1, .tm_year = (i->fdate >> 9) + 80, .tm_hour = i->ftime >> 11, .tm_min = i->ftime >> 5 & 63, .tm_sec = (i->ftime & 31) * 2 };
    const struct timespec when = { .tv_sec = timegm(&m) };
    ok = ok && fd >= 0 && !fstat(fd, &st) && (uint64_t)st.st_size == i->fsize && !futimens(fd, (struct timespec[2]){ when, when });
    if (fd >= 0 && close(fd)) ok = false;
    ok = ok && put_at(part, to);
    if (!ok) { fprintf(stderr, "folder: %s: %s\n", from, strerror(errno)); if (fd >= 0) unlink(part); }
    return ok;
}
static bool fill_dir(fill_t *t, char *path, int deep)   /* path: room for LONG */
{
    FF_DIR *d = calloc(1, sizeof *d);
    FILINFO *i = calloc(1, sizeof *i);
    const size_t n = strlen(path);
    bool ok = d && i && deep < 40 && f_opendir(d, path) == FR_OK;
    const bool open = ok;
    while (ok && (ok = f_readdir(d, i) == FR_OK) && i->fname[0]) {
        if (n + strlen(i->fname) + 2 > LONG) { ok = false; break; }
        snprintf(path + n, LONG - n, "/%s", i->fname);
        if (i->fattrib & AM_DIR) {
            char to[LONG];
            ok = (!mkdir(where(to, path, t->dir, t->own), 0755) || errno == EEXIST) && fill_dir(t, path, deep + 1);
        } else ok = fill_file(t, path, i);
        path[n] = 0;
    }
    if (open) f_closedir(d);
    free(d);
    free(i);
    return ok;
}
bool folder_fill(const char *dir, const char *own, uint64_t bytes, int *kept, void (*part)(double))
{
    fill_t t = { .dir = dir, .own = own, .all = bytes, .kept = kept, .part = part, .b = malloc(PIECE) };
    char path[LONG] = "0:/TapeDeck";
    *kept = 0;
    const bool ok = t.b && folders(dir, own) && fill_dir(&t, path, 0);
    free(t.b);
    return ok;
}
