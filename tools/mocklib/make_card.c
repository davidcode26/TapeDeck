/*
 * A memory card as a file, with a made-up library on it as a deck would have it:   make_card CARD.img MEGABYTES FOLDER [fat32]
 *
 * FOLDER is what make.sh made. The image gets an exFAT file system (or FAT32), written by the same FatFs code as the firmware's (components/fatfs), with all of
 * FOLDER/sdcard on it: /TapeDeck/Library, the tables and the records of how the songs sound in /TapeDeck, and /mock.txt. Files and folders keep
 * their time, as a deck with its clock on UTC reads it: a deck reads a file again whose time isn't what its tables say.
 * Espressif's emulator takes such a file as the card (esp-emu --sd). Nothing of the computer's own disk tools is used.
 */
#include "ff.h"
#include "diskio.h"
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

PARTITION VolToPart[FF_VOLUMES] = { {0, 0}, {1, 0} };       /* as in ESP-IDF: find the partition */
static int s_fd;
static LBA_t s_sectors;
static unsigned s_files, s_folders;
static unsigned long long s_bytes;

DSTATUS ff_disk_initialize(BYTE d) { (void)d; return 0; }
DSTATUS ff_disk_status(BYTE d) { (void)d; return 0; }
DRESULT ff_disk_read(BYTE d, BYTE *b, LBA_t s, UINT n) { (void)d; return pread(s_fd, b, n * 512u, (off_t)s * 512) == (ssize_t)(n * 512u) ? RES_OK : RES_ERROR; }
DRESULT ff_disk_write(BYTE d, const BYTE *b, LBA_t s, UINT n) { (void)d; return pwrite(s_fd, b, n * 512u, (off_t)s * 512) == (ssize_t)(n * 512u) ? RES_OK : RES_ERROR; }
DRESULT ff_disk_ioctl(BYTE d, BYTE cmd, void *buf)
{
    (void)d;
    switch (cmd) {
    case CTRL_SYNC: return RES_OK;
    case GET_SECTOR_COUNT: *(LBA_t *)buf = s_sectors; return RES_OK;
    case GET_SECTOR_SIZE: *(WORD *)buf = 512; return RES_OK;
    case GET_BLOCK_SIZE: *(DWORD *)buf = 1; return RES_OK;
    default: return RES_PARERR;
    }
}
DWORD get_fattime(void) { return (DWORD)(2026 - 1980) << 25 | 12u << 21 | 28u << 16; }

#define OK(x, what) do { const FRESULT r_ = (x); if (r_ != FR_OK) { fprintf(stderr, "make_card: %s: %s (FatFs says %d)\n", #x, what, (int)r_); exit(1); } } while (0)

static void stamp(const char *path, time_t when)
{
    struct tm t;
    gmtime_r(&when, &t);
    const FILINFO i = { .fdate = (WORD)((t.tm_year - 80) << 9 | (t.tm_mon + 1) << 5 | t.tm_mday), .ftime = (WORD)(t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec / 2) };
    OK(f_utime(path, &i), path);
}

static void copy(const char *from, const char *to)
{
    struct stat st;
    if (stat(from, &st)) { perror(from); exit(1); }
    if (S_ISDIR(st.st_mode)) {
        const bool top = !strcmp(to, "0:");
        if (!top) OK(f_mkdir(to), to);
        s_folders++;
        DIR *d = opendir(from);
        if (!d) { perror(from); exit(1); }
        for (struct dirent *e; (e = readdir(d)); ) {
            if (e->d_name[0] == '.') continue;
            char a[1200], b[1200];
            snprintf(a, sizeof a, "%s/%s", from, e->d_name);
            snprintf(b, sizeof b, "%s/%s", to, e->d_name);
            copy(a, b);
        }
        closedir(d);
        if (!top) stamp(to, st.st_mtime);
        return;
    }
    static BYTE buf[1 << 16];
    static FIL f;
    FILE *in = fopen(from, "rb");
    if (!in) { perror(from); exit(1); }
    OK(f_open(&f, to, FA_WRITE | FA_CREATE_ALWAYS), to);
    for (size_t n; (n = fread(buf, 1, sizeof buf, in)) > 0; ) { UINT put = 0; OK(f_write(&f, buf, (UINT)n, &put), to); if (put != n) { fprintf(stderr, "make_card: the card is full at %s: give it more megabytes\n", to); exit(1); } s_bytes += n; }
    OK(f_close(&f), to);
    fclose(in);
    stamp(to, st.st_mtime);
    s_files++;
}

/* The card read back both ways a deck can: every folder found by its path, and every folder opened where the listing of the one above found it
 * (f_readdir_spot, f_opendir_spot: tools/fatfs_patch). Both must see the same; a sum over the names, sizes and times says so. And a folder
 * that is gone mustn't open from where it was. */
