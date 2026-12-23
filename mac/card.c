/* The SD card: one big file, "Tape Deck Card.img", that takes only as much room on the disk as is on the card. The firmware's
 * own FatFs works on it, with FAT32 up to 32 GB and exFAT above, as cards are sold; macOS isn't asked to mount anything. It has a partition table like any card, so while the
 * app is closed a double click in the Finder mounts it. Both at once would ruin it: whoever has it open keeps the other out. */
#define CARD_C
#include "chip.h"
#include "card.h"
#include "mac.h"
#include "board/board.h"
#include "diskio.h"
#include "ff.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>

#define IMAGE  "Tape Deck Card.img"
#define SECTOR 512
#define GB     (1000ull * 1000 * 1000)

/* ---- the disk under FatFs ---- */
static int s_img = -1;
static uint64_t s_size;                                 /* of the card, in bytes: that of the file */
PARTITION VolToPart[FF_VOLUMES] = { { 0, 0 }, { 1, 0 } };
DSTATUS disk_status(BYTE d) { return d || s_img < 0 ? STA_NOINIT : 0; }
DSTATUS disk_initialize(BYTE d) { return disk_status(d); }
DRESULT disk_read(BYTE d, BYTE *b, LBA_t at, UINT n)
{
    (void)d;
    return pread(s_img, b, (size_t)n * SECTOR, (off_t)at * SECTOR) == (ssize_t)n * SECTOR ? RES_OK : RES_ERROR;
}
DRESULT disk_write(BYTE d, const BYTE *b, LBA_t at, UINT n)
{
    (void)d;
    return pwrite(s_img, b, (size_t)n * SECTOR, (off_t)at * SECTOR) == (ssize_t)n * SECTOR ? RES_OK : RES_ERROR;
}
DRESULT disk_ioctl(BYTE d, BYTE cmd, void *arg)
{
    (void)d;
    switch (cmd) {
    case CTRL_SYNC:        return fsync(s_img) ? RES_ERROR : RES_OK;
    case GET_SECTOR_COUNT: *(LBA_t *)arg = (LBA_t)(s_size / SECTOR); return RES_OK;
    case GET_SECTOR_SIZE:  *(WORD *)arg = SECTOR; return RES_OK;
    case GET_BLOCK_SIZE:   *(DWORD *)arg = 1; return RES_OK;
    case CTRL_TRIM: {                                   /* deleted: its room goes back to the Mac. Whole 4 KB blocks only */
        const LBA_t *r = arg;
        off_t a = ((off_t)r[0] * SECTOR + 4095) & ~4095ll, e = ((off_t)r[1] + 1) * SECTOR & ~4095ll;
        if (e > a) fcntl(s_img, F_PUNCHHOLE, &(struct fpunchhole){ .fp_offset = a, .fp_length = e - a });
        return RES_OK;
    }
    default: return RES_PARERR;
    }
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

int mac_card_gb(void) { return (int)((s_size + GB / 2) / GB); }
static bool format(int gb)
{
    static BYTE work[65536];
    s_size = gb * GB / SECTOR * SECTOR;
    if (ftruncate(s_img, (off_t)s_size)) return false;
    return f_mkfs("0:", &(MKFS_PARM){ .fmt = gb > 32 ? FM_EXFAT : FM_FAT32 }, work, sizeof work) == FR_OK;
}
/* 0 and the file is ours */
static int take(void)
{
    s_img = open(IMAGE, O_RDWR | O_CREAT | O_EXLOCK | O_NONBLOCK, 0644);
    return s_img < 0 ? errno : 0;
}
esp_err_t board_sd_mount(void)
{
    if (s_in) return ESP_OK;
    bool fresh = false, asked = false;
    if (s_img < 0) {
        const int gb = mac_card_wanted();               /* the menu has asked for another one, and started the app anew */
        asked = gb > 0;
        int e = take();
        for (int i = 0; gb && e == EWOULDBLOCK && i < 100; i++) { usleep(100000); e = take(); }         /* the one before is still quitting */
        struct stat st;
        if (!e && gb && !fstat(s_img, &st) && st.st_size) {
            if (!mac_card_trash(IMAGE)) ESP_LOGE("card", "the old card can't go to the Trash: it stays");
            else { close(s_img); e = take(); }
        }
        if (e) {
            ESP_LOGE("card", "%s: %s", IMAGE, strerror(e));
            if (e == EWOULDBLOCK || e == EBUSY) mac_card_in_use();
            return ESP_FAIL;
        }
        fresh = !fstat(s_img, &st) && !st.st_size;
        s_size = (uint64_t)st.st_size;
        if (fresh && !format(gb ? gb : 64)) { ESP_LOGE("card", "can't format"); ftruncate(s_img, 0); close(s_img); s_img = -1; return ESP_FAIL; }
    }
    const FRESULT r = f_mount(&s_fs, "0:", 1);
    if (r != FR_OK) { ESP_LOGE("card", "FatFs can't read it: %d", r); f_mount(NULL, "0:", 0); return ESP_FAIL; }
    s_in = true;
    if (fresh) { f_setlabel("0:TAPE DECK"); if (!asked) mac_first_songs(); }
    return ESP_OK;
}
bool board_sd_sleep(bool on)                            /* the file stays ours */
{
    if (!on) return board_sd_mount() == ESP_OK;
    if (s_in && f_mount(NULL, "0:", 0) != FR_OK) return false;
    s_in = false;
    return true;
}
bool board_sd_space(uint64_t *total, uint64_t *free_bytes)
{
    FATFS *fs;
    DWORD n;
    if (!s_in || f_getfree("0:", &n, &fs) != FR_OK) return false;
    *total = (uint64_t)(fs->n_fatent - 2) * fs->csize * SECTOR;
    *free_bytes = (uint64_t)n * fs->csize * SECTOR;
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

static int on_read(void *a, char *b, int n) { UINT k; return no(f_read(&((struct file *)a)->f, b, (UINT)n, &k)) ? -1 : (int)k; }
static int on_write(void *a, const char *b, int n)
{
    struct file *f = a;
    UINT k;
    if (f->append && no(f_lseek(&f->f, f_size(&f->f)))) return -1;
    if (no(f_write(&f->f, b, (UINT)n, &k))) return -1;
    if (!k && n) { errno = ENOSPC; return -1; }
    return (int)k;
}
static fpos_t on_seek(void *a, fpos_t to, int from)
{
    FIL *f = &((struct file *)a)->f;
    to += from == SEEK_CUR ? (fpos_t)f_tell(f) : from == SEEK_END ? (fpos_t)f_size(f) : 0;
    if (to < 0) { errno = EINVAL; return -1; }
    return no(f_lseek(f, (FSIZE_t)to)) ? -1 : (fpos_t)f_tell(f);
}
static int on_close(void *a)
{
    struct file *f = a;
    const int r = no(f_close(&f->f));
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
    FRESULT r = f_open(&f->f, at(p, path), how);
    if (r == FR_OK && f->append) r = f_lseek(&f->f, f_size(&f->f));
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
int card_fsync(int fd) { FIL *f = of(fd); return f ? no(f_sync(f)) : -1; }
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
    FRESULT r = f_lseek(f, (FSIZE_t)n);
    if (r == FR_OK) r = f_truncate(f);
    if (r == FR_OK && was < (FSIZE_t)n) r = f_lseek(f, was);
    return no(r);
}
int card_ftruncate(int fd, off_t n) { FIL *f = of(fd); return f ? cut(f, n) : -1; }
int card_truncate(const char *path, off_t n)
{
    char p[300];
    FIL *f = calloc(1, sizeof *f);
    int r = no(f_open(f, at(p, path), FA_READ | FA_WRITE));
    if (!r) { r = cut(f, n); if (no(f_close(f))) r = -1; }
    free(f);
    return r;
}
int card_stat(const char *path, struct stat *st)
{
    char p[300];
    FILINFO i = { .fattrib = AM_DIR };
    at(p, path);
    if (p[2] && strcmp(p, "0:/") && no(f_stat(p, &i))) return -1;
    memset(st, 0, sizeof *st);
    st->st_size = (off_t)i.fsize;
    st->st_mode = (i.fattrib & AM_DIR ? S_IFDIR : S_IFREG) | 0777;
    struct tm t = { .tm_mday = i.fdate & 31, .tm_mon = (i.fdate >> 5 & 15) - 1, .tm_year = (i.fdate >> 9) + 80, .tm_hour = i.ftime >> 11, .tm_min = i.ftime >> 5 & 63, .tm_sec = (i.ftime & 31) * 2 };
    st->st_mtime = timegm(&t);
    return 0;
}
int card_access(const char *path, int how) { (void)how; struct stat st; return card_stat(path, &st); }
int card_mkdir(const char *path, mode_t mode) { (void)mode; char p[300]; return no(f_mkdir(at(p, path))); }
int card_remove(const char *path) { char p[300]; return no(f_unlink(at(p, path))); }
int card_rename(const char *from, const char *to) { char p[300], q[300]; return no(f_rename(at(p, from), at(q, to))); }

struct dir { FF_DIR d; struct dirent e; };
DIR *card_opendir(const char *path)
{
    char p[300];
    struct dir *d = calloc(1, sizeof *d);
    if (no(f_opendir(&d->d, at(p, path)))) { free(d); return NULL; }
    return (DIR *)(void *)d;
}
struct dirent *card_readdir(DIR *dir)
{
    struct dir *d = (struct dir *)(void *)dir;
    FILINFO i;
    if (no(f_readdir(&d->d, &i)) || !i.fname[0]) return NULL;
    snprintf(d->e.d_name, sizeof d->e.d_name, "%s", i.fname);
    d->e.d_type = i.fattrib & AM_DIR ? DT_DIR : DT_REG;
    return &d->e;
}
int card_closedir(DIR *dir) { struct dir *d = (struct dir *)(void *)dir; const int r = no(f_closedir(&d->d)); free(d); return r; }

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
