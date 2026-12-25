/* The SD card: one big file, "Tape Deck Card.img", that takes only as much room on the disk as is on the card. The firmware's
 * own FatFs works on it, with FAT32 up to 32 GB and exFAT above, as cards are sold; macOS isn't asked to mount anything. It has a partition table like any card, so while the
 * app is closed a double click in the Finder mounts it. Both at once would ruin it: whoever has it open keeps the other out.
 * In place of the file it can be a real drive or card, which drive/service.c opens. The same FatFs works on that, too.
 * Or an ordinary folder of the Mac, without any card: folder.c. */
#define CARD_C
#include "chip.h"
#include "card.h"
#include "mac.h"
#include "board/board.h"
#include "diskio.h"
#include "ff.h"
#include "folder.h"
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <sys/file.h>
#include <sys/mount.h>
#include "app/app_events.h"

#define IMAGE  "Tape Deck Card.img"
#define SECTOR 512
#define GB     (1000ull * 1000 * 1000)
#define BLOCK_SECTORS 8192                              /* 4 MB: what flash is erased in. The songs' part of the card starts at such a place */

/* ---- the disks under FatFs ----
 * 0: the deck's card. 1: a real one, while a whole card is copied. base: where its part with the songs starts, if it has a GPT:
 * the firmware's FatFs knows only the older table, which it reads itself. */
static struct disk { int fd; uint64_t size; uint32_t ss; uint64_t base; bool real; } s_d[2] = { { .fd = -1 }, { .fd = -1 } };
static pthread_rwlock_t s_io = PTHREAD_RWLOCK_INITIALIZER;
static _Atomic bool s_folder;                           /* no disk at all */
static _Atomic bool s_gone, s_live;                     /* pulled out, or the app quits: nothing gets through any more */
PARTITION VolToPart[FF_VOLUMES] = { { 0, 0 }, { 1, 0 } };
static bool io(int d, bool put, void *b, uint64_t at, uint32_t n)             /* from the start of the disk */
{
    const struct disk *k = &s_d[d];
    const size_t l = (size_t)n * k->ss;
    pthread_rwlock_rdlock(&s_io);
    const bool ok = !s_gone && k->fd >= 0 && (put ? pwrite(k->fd, b, l, (off_t)(at * k->ss)) : pread(k->fd, b, l, (off_t)(at * k->ss))) == (ssize_t)l;
    const int e = errno;
    pthread_rwlock_unlock(&s_io);
    if (!ok && k->real && !s_gone) {
        ESP_LOGE("card", "the drive: %s at %llu", strerror(e), at);
        if (e == ENXIO || e == ENODEV) mac_card_gone();
    }
    return ok;
}
DSTATUS disk_status(BYTE d) { return d > 1 || s_d[d].fd < 0 || s_gone ? STA_NOINIT : 0; }
DSTATUS disk_initialize(BYTE d) { return disk_status(d); }
DRESULT disk_read(BYTE d, BYTE *b, LBA_t at, UINT n) { return io(d, false, b, s_d[d].base + at, n) ? RES_OK : RES_ERROR; }
DRESULT disk_write(BYTE d, const BYTE *b, LBA_t at, UINT n) { return io(d, true, (void *)(uintptr_t)b, s_d[d].base + at, n) ? RES_OK : RES_ERROR; }
static bool flushed(int d) { return !s_gone && (s_d[d].real ? mac_drive_flush() : !fsync(s_d[d].fd)); }
DRESULT disk_ioctl(BYTE d, BYTE cmd, void *arg)
{
    switch (cmd) {
    case CTRL_SYNC:        return flushed(d) ? RES_OK : RES_ERROR;
    case GET_SECTOR_COUNT: *(LBA_t *)arg = (LBA_t)(s_d[d].size / s_d[d].ss); return RES_OK;
    case GET_SECTOR_SIZE:  *(WORD *)arg = (WORD)s_d[d].ss; return RES_OK;
    case GET_BLOCK_SIZE:   *(DWORD *)arg = BLOCK_SECTORS; return RES_OK;
    case CTRL_TRIM: {                                   /* deleted: its room goes back to the Mac. Whole 4 KB blocks only */
        if (s_d[d].real) return RES_OK;
        const LBA_t *r = arg;
        off_t a = ((off_t)(s_d[d].base + r[0]) * SECTOR + 4095) & ~4095ll, e = ((off_t)(s_d[d].base + r[1]) + 1) * SECTOR & ~4095ll;
        if (e > a) fcntl(s_d[d].fd, F_PUNCHHOLE, &(struct fpunchhole){ .fp_offset = a, .fp_length = e - a });
        return RES_OK;
    }
    default: return RES_PARERR;
    }
}
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t le64(const uint8_t *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }
static void find_base(int d)
{
    static uint8_t b[4096], t[4096], v[4096];
    const uint32_t ss = s_d[d].ss;
    s_d[d].base = 0;
    if (!io(d, false, b, 0, 1) || b[510] != 0x55 || b[511] != 0xAA || b[446 + 4] != 0xEE) return;
    if (!io(d, false, b, 1, 1) || memcmp(b, "EFI PART", 8)) return;
    const uint64_t at = le64(b + 72);
    const uint32_t n = le32(b + 80), each = le32(b + 84);
    if (each < 128 || each > ss || ss % each) return;
    for (uint32_t i = 0; i < n && i < 128; i++) {
        if (i % (ss / each) == 0 && !io(d, false, t, at + i / (ss / each), 1)) return;
        const uint8_t *e = t + i % (ss / each) * each;
        const uint64_t from = le64(e + 32);
        if (!le32(e) || le32(e) == 0xC12A7328 || from >= s_d[d].size / ss || !io(d, false, v, from, 1)) continue;        /* that one is for starting computers */
        if (!memcmp(v + 3, "EXFAT   ", 8) || !memcmp(v + 82, "FAT32   ", 8) || !memcmp(v + 54, "FAT16   ", 8)) { s_d[d].base = from; return; }
    }
}
static void put_in(int d, int fd, uint64_t size, uint32_t ss, bool real) { s_d[d] = (struct disk){ .fd = fd, .size = size, .ss = ss, .real = real }; find_base(d); }
static void take_out(int d)
{
    if (s_d[d].fd < 0) return;
    close(s_d[d].fd);
    s_d[d].fd = -1;
    if (s_d[d].real) mac_drive_close();
}
bool mac_card_live(void) { return s_live; }
bool mac_card_folder(void) { return s_folder; }
void mac_card_gone(void)
{
    if (atomic_exchange(&s_gone, true)) return;
    ESP_LOGE("card", "the drive is gone");
    if (!s_live) return;                                /* a copy says so itself */
    td_post(TD_EVT_SD_REMOVED, NULL, 0);
    mac_drive_gone();
}
void mac_card_end(void)
{
    pthread_rwlock_wrlock(&s_io);                       /* what is being written gets there */
    s_gone = true;
    pthread_rwlock_unlock(&s_io);
    for (int d = 0; d < 2; d++) if (s_d[d].real) take_out(d);
}
DWORD get_fattime(void)
{
    const time_t t = time(NULL);
    struct tm m;
    gmtime_r(&t, &m);                                   /* the deck's clock holds local time */
    if (m.tm_year < 80) return 1u << 21 | 1u << 16;
    return (DWORD)(m.tm_year - 80) << 25 | (DWORD)(m.tm_mon + 1) << 21 | (DWORD)m.tm_mday << 16 | (DWORD)m.tm_hour << 11 | (DWORD)m.tm_min << 5 | (DWORD)m.tm_sec / 2;
}

