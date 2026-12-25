/* A folder of the Mac as the card (mac/folder.c): the deck's calls work on it as they do on FatFs. MOVE=1 pretends that the folder is on another drive than the app's private one. */
#include "../folder.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, strerror(errno)); exit(1); } } while (0)

#ifdef MOVE
int elsewhere(const char *a, const char *b, unsigned f)
{
    if (strstr(a, "/own/") && strstr(b, "/music/")) { errno = EXDEV; return -1; }
    return renamex_np(a, b, f);
}
#endif

static void put(const char *p, size_t n)
{
    FIL f = { 0 };
    UINT k;
    static BYTE b[3 << 20];
    for (size_t i = 0; i < n; i++) b[i] = (BYTE)(i * 7 + n);
    CHECK(dk_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK && dk_write(&f, b, (UINT)n, &k) == FR_OK && k == n && dk_close(&f) == FR_OK);
}
static bool same(const char *p, size_t n)
{
    FIL f = { 0 };
    UINT k;
    static BYTE b[3 << 20];
    if (dk_open(&f, p, FA_READ) != FR_OK) return false;
    bool ok = f_size(&f) == n && dk_read(&f, b, sizeof b, &k) == FR_OK && k == n && f_tell(&f) == n;
    for (size_t i = 0; ok && i < n; i++) ok = b[i] == (BYTE)(i * 7 + n);
    dk_close(&f);
    return ok;
}
static int names(const char *p, const char *look)       /* how many, or whether one of them is there */
{
    FF_DIR d;
    static FILINFO i;
    int n = 0;
    CHECK(dk_opendir(&d, p) == FR_OK);
    while (dk_readdir(&d, &i) == FR_OK && i.fname[0]) if (!look || !strcmp(look, i.fname)) n++;
    CHECK(dk_closedir(&d) == FR_OK);
    return n;
}

