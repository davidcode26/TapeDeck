/* Several tasks on one card at the same time, on the patched ESP-IDF FatFs and a card image formatted by macOS:
 * a recording, playback, a conversion that replaces its source, a library scan and playlists. Every byte is
 * checked, and a file that is in use can't be deleted or renamed. fatfs_tasks.sh runs it. */
#include "ff.h"
#include "diskio.h"
#include "audiofiles/bigfile.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

/* ---- the card, and real locks in place of the FreeRTOS ones ---------------------------- */
PARTITION VolToPart[FF_VOLUMES] = { {0, 0}, {1, 0} };
static int s_fd;
static LBA_t s_sectors;
static atomic_int s_in_disk;
static void slow(void) { if (rand() % 16 == 0) usleep(20); else sched_yield(); }     /* others get a turn while the card is busy */
DSTATUS ff_disk_initialize(BYTE d) { (void)d; return 0; }
DSTATUS ff_disk_status(BYTE d) { (void)d; return 0; }
DRESULT ff_disk_read(BYTE d, BYTE *b, LBA_t s, UINT n)
{
    (void)d;
    CHECK(atomic_fetch_add(&s_in_disk, 1) == 0);           /* the card only ever sees one request at a time */
    slow();
    bool ok = pread(s_fd, b, n * 512u, (off_t)s * 512) == (ssize_t)(n * 512u);
    atomic_fetch_sub(&s_in_disk, 1);
    return ok ? RES_OK : RES_ERROR;
}
DRESULT ff_disk_write(BYTE d, const BYTE *b, LBA_t s, UINT n)
{
    (void)d;
    CHECK(atomic_fetch_add(&s_in_disk, 1) == 0);
    slow();
    bool ok = pwrite(s_fd, b, n * 512u, (off_t)s * 512) == (ssize_t)(n * 512u);
    atomic_fetch_sub(&s_in_disk, 1);
    return ok ? RES_OK : RES_ERROR;
}
static _Atomic unsigned long s_freed;        /* sectors */
DRESULT ff_disk_ioctl(BYTE d, BYTE cmd, void *buf)
{
    (void)d;
    switch (cmd) {
    case CTRL_SYNC: return RES_OK;
    case GET_SECTOR_COUNT: *(LBA_t *)buf = s_sectors; return RES_OK;
    case GET_SECTOR_SIZE: *(WORD *)buf = 512; return RES_OK;
    case CTRL_TRIM: {                        /* what was in them is gone: if one of them still belongs to somebody, that shows */
        const LBA_t *const rt = buf;
        static _Thread_local BYTE junk[64 * 512];
        memset(junk, 0xA5, sizeof junk);
        for (LBA_t at = rt[0]; at <= rt[1];) {
            const UINT n = rt[1] - at + 1 < 64 ? (UINT)(rt[1] - at + 1) : 64;
            if (ff_disk_write(d, junk, at, n) != RES_OK) return RES_ERROR;
            at += n; s_freed += n;
        }
        return RES_OK;
    }
    default: return RES_PARERR;
    }
}
DWORD get_fattime(void) { return (DWORD)(2026 - 1980) << 25 | 12u << 21 | 22u << 16; }

static pthread_mutex_t s_mx[FF_VOLUMES + 1];
void *ff_memalloc(UINT n) { return malloc(n); }
void  ff_memfree(void *p) { free(p); }
int   ff_mutex_create(int v) { return pthread_mutex_init(&s_mx[v], NULL) == 0; }
void  ff_mutex_delete(int v) { pthread_mutex_destroy(&s_mx[v]); }
int   ff_mutex_take(int v) { return pthread_mutex_lock(&s_mx[v]) == 0; }
void  ff_mutex_give(int v) { pthread_mutex_unlock(&s_mx[v]); }