/* ---- what FatFs wants from the system ---- */
void *ff_memalloc(size_t n) { return malloc(n); }
void ff_memfree(void *p) { free(p); }
static pthread_mutex_t s_vol[FF_VOLUMES + 1];
int  ff_mutex_create(int v) { return !pthread_mutex_init(&s_vol[v], NULL); }
void ff_mutex_delete(int v) { pthread_mutex_destroy(&s_vol[v]); }
int  ff_mutex_take(int v) { return !pthread_mutex_lock(&s_vol[v]); }
void ff_mutex_give(int v) { pthread_mutex_unlock(&s_vol[v]); }

/* ---- in and out ---- */
static FATFS s_fs;
static bool s_in;

/* A "64 GB" card holds a few percent more or less, by its maker. 5 % less here, and the file can be written to any of them.
 * Files from before that were as large as their name. */
static uint64_t bytes_of(int gb) { return gb * (GB / 100 * 95) / (BLOCK_SECTORS * SECTOR) * (BLOCK_SECTORS * SECTOR); }
int mac_card_gb(void) { const uint64_t n = s_d[0].size; return s_live || s_folder ? 0 : (int)(n % GB ? (n + GB / 2) / (GB / 100 * 95) : n / GB); }
static bool format(int gb)
{
    static BYTE work[65536];
    s_d[0].size = bytes_of(gb);
    if (ftruncate(s_d[0].fd, (off_t)s_d[0].size)) return false;
    return f_mkfs("0:", &(MKFS_PARM){ .fmt = gb > 32 ? FM_EXFAT : FM_FAT32 }, work, sizeof work) == FR_OK;
}