static unsigned long long s_sum[2];
static unsigned s_seen[2], s_opened;
static void look(const char *path, const FF_SPOT *at, int way)
{
    FF_DIR d;
    FF_SPOT spot;
    static FILINFO fi;
    OK(way && at ? f_opendir_spot(&d, "0:", at) : f_opendir(&d, path), "opening a folder to read it back");
    for (;;) {
        OK(way ? f_readdir_spot(&d, &fi, &spot) : f_readdir(&d, &fi), "reading a folder back");
        if (!fi.fname[0]) break;
        unsigned long long h = 1469598103934665603ull;
        for (const char *c = fi.fname; *c; c++) h = (h ^ (unsigned char)*c) * 1099511628211ull;
        s_sum[way] += h ^ (unsigned long long)fi.fsize * 31 ^ (unsigned long long)fi.fdate << 40 ^ (unsigned long long)fi.ftime << 20 ^ fi.fattrib;
        s_seen[way]++;
        char in[1200];
        if (!(fi.fattrib & AM_DIR)) {                        /* every 40th file read both ways: by its path, and by its handle */
            if (!way || s_seen[way] % 40) continue;
            static FIL f, g;
            static BYTE a[4096], b[4096];
            UINT na = 0, nb = 0;
            const FF_SPOT it = spot;
            snprintf(in, sizeof in, "%s/%s", path, fi.fname);
            OK(f_open(&f, in, FA_READ), "opening a file by its path");
            OK(f_open_spot(&g, "0:", &it), "opening a file by its handle");
            OK(f_read(&f, a, sizeof a, &na), "reading it"); OK(f_read(&g, b, sizeof b, &nb), "reading it by its handle");
            if (na != nb || memcmp(a, b, na) || f_size(&f) != f_size(&g)) { fprintf(stderr, "make_card: %s reads differently by its handle\n", in); exit(1); }
            f_close(&f); f_close(&g);
            s_opened++;
            continue;
        }
        const FF_SPOT here = spot;                           /* fi and spot are used again below */
        snprintf(in, sizeof in, "%s/%s", path, fi.fname);
        look(in, &here, way);
    }
    f_closedir(&d);
}
static void check(void)
{
    FF_SPOT top;
    look("0:", NULL, 0);
    OK(f_spot("0:", &top), "the card's own handle");
    look("0:", &top, 1);
    if (s_seen[0] != s_seen[1] || s_sum[0] != s_sum[1] || s_seen[0] + 1 != s_files + s_folders) {        /* the card itself is one of the folders */
        fprintf(stderr, "make_card: read back, %u items by their paths and %u from where they were listed, of %u\n", s_seen[0], s_seen[1], s_files + s_folders);
        exit(1);
    }
    /* What was listed holds until a name comes into that folder or leaves it; names elsewhere don't matter */
    FF_DIR d, in;
    FF_SPOT spot, one = { 0 };
    static FILINFO fi;
    static FIL f;
    if (!s_opened && s_files >= 40) { fprintf(stderr, "make_card: no file was read back by its handle\n"); exit(1); }
    OK(f_mkdir("0:/card check"), "making a folder to try");
    OK(f_mkdir("0:/card check/one"), "making a folder in it");
    OK(f_opendir(&d, "0:/card check"), "opening the folder made to try");
    OK(f_readdir_spot(&d, &fi, &one), "listing it");
    if (strcmp(fi.fname, "one")) { fprintf(stderr, "make_card: the folder made isn't listed\n"); exit(1); }
    OK(f_opendir_spot(&in, "0:", &one), "opening the folder that was listed"); f_closedir(&in);
    FF_SPOT same, file;                                                      /* a path's handle is the one a listing gives */
    static FIL g;
    OK(f_spot("0:/card check/one", &same), "a folder's handle from its path");
    if (same.sclust != one.sclust || same.c_ofs != one.c_ofs || same.c_scl != one.c_scl) { fprintf(stderr, "make_card: a path's handle isn't the listing's\n"); exit(1); }
    OK(f_opendir_spot(&in, "0:", &same), "opening the folder by its path's handle"); f_closedir(&in);
    if (f_open_spot(&g, "0:", &one) == FR_OK) { fprintf(stderr, "make_card: a folder opened as a file\n"); exit(1); }
    OK(f_open(&f, "0:/card check/one/file", FA_WRITE | FA_CREATE_NEW), "making a file in it"); { UINT n; OK(f_write(&f, "abc", 3, &n), "writing it"); } f_close(&f);
    OK(f_spot("0:/card check/one/file", &file), "a file's handle from its path");
    char as[200]; FF_SPOT back;
    ff_spot_path(as, sizeof as, "/sdcard", &file, ".txt");
    if (!ff_spot_from_path(as, &back) || memcmp(&back, &file, sizeof file) || ff_spot_from_path("/sdcard/a:b/file.txt", &back)) { fprintf(stderr, "make_card: a handle as a path isn't read back: %s\n", as); exit(1); }
    { UINT n; char t[4]; OK(f_open_spot(&g, "0:", &back), "opening a file by its path's handle"); OK(f_read(&g, t, 4, &n), "reading it"); f_close(&g);
      if (n != 3 || memcmp(t, "abc", 3)) { fprintf(stderr, "make_card: a file read by its handle has something else in it\n"); exit(1); } }
    OK(f_open(&f, "0:/card check/one/other", FA_WRITE | FA_CREATE_NEW), "making a file beside that"); f_close(&f);
    if (f_open_spot(&g, "0:", &file) != FR_INVALID_OBJECT) { fprintf(stderr, "make_card: a file opened by a handle that was out of date\n"); exit(1); }
    OK(f_unlink("0:/card check/one/other"), "removing it"); OK(f_unlink("0:/card check/one/file"), "removing the file");
    if (one.c_scl % FF_SPOT_DIRS != one.sclust % FF_SPOT_DIRS) {             /* a name inside "one", which is another folder than the listed one */
        OK(f_mkdir("0:/card check/one/deeper"), "making a folder further in");
        OK(f_opendir_spot(&in, "0:", &one), "opening the folder that was listed, after a change elsewhere"); f_closedir(&in);
        OK(f_readdir_spot(&d, &fi, &spot), "listing on, after a change elsewhere");
        OK(f_unlink("0:/card check/one/deeper"), "removing it");
    }
    OK(f_open(&f, "0:/card check/new", FA_WRITE | FA_CREATE_NEW), "making a file beside it"); f_close(&f);
    if (f_readdir_spot(&d, &fi, &spot) != FR_INVALID_OBJECT) { fprintf(stderr, "make_card: a listing went on though a name came into its folder\n"); exit(1); }
    if (f_opendir_spot(&in, "0:", &one) != FR_INVALID_OBJECT) { fprintf(stderr, "make_card: a folder opened from a listing that was out of date\n"); exit(1); }
    OK(f_readdir(&d, NULL), "going back to the beginning");                 /* listed again, it holds again */
    for (;;) { OK(f_readdir_spot(&d, &fi, &spot), "listing it again"); if (!fi.fname[0]) break; if (!strcmp(fi.fname, "one")) one = spot; }
    f_closedir(&d);
    OK(f_opendir_spot(&in, "0:", &one), "opening the folder, listed again"); f_closedir(&in);
    OK(f_unlink("0:/card check/one"), "removing it");
    if (f_opendir_spot(&in, "0:", &one) != FR_INVALID_OBJECT) { fprintf(stderr, "make_card: a folder that was removed opened from where it had been\n"); exit(1); }
    OK(f_unlink("0:/card check/new"), "removing the file");
    OK(f_unlink("0:/card check"), "removing the folder made to try");
}