int main(int argc, char **argv)
{
    CHECK(argc == 2 && !chdir(argv[1]));
    char dir[1100], own[1100], t[1300];
    CHECK(getcwd(t, 1000));
    snprintf(dir, sizeof dir, "%s/music", t); snprintf(own, sizeof own, "%s/own", t);
    CHECK(!mkdir(dir, 0755) && !folder_use("/no/such folder", own) && folder_use(dir, own));
    snprintf(t, sizeof t, "%s/taken.mp3", dir);
    FILE *f = fopen(t, "w"); CHECK(f && fputs("mine", f) >= 0 && !fclose(f));

    static const char *const dirs[] = { "0:/TapeDeck", "0:/TapeDeck/Library", "0:/TapeDeck/Library/Band", "0:/TapeDeck/Library/Band/Album", "0:/TapeDeck/Tapes", "0:/TapeDeck/Covers" };
    for (int i = 0; i < 6; i++) { const FRESULT r = dk_mkdir(dirs[i]); CHECK(r == FR_OK || r == FR_EXIST); }
    put("0:/TapeDeck/Library/Band/Album/one.mp3", 2500001); put("0:/TapeDeck/Library/two.mp3", 1 << 20); put("0:/TapeDeck/Library/caf\xc3\xa9.mp3", 0);
    put("0:/TapeDeck/Tapes/Tape 01.m3u8", 77); put("0:/TapeDeck/index.bin", 12345);
    FILINFO was, now;
    CHECK(dk_stat("0:/TapeDeck/Library/two.mp3", &was) == FR_OK);

    /* everything is there, and what was in the folder before */
    CHECK(same("0:/TapeDeck/Library/Band/Album/one.mp3", 2500001) && same("0:/TapeDeck/Library/two.mp3", 1 << 20) && same("0:/TapeDeck/Library/caf\xc3\xa9.mp3", 0));
    CHECK(same("0:/TapeDeck/Tapes/Tape 01.m3u8", 77) && same("0:/TapeDeck/index.bin", 12345));
    CHECK(dk_stat("0:/TapeDeck/Library/taken.mp3", &now) == FR_OK && now.fsize == 4);
    CHECK(dk_stat("0:/TapeDeck/Library/two.mp3", &now) == FR_OK && now.fdate == was.fdate && now.ftime == was.ftime && now.fsize == was.fsize && !strcmp(now.fname, "two.mp3"));
    CHECK(names("0:/TapeDeck/Library", NULL) == 4 && !names("0:/TapeDeck/Library", "Tapes") && names("0:/TapeDeck/Tapes", NULL) == 1 && names("0:/TapeDeck", NULL) == 2);
    snprintf(t, sizeof t, "%s/cafe\xcc\x81 2.mp3", dir);                          /* as the Finder may write it */
    f = fopen(t, "w"); CHECK(f && !fclose(f));
    CHECK(names("0:/TapeDeck/Library", "caf\xc3\xa9 2.mp3") == 1 && dk_stat("0:/TapeDeck/Library/caf\xc3\xa9 2.mp3", &now) == FR_OK);

    /* the calls, one by one */
    FIL a = { 0 }; UINT k; char b[20] = "";
    CHECK(dk_open(&a, "0:/TapeDeck/no.txt", FA_READ) == FR_NO_FILE && dk_open(&a, "0:/TapeDeck/Library", FA_READ) != FR_OK);
    CHECK(dk_open(&a, "0:/TapeDeck/t", FA_READ | FA_WRITE | FA_OPEN_ALWAYS) == FR_OK && dk_write(&a, "0123456789", 10, &k) == FR_OK && k == 10);
    CHECK(dk_lseek(&a, 4) == FR_OK && dk_truncate(&a) == FR_OK && f_size(&a) == 4 && dk_lseek(&a, 6) == FR_OK && f_size(&a) == 6 && dk_sync(&a) == FR_OK);
    CHECK(dk_lseek(&a, 0) == FR_OK && dk_read(&a, b, 20, &k) == FR_OK && k == 6 && !memcmp(b, "0123\0\0", 6) && dk_close(&a) == FR_OK);
    CHECK(dk_open(&a, "0:/TapeDeck/t", FA_READ) == FR_OK && dk_lseek(&a, 99) == FR_OK && f_tell(&a) == 6 && dk_write(&a, "x", 1, &k) == FR_DENIED && dk_close(&a) == FR_OK);
    CHECK(dk_rename("0:/TapeDeck/t", "0:/TapeDeck/Library/two.mp3") == FR_EXIST && same("0:/TapeDeck/Library/two.mp3", 1 << 20));       /* never over another one */
    put("0:/TapeDeck/half.tmp", 1500000);
    CHECK(dk_rename("0:/TapeDeck/half.tmp", "0:/TapeDeck/Library/Band/three.mp3") == FR_OK && same("0:/TapeDeck/Library/Band/three.mp3", 1500000));
    CHECK(dk_stat("0:/TapeDeck/half.tmp", &now) == FR_NO_FILE && names("0:/TapeDeck/Library/Band", NULL) == 2);
    CHECK(dk_unlink("0:/TapeDeck/Library/Band") == FR_DENIED && dk_unlink("0:/TapeDeck/Library/Band/three.mp3") == FR_OK && dk_unlink("0:/TapeDeck/Library/Band/three.mp3") == FR_NO_FILE);
    CHECK(dk_mkdir("0:/TapeDeck/Library/Band") == FR_EXIST && dk_opendir(&(FF_DIR){ 0 }, "0:/TapeDeck/nowhere") == FR_NO_PATH);
    snprintf(t, sizeof t, "%s/Band/round", dir); CHECK(!symlink(dir, t));        /* leads back up: not followed */
    CHECK(names("0:/TapeDeck/Library/Band", NULL) == 1);
    uint64_t total, room; CHECK(folder_space(&total, &room) && total > room && room);
    puts("folder ok");
    return 0;
}