/* ---- whole cards, block by block ----
 * Before the deck starts, so nothing changes meanwhile. Only the blocks that are used: the tables, and what they say is taken. */
#define PIECE (1 << 20)
typedef struct { int from, to; bool holes; uint8_t *b; uint64_t done, all; const char *what; } copy_t;
static bool blocks(copy_t *c, uint64_t at, uint64_t n)
{
    const uint32_t ss = s_d[c->from].ss;
    while (n) {
        const uint32_t k = n < PIECE / ss ? (uint32_t)n : PIECE / ss;
        if (!io(c->from, false, c->b, at, k)) return false;
        /* a new file is all zeros: none are written, and it takes no room for them */
        if (!(c->holes && !c->b[0] && !memcmp(c->b, c->b + 1, (size_t)k * ss - 1)) && !io(c->to, true, c->b, at, k)) return false;
        at += k; n -= k; c->done += (uint64_t)k * ss;
        mac_progress(c->what, (double)c->done / (double)c->all);
    }
    return true;
}
static uint64_t used(const FATFS *fs, DWORD free_clusters) { return ((uint64_t)fs->database + (uint64_t)(fs->n_fatent - 2 - free_clusters) * fs->csize) * fs->ssize; }
static bool copy_card(const FATFS *fs, copy_t *c)       /* fs: the one it comes from, mounted */
{
    const uint32_t ss = fs->ssize, n = fs->n_fatent - 2;
    const uint64_t base = s_d[c->from].base, all = s_d[c->from].size / ss;
    static uint8_t map[4096], first[4096], none[4096];
    bool ok = (c->b = malloc(PIECE)) != NULL && io(c->from, false, first, 0, 1)
              && io(c->to, true, none, 0, 1)            /* its table comes last: broken off, the card counts as empty, not as good */
              && blocks(c, 1, base + fs->database - 1);
    uint32_t run = 0, len = 0;
    for (uint32_t i = 0; ok && i <= n; i++) {
        bool taken = false;
        if (i < n) {
            const uint64_t bit = fs->fs_type == FS_EXFAT ? i : (uint64_t)(i + 2) * (fs->fs_type == FS_FAT32 ? 32 : 16);
            const uint32_t in = (uint32_t)(bit % (ss * 8));
            if (!in || !i) ok = io(c->from, false, map, base + (fs->fs_type == FS_EXFAT ? fs->bitbase : fs->fatbase) + bit / (ss * 8), 1);
            const uint8_t *p = map + in / 8;
            taken = fs->fs_type == FS_EXFAT ? *p >> in % 8 & 1 : fs->fs_type == FS_FAT32 ? (le32(p) & 0x0FFFFFFF) != 0 : (p[0] | p[1]) != 0;
        }
        if (taken) { if (!len++) run = i; continue; }
        if (len && ok) ok = blocks(c, base + fs->database + (uint64_t)run * fs->csize, (uint64_t)len * fs->csize);
        len = 0;
    }
    if (ok && base) ok = blocks(c, all - 33, 33);       /* the second copy of a GPT */
    ok = ok && flushed(c->to) && io(c->to, true, first, 0, 1) && flushed(c->to);
    free(c->b);
    return ok;
}
static void why_not(FRESULT r) { mac_tell("There is no FAT32 or exFAT on it", r == FR_NO_FILESYSTEM ? "The deck reads cards and drives with FAT32 or exFAT. Disk Utility can erase one as ExFAT. That deletes everything on it."
                                                                                  : "The deck can't read its file system. Disk Utility's First Aid may repair it."); }

