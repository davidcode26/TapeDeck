/* The deck's card is an ordinary folder of the Mac: folder.c, and folder.m for which one. Here are the C library's file calls,
 * which on the board ESP-IDF leads to FatFs. */
#define CARD_C
#include "chip.h"
#include "card.h"
#include "mac.h"
#include "board/board.h"
#include "ff.h"
#include "folder.h"
#include <errno.h>
#include <fcntl.h>

#define OWN "folder"                                    /* in the app's private one: all but the music and the tapes */
static bool s_in, s_folder;

esp_err_t board_sd_mount(void)
{
    if (s_in) return ESP_OK;
    if (!s_folder) {
        /* stays open: ours until the app quits. The one from before may still be quitting */
        int fd = -1;
        for (int i = 0; i < 100 && (fd = open("drive.lock", O_RDWR | O_CREAT | O_EXLOCK | O_NONBLOCK, 0644)) < 0 && errno == EWOULDBLOCK; i++) usleep(100000);
        if (fd < 0) { ESP_LOGE("card", "another Tape Deck has the folder"); mac_card_in_use(); return ESP_FAIL; }
        char dir[1024];
        bool fresh;
        while (mac_folder_path(dir, sizeof dir, &fresh) && !(s_folder = folder_use(dir, OWN)))
            if (!mac_folder_again(dir)) break;
        if (!s_folder) { close(fd); return ESP_FAIL; }
        mac_folder_watch(dir);
        s_in = true;
        if (fresh) mac_first_songs();
    }
    s_in = true;
    return ESP_OK;
}
bool board_sd_sleep(bool on) { s_in = !on; return true; }
bool board_sd_space(uint64_t *total, uint64_t *free_bytes) { return s_in && folder_space(total, free_bytes); }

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
#define AT 400                                           /* a path of the library (lib/library.h: LIB_PATH_MAX) as the card has it */
static const char *at(char *o, const char *p)           /* o: AT */
{
    const size_t n = strlen(BOARD_SD_ROOT);
    snprintf(o, AT, "0:%s", !strncmp(p, BOARD_SD_ROOT, n) ? p + n : "/not on the card");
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
    char p[AT];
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
    char p[AT];
    FIL *f = calloc(1, sizeof *f);
    int r = no(dk_open(f, at(p, path), FA_READ | FA_WRITE));
    if (!r) { r = cut(f, n); if (no(dk_close(f))) r = -1; }
    free(f);
    return r;
}
int card_stat(const char *path, struct stat *st)
{
    char p[AT];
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
int card_mkdir(const char *path, mode_t mode) { (void)mode; char p[AT]; return no(dk_mkdir(at(p, path))); }
int card_remove(const char *path) { char p[AT]; return no(dk_unlink(at(p, path))); }
int card_rename(const char *from, const char *to) { char p[AT], q[AT]; return no(dk_rename(at(p, from), at(q, to))); }

struct dir { FF_DIR d; struct dirent e; };
DIR *card_opendir(const char *path)
{
    char p[AT];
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
    char dir[AT];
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
