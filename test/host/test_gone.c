/* A memory stick that is gone while tasks read from it, write to it and go through its folders (app/gate.h, board/usb_stick.c), on the patched ESP-IDF
 * FatFs: what the stick was made of is freed as soon as gate_shut() says so, and after that nobody may touch it, and everybody gets an error and
 * goes on. fatfs_tasks.sh runs it, many times: once is one moment. */
#include "app/gate.h"
#include "ff.h"
#include "diskio.h"
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#define SECTORS (64u * 1024 * 2)             /* 64 MB */
#define TASKS 6

PARTITION VolToPart[FF_VOLUMES] = { {0, 0}, {1, 0} };
typedef struct { BYTE *b; } stick_t;
static stick_t *s_stick;                     /* as the USB driver's: gone when it is let go */
static atomic_bool s_dead, s_over;
static atomic_int s_asked, s_errors[TASKS], s_steps[TASKS];
static DRESULT move(BYTE *to, const BYTE *from, LBA_t s, UINT n)
{
    stick_t *d = s_stick;
    s_asked++;
    if (rand() % 64 == 0) usleep(300);       /* the others get a turn, and the stick may go in the middle of it */
    if (s_dead) { usleep(2000); return RES_ERROR; }
    if (to) memcpy(to, d->b + (size_t)s * 512, n * 512u); else memcpy(d->b + (size_t)s * 512, from, n * 512u);
    return RES_OK;
}
DSTATUS ff_disk_initialize(BYTE d) { (void)d; return 0; }
DSTATUS ff_disk_status(BYTE d) { (void)d; return s_stick->b ? 0 : STA_NOINIT; }
DRESULT ff_disk_read(BYTE d, BYTE *b, LBA_t s, UINT n) { (void)d; return move(b, NULL, s, n); }
DRESULT ff_disk_write(BYTE d, const BYTE *b, LBA_t s, UINT n) { (void)d; return move(NULL, b, s, n); }
DRESULT ff_disk_ioctl(BYTE d, BYTE cmd, void *buf)
{
    (void)d;
    switch (cmd) {
    case CTRL_SYNC: return s_stick->b && !s_dead ? RES_OK : RES_ERROR;
    case GET_SECTOR_COUNT: *(LBA_t *)buf = SECTORS; return RES_OK;
    case GET_SECTOR_SIZE: *(WORD *)buf = 512; return RES_OK;
    case GET_BLOCK_SIZE: *(DWORD *)buf = 1; return RES_OK;
    default: return RES_PARERR;
    }
}
DWORD get_fattime(void) { return (DWORD)(2027 - 1980) << 25 | 1u << 21 | 1u << 16; }

static pthread_mutex_t s_mx[FF_VOLUMES + 1];
void *ff_memalloc(UINT n) { return malloc(n); }
void  ff_memfree(void *p) { free(p); }
int   ff_mutex_create(int v) { return pthread_mutex_init(&s_mx[v], NULL) == 0; }
void  ff_mutex_delete(int v) { pthread_mutex_destroy(&s_mx[v]); }
static int real_take(int v) { for (int i = 0; i < 20000; i++) { if (pthread_mutex_trylock(&s_mx[v]) == 0) return 1; usleep(50); } return 0; }      /* 1 s and more, then it gives up */
void  ff_mutex_give(int v) { pthread_mutex_unlock(&s_mx[v]); }
static const gate_lock_t k_lock = { real_take, ff_mutex_give };
int   ff_mutex_take(int v) { return gate_take(&k_lock, v); }

static void *worker(void *arg)
{
    const int i = (int)(intptr_t)arg;
    char name[32];
    static BYTE buf[TASKS][20000];
    while (!s_over) {
        FIL f = { 0 }; FF_DIR d = { 0 }; FILINFO in; UINT did = 0;
        FRESULT r;
        if (i == 0) {
            if ((r = f_opendir(&d, "0:/")) == FR_OK) { while ((r = f_readdir(&d, &in)) == FR_OK && in.fname[0]) { } f_closedir(&d); }
        } else {
            snprintf(name, sizeof name, "0:/f%d", i % 3);
            if (i < 4) {
                if ((r = f_open(&f, name, FA_READ)) == FR_OK) {
                    for (int k = 0; k < 4 && r == FR_OK; k++) if ((r = f_lseek(&f, (FSIZE_t)(rand() % 200000))) == FR_OK) r = f_read(&f, buf[i], sizeof buf[i], &did);
                    f_close(&f);
                }
            } else {
                snprintf(name, sizeof name, "0:/new%d", i);
                if ((r = f_open(&f, name, FA_WRITE | FA_CREATE_ALWAYS)) == FR_OK) { r = f_write(&f, buf[i], sizeof buf[i], &did); const FRESULT c = f_close(&f); if (r == FR_OK) r = c; }
            }
        }
        s_steps[i]++;
        if (r != FR_OK) { CHECK(s_dead); s_errors[i]++; }
    }
    return NULL;
}

int main(int argc, char **argv)
{
    srand(argc > 1 ? (unsigned)atoi(argv[1]) : 1);
    static FATFS fs;
    static BYTE work[32768];
    s_stick = malloc(sizeof *s_stick);
    s_stick->b = calloc(SECTORS, 512);
    CHECK(f_mkfs("0:", &(MKFS_PARM){ FM_FAT32 | FM_SFD, 0, 0, 0, 512 }, work, sizeof work) == FR_OK && f_mount(&fs, "0:", 1) == FR_OK);
    for (int i = 0; i < 3; i++) {
        char name[16]; FIL f = { 0 }; UINT did;
        snprintf(name, sizeof name, "0:/f%d", i);
        CHECK(f_open(&f, name, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
        for (int k = 0; k < 8; k++) CHECK(f_write(&f, work, sizeof work, &did) == FR_OK && did == sizeof work);
        CHECK(f_close(&f) == FR_OK);
    }
    pthread_t t[TASKS];
    for (int i = 0; i < TASKS; i++) CHECK(!pthread_create(&t[i], NULL, worker, (void *)(intptr_t)i));
    usleep(20000 + (useconds_t)(rand() % 30000));
    s_dead = true;
    CHECK(gate_shut(&k_lock, 0, 10));
    const int asked = s_asked;
    free(s_stick->b);
    free(s_stick);
    s_stick = NULL;
    usleep(50000);
    s_over = true;
    for (int i = 0; i < TASKS; i++) pthread_join(t[i], NULL);
    CHECK(s_asked == asked);                 /* nobody was at it after that */
    for (int i = 0; i < TASKS; i++) CHECK(s_steps[i] && s_errors[i]);
    return 0;
}