static void card_out(void)                              /* the deck's card onto a real one */
{
    uint64_t size;
    uint32_t ss;
    static FATFS a, b;
    DWORD f1, f2;
    FATFS *p;
    FRESULT r = f_mount(&a, "0:", 1);
    if (r == FR_OK) r = f_getfree("0:", &f1, &p);
    if (r != FR_OK || a.fs_type == FS_FAT12) { mac_tell("The deck's card can't be read", "Nothing was copied."); f_mount(NULL, "0:", 0); return; }
    const int fd = mac_card_drive(CARD_OUT, &size, &ss);
    if (fd >= 0) {
        s_d[1] = (struct disk){ .fd = fd, .size = size, .ss = ss, .real = true };
        if (ss != SECTOR) mac_tell("That drive can't take the copy", "Its blocks have another size than the card's. Nothing was changed on it.");
        else if (size < s_d[0].size) {
            char t[300];
            snprintf(t, sizeof t, "The deck's card has %.2f GB, this one %.2f GB. Nothing was changed on it. You can copy the folder TapeDeck to it in the Finder: quit Tape Deck and open the card's file.", (double)s_d[0].size / GB, (double)size / GB);
            mac_tell("That card is too small", t);
        } else {
            copy_t c = { .from = 0, .to = 1, .all = used(&a, f1), .what = "Copying the deck's card. Leave the other one in." };
            bool ok = copy_card(&a, &c);
            mac_progress(NULL, -1);
            s_d[1].base = s_d[0].base;
            if (ok) { ok = f_mount(&b, "1:", 1) == FR_OK && f_getfree("1:", &f2, &p) == FR_OK && f1 == f2; f_mount(NULL, "1:", 0); }
            fprintf(stderr, "cards: %.1f MB out, %s\n", (double)c.done / 1e6, ok ? "ok" : "FAILED");
            mac_tell(ok ? "The card is ready" : "The card couldn't be copied", ok ? "It holds the same as the deck's card." : "What was on it is gone, and the copy isn't complete. The deck's own card is as it was.");
        }
        take_out(1);
        s_gone = false;
    }
    f_mount(NULL, "0:", 0);
}
#define COMES "Tape Deck Card.new"
static void card_in(void)                               /* a real one in the place of the deck's, as a file */
{
    uint64_t size;
    uint32_t ss;
    static FATFS a;
    FATFS *p;
    DWORD n;
    FILINFO i;
    const int fd = mac_card_drive(CARD_IN, &size, &ss);
    if (fd < 0) return;
    put_in(1, fd, size, ss, true);
    const struct disk mine = s_d[0];
    bool ok = false;
    const FRESULT r = f_mount(&a, "1:", 1);
    if (r != FR_OK) why_not(r);
    else if (ss != SECTOR) mac_tell("That card can't be copied", "Its blocks have a size that a card's file can't have. You can still use it directly.");
    else if (f_stat("1:/TapeDeck", &i) != FR_OK) mac_tell("That isn't a Tape Deck card", "It has no folder TapeDeck. The deck's card stays as it is. To add other music, drop it on the window.");
    else if (f_getfree("1:", &n, &p) != FR_OK || a.fs_type == FS_FAT12) mac_tell("That card can't be read", "The deck's card stays as it is.");
    else if (used(&a, n) + GB > mac_room()) {
        char t[200];
        snprintf(t, sizeof t, "The copy needs %.1f GB on this Mac. The deck's card stays as it is. You can use the card directly instead.", (double)(used(&a, n) + GB) / GB);
        mac_tell("There isn't enough room on this Mac", t);
    } else {
        const int to = open(COMES, O_RDWR | O_CREAT | O_TRUNC | O_EXLOCK | O_NONBLOCK, 0644);
        copy_t c = { .from = 1, .to = 0, .holes = true, .all = used(&a, n), .what = "Copying the card to this Mac" };
        if (to >= 0 && !ftruncate(to, (off_t)size)) {
            s_d[0] = (struct disk){ .fd = to, .size = size, .ss = ss };
            ok = copy_card(&a, &c);
            s_d[0] = mine;
        }
        mac_progress(NULL, -1);
        if (ok && !mac_card_trash(IMAGE)) { ok = false; ESP_LOGE("card", "the old card can't go to the Trash: it stays"); }
        if (ok && rename(COMES, IMAGE)) { ok = false; ESP_LOGE("card", "the new card stays %s: %s", COMES, strerror(errno)); }
        if (ok) { close(mine.fd); put_in(0, to, size, ss, false); }
        else if (to >= 0) { close(to); if (!access(IMAGE, F_OK)) unlink(COMES); }
        fprintf(stderr, "cards: %.1f MB in, %s\n", (double)c.done / 1e6, ok ? "ok" : "FAILED");
        if (!ok) mac_tell("The card couldn't be copied", "The deck's card stays as it was.");
    }
    f_mount(NULL, "1:", 0);
    take_out(1);
    s_gone = false;
}