/* ---- files whose every byte is known ---------------------------------------------------- */
static uint8_t at(uint32_t seed, uint32_t pos) { return (uint8_t)((pos * 2654435761u >> 13) + seed * 97 + pos); }
static void fill(uint8_t *p, uint32_t seed, uint32_t pos, uint32_t n) { for (uint32_t i = 0; i < n; i++) p[i] = at(seed, pos + i); }
static bool same(const uint8_t *p, uint32_t seed, uint32_t pos, uint32_t n) { for (uint32_t i = 0; i < n; i++) if (p[i] != at(seed, pos + i)) return false; return true; }

static void make(const char *path, uint32_t seed, uint32_t size, bool sync)
{
    uint8_t b[4096];
    bf_t *f = bf_open(path, BF_CREATE);
    CHECK(f);
    for (uint32_t pos = 0; pos < size;) {
        uint32_t n = 1 + (uint32_t)rand() % sizeof b;
        if (n > size - pos) n = size - pos;
        fill(b, seed, pos, n);
        CHECK(bf_write(f, b, n) == n);
        pos += n;
        if (sync && rand() % 8 == 0) CHECK(bf_sync(f) == 0);
    }
    CHECK(bf_close(f) == 0);
}
static void verify(const char *path, uint32_t seed, uint32_t size)
{
    uint8_t b[8192];
    bf_t *f = bf_open(path, BF_READ);
    CHECK(f && bf_size(f) == size);
    for (uint32_t pos = 0; pos < size;) {
        size_t n = bf_read(f, b, sizeof b);
        CHECK(n && same(b, seed, pos, (uint32_t)n));
        pos += (uint32_t)n;
    }
    CHECK(bf_close(f) == 0);
}

enum { SONG = 700000, REC = 400000, WORK = 250000, SONGS = 4, LISTS = 3 };
static int        s_secs;
static atomic_bool s_stop;
static atomic_int s_recs, s_plays, s_works, s_scans, s_lists, s_refused;

/* records one file after another, on the card every few blocks */
static void *recorder(void *a)
{
    (void)a;
    char p[64];
    for (uint32_t i = 0; !s_stop; i++) {
        snprintf(p, sizeof p, "/T/Rec/rec %03u.opus", i);
        make(p, 1000 + i, REC, true);
        s_recs++;
    }
    return NULL;
}

/* plays songs with seeks; song 0 is the one the conversion wants to replace */
static void *player(void *a)
{
    (void)a;
    uint8_t b[8192];
    while (!s_stop) {
        uint32_t k = (uint32_t)rand() % (SONGS + 1);
        char p[64];
        snprintf(p, sizeof p, k == SONGS ? "/T/Lib/work.wav" : "/T/Lib/Some Artist With A Long Name/song %u.m4a", k);
        bf_t *f = bf_open(p, BF_READ);
        if (!f) { CHECK(k == SONGS); usleep(500); continue; }          /* being replaced right now */
        uint32_t size = (uint32_t)bf_size(f), seed = k;
        CHECK(size == (k == SONGS ? WORK : SONG));
        if (k == SONGS) { CHECK(bf_read(f, b, 1) == 1); seed = b[0] == at(50, 0) ? 50 : 51; }
        for (int j = 0; j < 12; j++) {
            uint32_t pos = (uint32_t)rand() % size;
            CHECK(bf_seek(f, pos) == 0);
            for (int r = 0; r < 4 && pos < size; r++) {
                size_t n = bf_read(f, b, sizeof b);
                CHECK(n && same(b, seed, pos, (uint32_t)n));
                pos += (uint32_t)n;
            }
        }
        CHECK(bf_close(f) == 0);
        s_plays++;
    }
    return NULL;
}

/* writes a new version of a file, deletes the old one when nobody has it open, and renames */
static void *converter(void *a)
{
    (void)a;
    for (uint32_t v = 51; !s_stop; v = v == 51 ? 50 : 51) {
        make("/T/work.tmp", v, WORK, false);
        FRESULT r;
        while ((r = f_unlink("0:/T/Lib/work.wav")) == FR_LOCKED) { s_refused++; usleep(300); }
        CHECK(r == FR_OK);
        CHECK(f_rename("0:/T/work.tmp", "0:/T/Lib/work.wav") == FR_OK);
        s_works++;
    }
    return NULL;
}