int main(int argc, char **argv)
{
    if (argc < 4 || argc > 5 || atol(argv[2]) < 64) { fprintf(stderr, "make_card CARD.img MEGABYTES FOLDER [fat32]     (64 MB or more; FOLDER from tools/mocklib/make.sh)\n"); return 2; }
    const off_t bytes = (off_t)atol(argv[2]) << 20;
    s_fd = open(argv[1], O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (s_fd < 0 || ftruncate(s_fd, bytes)) { perror(argv[1]); return 1; }
    s_sectors = (LBA_t)(bytes / 512);

    static BYTE work[1 << 16];
    static FATFS fs;
    const bool fat32 = argc > 4 && !strcmp(argv[4], "fat32");
    /* exFAT with clusters of 32 KB, as cards of 64 GB and more are sold (theirs are larger still); or FAT32 with 4 KB, as a small old card */
    const MKFS_PARM how = { .fmt = fat32 ? FM_FAT32 : FM_EXFAT, .au_size = fat32 ? 4096 : 32768 };
    OK(f_mkfs("0:", &how, work, sizeof work), "making the file system");
    OK(f_mount(&fs, "0:", 1), "opening it");
    char a[1200];
    snprintf(a, sizeof a, "%s/sdcard", argv[3]);
    copy(a, "0:");
    check();
    DWORD free_clusters; FATFS *p;
    OK(f_getfree("0:", &free_clusters, &p), "counting what is free");
    OK(f_mount(NULL, "0:", 0), "closing it");
    close(s_fd);
    printf("%s, %s: %u files in %u folders, %.1f MB of them; %.0f MB of %s MB free\n", argv[1], fat32 ? "FAT32" : "exFAT", s_files, s_folders, (double)s_bytes / 1e6, (double)free_clusters * p->csize * 512 / 1048576, argv[2]);
    return 0;
}