/* 0 and the file is ours */
static int take(const char *file)
{
    s_d[0] = (struct disk){ .fd = open(file, O_RDWR | O_CREAT | O_EXLOCK | O_NONBLOCK, 0644), .ss = SECTOR };
    return s_d[0].fd < 0 ? errno : 0;
}
static int take_after(const char *file, bool wait)      /* the app from before may still be quitting */
{
    int e = take(file);
    for (int i = 0; wait && e == EWOULDBLOCK && i < 100; i++) { usleep(100000); e = take(file); }
    return e;
}
/* The older table, which the real deck reads too. A GUID table there was goes, with its copy at the end */
static bool erase(int gb, uint64_t size, uint32_t ss)
{
    static BYTE work[65536];
    if (size / ss > UINT32_MAX) { mac_tell("That drive is too large to format here", "The deck formats drives up to 2 TB. Nothing was changed on it."); return false; }
    s_d[0].base = 0;
    memset(work, 0, sizeof work);
    for (uint32_t i = 0; i < 34; i++) if (!io(0, true, work, i, 1) || !io(0, true, work, size / ss - 1 - i, 1)) return false;
    if (f_mkfs("0:", &(MKFS_PARM){ .fmt = gb > 32 ? FM_EXFAT : FM_FAT32 }, work, sizeof work) != FR_OK || f_mount(&s_fs, "0:", 1) != FR_OK) {
        mac_tell("The drive couldn't be formatted", "What was on it is gone. Try again, or erase it in Disk Utility as ExFAT.");
        return false;
    }
    f_setlabel("0:TAPE DECK");
    f_mount(NULL, "0:", 0);
    if (!flushed(0)) return false;
    mac_card_erased();
    return true;
}
static bool drive_in(int gb)                            /* gb: erased first, 0: as it is */
{
    uint64_t size;
    uint32_t ss;
    if (take_after("drive.lock", true)) { ESP_LOGE("card", "another Tape Deck has the drive"); mac_card_in_use(); return false; }       /* stays open: ours until the app quits */
    int fd = gb ? mac_card_drive(CARD_ERASE, &size, &ss) : -1;
    if (fd < 0) { gb = 0; fd = mac_card_drive(CARD_LIVE, &size, &ss); }      /* not erased after all: used as it is */
    s_d[0].fd = -1;
    if (fd < 0) return false;
    put_in(0, fd, size, ss, true);
    if (gb) { const bool ok = erase(gb, size, ss); mac_progress(NULL, -1); fprintf(stderr, "cards: formatted, %s\n", ok ? "ok" : "FAILED"); }
    const FRESULT r = f_mount(&s_fs, "0:", 1);
    if (r == FR_OK) { s_live = true; fprintf(stderr, "cards: on the drive, %.1f GB\n", (double)size / GB); return true; }
    f_mount(NULL, "0:", 0);
    take_out(0);
    why_not(r);
    return false;
}
/* ---- a folder in its place ---- */
#define OWN "folder"                                    /* in the app's private one */
static void filling(double part) { mac_progress("Copying the card's songs into the folder", part); }
static void fill_folder(void)                           /* the card's file is ours and mounted when this starts */
{
    char dir[1024];
    FATFS *p;
    DWORD n;
    uint64_t room;
    int kept;
    if (!mac_folder_path(dir, sizeof dir, true)) return;
    if (f_getfree("0:", &n, &p) != FR_OK) { mac_tell("The card can't be read", "Nothing was copied. The deck goes on with the card."); return; }
    const uint64_t bytes = used(&s_fs, n);
    struct statfs st;
    room = statfs(dir, &st) ? 0 : (uint64_t)st.f_bavail * st.f_bsize;
    if (bytes + GB > room) {
        char t[200];
        snprintf(t, sizeof t, "The songs and the rest need %.1f GB. Nothing was copied, and the deck goes on with the card.", (double)(bytes + GB) / GB);
        mac_tell("There isn't enough room for the folder", t);
        return;
    }
    mkdir(OWN ".new", 0700);
    bool ok = folder_fill(dir, OWN ".new", bytes, &kept, filling);
    mac_progress(NULL, -1);
    if (ok) ok = !rename(OWN ".new", OWN) && mac_folder_keep();
    fprintf(stderr, "cards: into the folder, %s, %d left out\n", ok ? "ok" : "FAILED", kept);
    if (!ok) { mac_tell("Not all of the card could be copied", "The deck goes on with the card, where everything still is. What has been copied stays in the folder; choose it again to go on from there."); return; }
    if (kept) {
        char t[200];
        snprintf(t, sizeof t, "%d files weren't copied, as the folder had others with the same names. They are still on the card.", kept);
        mac_tell("The folder is ready", t);
    }
}
static bool folder_in(void)
{
    char dir[1024];
    if (take_after("drive.lock", true)) { ESP_LOGE("card", "another Tape Deck has the folder"); mac_card_in_use(); return false; }      /* stays open, as for a drive */
    s_d[0].fd = -1;
    while (mac_folder_path(dir, sizeof dir, false)) {
        if (folder_use(dir, OWN)) { s_folder = true; fprintf(stderr, "cards: in a folder of the Mac\n"); mac_folder_watch(dir); return true; }
        if (!mac_folder_again(dir)) break;
    }
    return false;
}
esp_err_t board_sd_mount(void)
{
    if (s_in) return ESP_OK;
    bool fresh = false, asked = false, fill = false;
    int gb = 0;
    if (s_d[0].fd < 0) {
        mac_job_t job = mac_card_job(&gb);
        if (job == CARD_FOLDER) {
            if (folder_in()) { s_in = true; return ESP_OK; }
            mac_card_no_drive();
            job = CARD_FILE;
        }
        if (job == CARD_LIVE || job == CARD_ERASE) {
            if (drive_in(job == CARD_ERASE ? gb : 0)) { s_in = true; return ESP_OK; }
            mac_card_no_drive();
            job = CARD_FILE;
            gb = 0;
        }
        asked = job == CARD_FORMAT;
        fill = job == CARD_FILL;
        int e = take_after(IMAGE, job != CARD_FILE);
        struct stat st;
        if (!e && asked && !fstat(s_d[0].fd, &st) && st.st_size) {
            if (!mac_card_trash(IMAGE)) ESP_LOGE("card", "the old card can't go to the Trash: it stays");
            else { close(s_d[0].fd); e = take(IMAGE); }
        }
        if (e) {
            ESP_LOGE("card", "%s: %s", IMAGE, strerror(e));
            if (e == EWOULDBLOCK || e == EBUSY) mac_card_in_use();
            return ESP_FAIL;
        }
        fresh = !fstat(s_d[0].fd, &st) && !st.st_size;
        s_d[0].size = (uint64_t)st.st_size;
        if (fresh && !format(gb ? gb : 64)) { ESP_LOGE("card", "can't format"); ftruncate(s_d[0].fd, 0); close(s_d[0].fd); s_d[0].fd = -1; return ESP_FAIL; }
        find_base(0);
        if (job == CARD_OUT) card_out();
        if (job == CARD_IN) card_in();
    }
    const FRESULT r = f_mount(&s_fs, "0:", 1);
    if (r != FR_OK) { ESP_LOGE("card", "FatFs can't read it: %d", r); f_mount(NULL, "0:", 0); return ESP_FAIL; }
    s_in = true;
    if (fill) {
        fill_folder();
        if (mac_folder_kept()) {                        /* on in the folder: the card's file is closed */
            f_mount(NULL, "0:", 0);
            close(s_d[0].fd);
            s_d[0].fd = -1;
            s_in = false;
            return board_sd_mount();
        }
    }
    if (fresh) { f_setlabel("0:TAPE DECK"); if (!asked) mac_first_songs(); }
    return ESP_OK;
}
bool board_sd_sleep(bool on)                            /* the file stays ours */
{
    if (s_folder) { s_in = !on; return true; }
    if (!on) return board_sd_mount() == ESP_OK;
    if (s_in && f_mount(NULL, "0:", 0) != FR_OK) return false;
    s_in = false;
    return true;
}
bool board_sd_space(uint64_t *total, uint64_t *free_bytes)
{
    FATFS *fs;
    DWORD n;
    if (s_in && s_folder) return folder_space(total, free_bytes);
    if (!s_in || f_getfree("0:", &n, &fs) != FR_OK) return false;
    *total = (uint64_t)(fs->n_fatent - 2) * fs->csize * fs->ssize;
    *free_bytes = (uint64_t)n * fs->csize * fs->ssize;
    return true;
}