static atomic_int s_again;
/* a listing on exFAT can stop with an error when the folder gets another cluster meanwhile; a new one must work (as in library.c) */
static int walk_once(const char *dir, bool last);
static int walk(const char *dir)
{
    int n = -1;
    for (int i = 2; n < 0; i--) if ((n = walk_once(dir, i == 0)) < 0) s_again++;
    return n;
}
static int walk_once(const char *dir, bool last)
{
    FF_DIR d;
    FILINFO fi;
    int n = 0;
    FRESULT r = f_opendir(&d, dir);
    CHECK(r == FR_OK);
    while ((r = f_readdir(&d, &fi)) == FR_OK && fi.fname[0]) {
        char p[400];
        snprintf(p, sizeof p, "%s/%s", dir, fi.fname);
        if (fi.fattrib & AM_DIR) { n += walk(p); continue; }
        n++;
        FILINFO st;
        r = f_stat(p, &st);
        CHECK(r == FR_OK || r == FR_NO_FILE);
    }
    if (r == FR_INT_ERR && !last) { CHECK(f_closedir(&d) == FR_OK); return -1; }
    CHECK(r == FR_OK && f_closedir(&d) == FR_OK);
    return n;
}
static void *scanner(void *a)
{
    (void)a;
    while (!s_stop) { CHECK(walk("0:/T") >= SONGS); s_scans++; usleep(200); }
    return NULL;
}

