/* Runs the patched ESP-IDF FatFs (components/fatfs, exFAT on) against a disk image made by macOS.
 * exfat.sh creates the image, runs this, then has macOS check and read what it wrote. */
#include "ff.h"
#include "diskio.h"
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

PARTITION VolToPart[FF_VOLUMES] = { {0, 0}, {1, 0} };     /* as in ESP-IDF: find the partition */
static int s_fd;
static LBA_t s_sectors, s_top;                             /* s_top: how far up the card was written */

DSTATUS ff_disk_initialize(BYTE d) { (void)d; return 0; }
DSTATUS ff_disk_status(BYTE d) { (void)d; return 0; }
DRESULT ff_disk_read(BYTE d, BYTE *b, LBA_t s, UINT n)
{
    (void)d;
    return pread(s_fd, b, n * 512u, (off_t)s * 512) == (ssize_t)(n * 512u) ? RES_OK : RES_ERROR;
}
DRESULT ff_disk_write(BYTE d, const BYTE *b, LBA_t s, UINT n)
{
    (void)d;
    if (s + n > s_top) s_top = s + n;
    return pwrite(s_fd, b, n * 512u, (off_t)s * 512) == (ssize_t)(n * 512u) ? RES_OK : RES_ERROR;
}
DRESULT ff_disk_ioctl(BYTE d, BYTE cmd, void *buf)
{
    (void)d;
    switch (cmd) {
    case CTRL_SYNC: return RES_OK;
    case GET_SECTOR_COUNT: *(LBA_t *)buf = s_sectors; return RES_OK;
    case GET_SECTOR_SIZE: *(WORD *)buf = 512; return RES_OK;
    default: return RES_PARERR;
    }
}
DWORD get_fattime(void) { return (DWORD)(2026 - 1980) << 25 | 12u << 21 | 21u << 16; }

#define OK(x) do { FRESULT r_ = (x); if (r_ != FR_OK) { printf("FAIL %s:%d: %s = %d\n", __FILE__, __LINE__, #x, r_); exit(1); } } while (0)
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static BYTE s_buf[65536];
static void fill(BYTE seed, UINT block) { for (UINT i = 0; i < sizeof s_buf; i++) s_buf[i] = (BYTE)(seed + i * 7 + block * 13); }
static void put(FIL *f, BYTE seed, UINT block) { UINT n; fill(seed, block); OK(f_write(f, s_buf, sizeof s_buf, &n)); CHECK(n == sizeof s_buf); }

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    s_fd = open(argv[1], O_RDWR);
    CHECK(s_fd >= 0);
    s_sectors = (LBA_t)(lseek(s_fd, 0, SEEK_END) / 512);

    static FATFS fs;
    static FIL a, b;
    FATFS *pfs;
    DWORD nfree;
    UINT n;
    OK(f_mount(&fs, "0:", 1));
    CHECK(fs.fs_type == FS_EXFAT);
    OK(f_getfree("0:", &nfree, &pfs));
    printf("exFAT, %u KB clusters, %.1f GB free\n", fs.csize / 2u, (double)nfree * fs.csize * 512 / 1e9);

    /* a 2 TB card: write at its far end, where a sector number no longer fits a signed int */
    bool big = s_sectors > INT32_MAX;
    if (big) {
        CHECK((double)nfree * fs.csize * 512 > 1.99e12);
        fs.last_clst = fs.n_fatent - 60;                    /* then on from the start, once the end is full */
    }

    /* a song copied onto the card by the Mac */
    static BYTE t[64];
    OK(f_open(&a, "0:/TapeDeck/Library/Björk/Jóga – 音楽.txt", FA_READ));
    OK(f_read(&a, t, sizeof t, &n));
    CHECK(n == 14 && !memcmp(t, "hello from mac", 14));
    OK(f_close(&a));

    /* the recorder's pattern: two files growing together (so both fragment), synced as they go */
    OK(f_mkdir("0:/TapeDeck/.rec"));
    OK(f_open(&a, "0:/TapeDeck/.rec/a.part", FA_CREATE_NEW | FA_READ | FA_WRITE));
    OK(f_open(&b, "0:/TapeDeck/.rec/b.part", FA_CREATE_NEW | FA_READ | FA_WRITE));
    for (UINT i = 0; i < 160; i++) {
        put(&a, 1, i);
        put(&b, 2, i);
        if (i % 16 == 15) { OK(f_sync(&a)); OK(f_sync(&b)); }
    }
    /* finalize: patch the header, drop the tail, rename into the library */
    OK(f_lseek(&a, 100));
    OK(f_write(&a, "PATCHED", 7, &n));
    OK(f_lseek(&a, 100 * sizeof s_buf));
    OK(f_truncate(&a));
    OK(f_close(&a));
    OK(f_rename("0:/TapeDeck/.rec/a.part", "0:/TapeDeck/Library/Björk/01 Été.m4a"));

    /* seek and read back through the link map ESP-IDF uses for read-only files */
    static DWORD map[64];
    OK(f_open(&a, "0:/TapeDeck/Library/Björk/01 Été.m4a", FA_READ));
    CHECK(f_size(&a) == 100 * sizeof s_buf);
    a.cltbl = map;
    map[0] = 64;
    FRESULT r = f_lseek(&a, CREATE_LINKMAP);
    CHECK(r == FR_OK || r == FR_NOT_ENOUGH_CORE);       /* ESP-IDF falls back to normal seeks too */
    if (r != FR_OK) a.cltbl = NULL;
    static BYTE got[sizeof s_buf];
    for (int i = 99; i > 0; i -= 7) {
        OK(f_lseek(&a, (FSIZE_t)i * sizeof s_buf));
        OK(f_read(&a, got, sizeof got, &n));
        fill(1, (UINT)i);
        CHECK(n == sizeof got && !memcmp(got, s_buf, n));
    }
    OK(f_close(&a));

    /* power cut: b was synced but never closed. Mount again and it must be whole. */
    static FATFS fs2;
    OK(f_mount(NULL, "0:", 0));
    OK(f_mount(&fs2, "0:", 1));
    OK(f_open(&b, "0:/TapeDeck/.rec/b.part", FA_READ));
    CHECK(f_size(&b) == 160 * sizeof s_buf);
    for (UINT i = 0; i < 160; i++) {
        OK(f_read(&b, got, sizeof got, &n));
        fill(2, i);
        CHECK(n == sizeof got && !memcmp(got, s_buf, n));
    }
    OK(f_close(&b));

    /* names are case-insensitive, and delete frees the space again */
    FILINFO fi;
    OK(f_stat("0:/tapedeck/library/BJÖRK/01 été.M4A", &fi));
    OK(f_unlink("0:/TapeDeck/.rec/b.part"));
    OK(f_mount(NULL, "0:", 0));
    CHECK(!big || s_top > s_sectors - 65536);
    printf("test_exfat OK\n");
    return 0;
}