/* ---- the C library's calls ---- */
static struct file { FIL f; FILE *c; bool used, append; } s_file[BOARD_SD_FILES];
static pthread_mutex_t s_files = PTHREAD_MUTEX_INITIALIZER;
#define FD0 100000                                      /* our numbers, far from the Mac's */

static int no(FRESULT r)                                /* as vfs_fat.c has them */
{
    static const int e[] = { [FR_OK] = 0, [FR_DISK_ERR] = EIO, [FR_INT_ERR] = EIO, [FR_NOT_READY] = ENODEV, [FR_NO_FILE] = ENOENT, [FR_NO_PATH] = ENOENT, [FR_INVALID_NAME] = EINVAL,
        [FR_DENIED] = EACCES, [FR_EXIST] = EEXIST, [FR_INVALID_OBJECT] = EBADF, [FR_WRITE_PROTECTED] = EACCES, [FR_INVALID_DRIVE] = ENXIO, [FR_NOT_ENABLED] = ENODEV,
        [FR_NO_FILESYSTEM] = ENODEV, [FR_MKFS_ABORTED] = EINTR, [FR_TIMEOUT] = ETIMEDOUT, [FR_LOCKED] = EACCES, [FR_NOT_ENOUGH_CORE] = ENOMEM, [FR_TOO_MANY_OPEN_FILES] = ENFILE,
        [FR_INVALID_PARAMETER] = EINVAL };
    if (r == FR_OK) return 0;
    errno = r < sizeof e / sizeof *e && e[r] ? e[r] : EIO;
    return -1;
}
static const char *at(char *o, const char *p)           /* o: 300 */
{
    const size_t n = strlen(BOARD_SD_ROOT);
    snprintf(o, 300, "0:%s", !strncmp(p, BOARD_SD_ROOT, n) ? p + n : "/not on the card");
    return o;
}