/* playlists: lines added at the end, now and then written anew beside the old one and swapped */
static void *lists(void *a)
{
    (void)a;
    uint32_t lines[LISTS] = { 0 };
    while (!s_stop) {
        uint32_t k = (uint32_t)rand() % LISTS;
        char p[64], t[64], l[32];
        UINT n;
        FIL f = { 0 };
        snprintf(p, sizeof p, "0:/T/Tape %u.m3u8", k);
        snprintf(t, sizeof t, "%s.tmp", p);
        if (lines[k] < 200) {
            CHECK(f_open(&f, p, FA_WRITE | FA_OPEN_APPEND) == FR_OK);
            snprintf(l, sizeof l, "song %06u\n", lines[k]++);
            CHECK(f_write(&f, l, 12, &n) == FR_OK && n == 12 && f_close(&f) == FR_OK);
        } else {
            CHECK(f_open(&f, t, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
            for (uint32_t i = 0; i < 20; i++) { snprintf(l, sizeof l, "song %06u\n", i); CHECK(f_write(&f, l, 12, &n) == FR_OK && n == 12); }
            CHECK(f_close(&f) == FR_OK && f_unlink(p) == FR_OK && f_rename(t, p) == FR_OK);
            lines[k] = 20;
        }
        CHECK(f_open(&f, p, FA_READ) == FR_OK && f_size(&f) == lines[k] * 12);
        for (uint32_t i = 0; i < lines[k]; i++) {
            char w[32];
            snprintf(w, sizeof w, "song %06u\n", i);
            CHECK(f_read(&f, l, 12, &n) == FR_OK && n == 12 && !memcmp(l, w, 12));
        }
        CHECK(f_close(&f) == FR_OK);
        s_lists++;
    }
    return NULL;
}

/* what the lock promises, one step at a time */
static void rules(void)
{
    const char *p = "/T/Lib/work.wav", *q = "0:/T/Lib/work.wav";
    bf_t *r = bf_open(p, BF_READ), *r2 = bf_open(p, BF_READ);
    FIL f = { 0 };                                                     /* f_open frees f.buf when it refuses */
    CHECK(r && r2);                                                    /* any number of readers */
    CHECK(f_unlink(q) == FR_LOCKED && f_rename(q, "0:/T/x") == FR_LOCKED);
    CHECK(f_open(&f, q, FA_WRITE | FA_OPEN_APPEND) == FR_LOCKED && !bf_open(p, BF_UPDATE) && !bf_open(p, BF_CREATE));
    CHECK(bf_close(r) == 0 && f_unlink(q) == FR_LOCKED && bf_close(r2) == 0);
    verify(p, 50, WORK);                                               /* the refused ones left it alone */
    bf_t *w = bf_open("/T/new", BF_CREATE);
    CHECK(w && !bf_open("/T/new", BF_READ) && f_unlink("0:/T/new") == FR_LOCKED);
    CHECK(bf_close(w) == 0 && f_unlink("0:/T/new") == FR_OK);
    /* as many files as the firmware may have open, and more */
    bf_t *m[32];
    int n = 0;
    char s[64];
    snprintf(s, sizeof s, "/T/Lib/Some Artist With A Long Name/song %u.m4a", 1u);
    for (; n < 24; n++) CHECK((m[n] = bf_open(s, BF_READ)));
    while (n) CHECK(bf_close(m[--n]) == 0);
}

int main(int argc, char **argv)
{
    CHECK(argc == 3);
    s_secs = atoi(argv[2]);
    s_fd = open(argv[1], O_RDWR);
    CHECK(s_fd >= 0);
    s_sectors = (LBA_t)(lseek(s_fd, 0, SEEK_END) / 512);
    static FATFS fs;
    CHECK(f_mount(&fs, "0:", 1) == FR_OK);
    CHECK(f_mkdir("0:/T") == FR_OK && f_mkdir("0:/T/Lib") == FR_OK && f_mkdir("0:/T/Rec") == FR_OK && f_mkdir("0:/T/Lib/Some Artist With A Long Name") == FR_OK);
    char p[64];
    for (uint32_t i = 0; i < SONGS; i++) { snprintf(p, sizeof p, "/T/Lib/Some Artist With A Long Name/song %u.m4a", i); make(p, i, SONG, false); }
    make("/T/Lib/work.wav", 50, WORK, false);
    rules();

    void *(*const job[])(void *) = { recorder, player, converter, scanner, lists, player };
    enum { JOBS = sizeof job / sizeof *job };
    pthread_t t[JOBS];
    for (int i = 0; i < JOBS; i++) CHECK(pthread_create(&t[i], NULL, job[i], NULL) == 0);
    for (int i = 0; i < s_secs; i++) {
        FATFS *v;
        DWORD fre;
        sleep(1);
        CHECK(f_getfree("0:", &fre, &v) == FR_OK);
        if ((uint64_t)fre * v->csize * 512 < 200u << 20) break;
    }
    s_stop = true;
    for (int i = 0; i < JOBS; i++) pthread_join(t[i], NULL);
    printf("%d recordings, %d plays, %d conversions (%d deletes refused), %d scans, %d playlist changes\n",
           s_recs, s_plays, s_works, s_refused, s_scans, s_lists);
    CHECK(s_recs && s_plays && s_works && s_scans && s_lists && s_refused);

    /* after a restart everything is still there */
    CHECK(f_mount(NULL, "0:", 0) == FR_OK && f_mount(&fs, "0:", 1) == FR_OK);
    for (int i = 0; i < s_recs; i++) { snprintf(p, sizeof p, "/T/Rec/rec %03d.opus", i); verify(p, 1000 + (uint32_t)i, REC); }
    for (uint32_t i = 0; i < SONGS; i++) { snprintf(p, sizeof p, "/T/Lib/Some Artist With A Long Name/song %u.m4a", i); verify(p, i, SONG); }
    CHECK(f_mount(NULL, "0:", 0) == FR_OK);
    CHECK(s_freed);
    printf("%lu MB told to be free, and overwritten\n", s_freed / 2048);
    printf("test_fatfs_tasks OK\n");
    return 0;
}