static int on_read(void *a, char *b, int n) { UINT k; return no(dk_read(&((struct file *)a)->f, b, (UINT)n, &k)) ? -1 : (int)k; }
static int on_write(void *a, const char *b, int n)
{
    struct file *f = a;
    UINT k;
    if (f->append && no(dk_lseek(&f->f, f_size(&f->f)))) return -1;
    if (no(dk_write(&f->f, b, (UINT)n, &k))) return -1;
    if (!k && n) { errno = ENOSPC; return -1; }
    return (int)k;
}
static fpos_t on_seek(void *a, fpos_t to, int from)
{
    FIL *f = &((struct file *)a)->f;
    to += from == SEEK_CUR ? (fpos_t)f_tell(f) : from == SEEK_END ? (fpos_t)f_size(f) : 0;
    if (to < 0) { errno = EINVAL; return -1; }
    return no(dk_lseek(f, (FSIZE_t)to)) ? -1 : (fpos_t)f_tell(f);
}
static int on_close(void *a)
{
    struct file *f = a;
    const int r = no(dk_close(&f->f));
    pthread_mutex_lock(&s_files);
    f->used = false;
    pthread_mutex_unlock(&s_files);
    return r;
}
FILE *card_fopen(const char *path, const char *mode)
{
    char p[300];
    const bool plus = strchr(mode, '+') != NULL;
    const BYTE how = mode[0] == 'r' ? (plus ? FA_READ | FA_WRITE : FA_READ) : (mode[0] == 'w' ? FA_CREATE_ALWAYS : FA_OPEN_ALWAYS) | FA_WRITE | (plus ? FA_READ : 0);
    struct file *f = NULL;
    pthread_mutex_lock(&s_files);
    for (int i = 0; i < BOARD_SD_FILES && !f; i++) if (!s_file[i].used) f = &s_file[i];
    if (f) { f->used = true; f->c = NULL; }
    pthread_mutex_unlock(&s_files);
    if (!f) { ESP_LOGE("card", "open: no free file descriptors"); errno = ENFILE; return NULL; }
    memset(&f->f, 0, sizeof f->f);
    f->append = mode[0] == 'a';
    FRESULT r = dk_open(&f->f, at(p, path), how);
    if (r == FR_OK && f->append) r = dk_lseek(&f->f, f_size(&f->f));
    if (no(r)) { pthread_mutex_lock(&s_files); f->used = false; pthread_mutex_unlock(&s_files); return NULL; }
    FILE *c = funopen(f, how & FA_READ ? on_read : NULL, how & FA_WRITE ? on_write : NULL, on_seek, on_close);
    setvbuf(c, NULL, _IOFBF, 4096);                     /* CONFIG_FATFS_VFS_FSTAT_BLKSIZE */
    pthread_mutex_lock(&s_files);
    f->c = c;
    pthread_mutex_unlock(&s_files);
    return c;
}
int card_fileno(FILE *c)
{
    int fd = -1;
    pthread_mutex_lock(&s_files);
    for (int i = 0; i < BOARD_SD_FILES; i++) if (s_file[i].used && s_file[i].c == c) fd = FD0 + i;
    pthread_mutex_unlock(&s_files);
    return fd;
}
static FIL *of(int fd) { if (fd >= FD0 && fd < FD0 + BOARD_SD_FILES) return &s_file[fd - FD0].f; errno = EBADF; return NULL; }
int card_fsync(int fd) { FIL *f = of(fd); return f ? no(dk_sync(f)) : -1; }
int card_fstat(int fd, struct stat *st)
{
    FIL *f = of(fd);
    if (!f) return -1;
    memset(st, 0, sizeof *st);
    st->st_size = (off_t)f_size(f);
    st->st_mode = S_IFREG | 0777;
    return 0;
}
static int cut(FIL *f, off_t n)                         /* only shorter: the deck never makes one longer this way */
{
    if (n < 0 || (FSIZE_t)n > f_size(f)) { errno = EINVAL; return -1; }
    const FSIZE_t was = f_tell(f);
    FRESULT r = dk_lseek(f, (FSIZE_t)n);
    if (r == FR_OK) r = dk_truncate(f);
    if (r == FR_OK && was < (FSIZE_t)n) r = dk_lseek(f, was);
    return no(r);
}
int card_ftruncate(int fd, off_t n) { FIL *f = of(fd); return f ? cut(f, n) : -1; }
int card_truncate(const char *path, off_t n)
{
    char p[300];
    FIL *f = calloc(1, sizeof *f);
    int r = no(dk_open(f, at(p, path), FA_READ | FA_WRITE));
    if (!r) { r = cut(f, n); if (no(dk_close(f))) r = -1; }
    free(f);
    return r;
}
int card_stat(const char *path, struct stat *st)
{
    char p[300];
    FILINFO i = { .fattrib = AM_DIR };
    at(p, path);
    if (p[2] && strcmp(p, "0:/") && no(dk_stat(p, &i))) return -1;
    memset(st, 0, sizeof *st);
    st->st_size = (off_t)i.fsize;
    st->st_mode = (i.fattrib & AM_DIR ? S_IFDIR : S_IFREG) | 0777;
    struct tm t = { .tm_mday = i.fdate & 31, .tm_mon = (i.fdate >> 5 & 15) - 1, .tm_year = (i.fdate >> 9) + 80, .tm_hour = i.ftime >> 11, .tm_min = i.ftime >> 5 & 63, .tm_sec = (i.ftime & 31) * 2 };
    st->st_mtime = timegm(&t);
    return 0;
}
int card_access(const char *path, int how) { (void)how; struct stat st; return card_stat(path, &st); }
int card_mkdir(const char *path, mode_t mode) { (void)mode; char p[300]; return no(dk_mkdir(at(p, path))); }
int card_remove(const char *path) { char p[300]; return no(dk_unlink(at(p, path))); }
int card_rename(const char *from, const char *to) { char p[300], q[300]; return no(dk_rename(at(p, from), at(q, to))); }

struct dir { FF_DIR d; struct dirent e; };
DIR *card_opendir(const char *path)
{
    char p[300];
    struct dir *d = calloc(1, sizeof *d);
    if (no(dk_opendir(&d->d, at(p, path)))) { free(d); return NULL; }
    return (DIR *)(void *)d;
}
struct dirent *card_readdir(DIR *dir)
{
    struct dir *d = (struct dir *)(void *)dir;
    FILINFO i;
    if (no(dk_readdir(&d->d, &i)) || !i.fname[0]) return NULL;
    snprintf(d->e.d_name, sizeof d->e.d_name, "%s", i.fname);
    d->e.d_type = i.fattrib & AM_DIR ? DT_DIR : DT_REG;
    return &d->e;
}
int card_closedir(DIR *dir) { struct dir *d = (struct dir *)(void *)dir; const int r = no(dk_closedir(&d->d)); free(d); return r; }

/* ---- from the Mac onto it ---- */
_Atomic bool mac_card_stop;
bool mac_card_put(const char *from, const char *to)     /* folders are made as needed */
{
    char dir[300];
    for (const char *s = to + strlen(BOARD_SD_ROOT) + 1; (s = strchr(s, '/')); s++) { snprintf(dir, sizeof dir, "%.*s", (int)(s - to), to); card_mkdir(dir, 0777); }
    FILE *a = fopen(from, "rb"), *b = a ? card_fopen(to, "wb") : NULL;
    const size_t cap = 65536;
    char *buf = malloc(cap);
    bool ok = b && buf;
    for (size_t n; ok && (n = fread(buf, 1, cap, a));) ok = fwrite(buf, 1, n, b) == n && !mac_card_stop;
    if (ok && ferror(a)) ok = false;
    if (b && fclose(b)) ok = false;
    if (b && !ok) card_remove(to);
    if (a) fclose(a);
    free(buf);
    return ok;
}
