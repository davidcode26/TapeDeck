/* A recording of over 60 hours (4.5 GB), on the patched ESP-IDF FatFs and a card image formatted by macOS:
 * written, cut off by a power failure, repaired, played and sought. bigfile.sh runs it on exFAT and FAT32. */
#include "ff.h"
#include "diskio.h"
#include "audiofiles/bigfile.h"
#include "audiofiles/media_read.h"
#include "audiofiles/ogg_opus_writer.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

PARTITION VolToPart[FF_VOLUMES] = { {0, 0}, {1, 0} };
static int s_fd;
static LBA_t s_sectors;
static unsigned long s_reads, s_read_sectors;
DSTATUS ff_disk_initialize(BYTE d) { (void)d; return 0; }
DSTATUS ff_disk_status(BYTE d) { (void)d; return 0; }
DRESULT ff_disk_read(BYTE d, BYTE *b, LBA_t s, UINT n)
{ (void)d; s_reads++; s_read_sectors += n; return pread(s_fd, b, n * 512u, (off_t)s * 512) == (ssize_t)(n * 512u) ? RES_OK : RES_ERROR; }
DRESULT ff_disk_write(BYTE d, const BYTE *b, LBA_t s, UINT n)
{ (void)d; return pwrite(s_fd, b, n * 512u, (off_t)s * 512) == (ssize_t)(n * 512u) ? RES_OK : RES_ERROR; }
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
DWORD get_fattime(void) { return (DWORD)(2026 - 1980) << 25 | 12u << 21 | 22u << 16; }

#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

/* packet n: 400 bytes (160 kbps) that say which one they are */
enum { LEN = 400 };
static void packet(uint8_t *p, uint32_t n) { memset(p, (int)(n * 31), LEN); p[0] = 0xfc; memcpy(p + 1, &n, 4); }
static uint32_t number(const uint8_t *p) { uint32_t n; memcpy(&n, p + 1, 4); return n; }

static void cost(const char *what) { printf("%s: %lu reads, %.1f MB\n", what, s_reads, s_read_sectors * 512 / 1e6); s_reads = s_read_sectors = 0; }

static void check_play(const char *path, uint32_t packets, bool repaired)
{
    media_info_t mi;
    s_reads = s_read_sectors = 0;
    media_reader_t *r = mr_open(path, &mi);
    CHECK(r);
    cost("open");
    CHECK(!strcmp(mi.title, repaired ? "Repaired" : "Finished"));
    uint32_t ms = (uint32_t)((uint64_t)packets * 20);
    CHECK(mi.duration_ms <= ms && mi.duration_ms + 7 >= ms);
    printf("plays as %u h %02u min\n", mi.duration_ms / 3600000, mi.duration_ms / 60000 % 60);
    uint8_t buf[2000], want[LEN];
    size_t len;
    uint32_t n;
    const double at[] = { 0, 0.0001, 0.3, 0.47, 0.5, 0.93, 0.99999, 0.2 };
    for (size_t i = 0; i < sizeof at / sizeof *at; i++) {
        uint32_t t = (uint32_t)(at[i] * ms);
        CHECK(mr_seek_ms(r, t) == 0);
        CHECK(mr_read(r, buf, sizeof buf, &len, &n) == 1 && len == LEN);
        uint32_t k = number(buf);
        /* lands 80 ms early (decoder pre-roll) plus at most one 4 KB page, and knows where it is */
        CHECK((uint64_t)k * 20 <= t && (uint64_t)k * 20 + 80 + 11 * 20 + 7 >= t);
        /* (the first page is counted without the encoder's 312-sample lead-in until it ends) */
        CHECK(mr_raw_samples(r) == (uint64_t)(k + 1) * 960 + (k < 12 ? 0 : 312));
        for (int j = 0; j < 30 && k + 1 < packets; j++) {
            packet(want, k);
            CHECK(!memcmp(buf, want, LEN));
            if (mr_read(r, buf, sizeof buf, &len, &n) != 1) { CHECK(k + 1 == packets); break; }
            CHECK(number(buf) == k + 1);
            k++;
        }
    }
    cost("8 seeks");
    /* right up to the last packet */
    CHECK(mr_seek_ms(r, ms - 1000) == 0);
    uint32_t last = 0;
    while (mr_read(r, buf, sizeof buf, &len, &n) == 1) last = number(buf);
    CHECK(last == packets - 1);
    mr_close(r);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    s_fd = open(argv[1], O_RDWR);
    CHECK(s_fd >= 0);
    s_sectors = (LBA_t)(lseek(s_fd, 0, SEEK_END) / 512);
    static FATFS fs, fs2;
    CHECK(f_mount(&fs, "0:", 1) == FR_OK);
    bool ex = fs.fs_type == FS_EXFAT;
    printf("%s\n", ex ? "exFAT" : "FAT32");

    rec_tags_t g = { .title = "Unfinished", .artist = "Microphones" };
    oo_writer_t *w = oo_open("/a.opus", 2, 48000, 312, &g, 4096);
    CHECK(w);
    uint8_t p[LEN];
    uint32_t n = 0;
    for (;; n++) {
        if (ex ? n == 11250000 : oo_room(w) < 4u << 20) break;
        packet(p, n);
        CHECK(oo_write_packet(w, p, LEN, 960) == 0);
        if (n % 500 == 499) CHECK(oo_sync(w) == 0);
    }
    if (!ex) {
        /* FAT32: finished in time, just under 4 GB */
        g.title = "Finished";
        CHECK(oo_close(w, &g, (uint64_t)n * 960, NULL) == 0);
    } else {
        /* the power goes: 100 packets after the last sync the card is simply mounted again */
        CHECK(oo_sync(w) == 0);
        for (uint32_t i = 0; i < 100; i++) { packet(p, n + i); CHECK(oo_write_packet(w, p, LEN, 960) == 0); }
    }
    CHECK(f_mount(NULL, "0:", 0) == FR_OK && f_mount(&fs2, "0:", 1) == FR_OK);
    FILINFO fi;
    CHECK(f_stat("0:/a.opus", &fi) == FR_OK);
    printf("%.3f GB\n", fi.fsize / 1e9);
    CHECK(ex ? fi.fsize > 1ull << 32 : fi.fsize > (1ull << 32) - (5u << 20) && fi.fsize < 1ull << 32);
    if (ex) {
        uint32_t dur;
        g.title = "Repaired";
        s_reads = s_read_sectors = 0;
        CHECK(oo_recover("/a.opus", &g, &dur) == 0);
        cost("repair");
        CHECK(dur + 7 >= n * 20u && dur <= n * 20u);
    }
    check_play("/a.opus", n, ex);
    if (ex) {
        /* the file layer itself, across the end of a file this long */
        bf_t *f = bf_open("/a.opus", BF_UPDATE);
        CHECK(f && bf_size(f) > 1ull << 32);
        uint64_t end = bf_size(f);
        CHECK(bf_seek(f, end - 5) == 0 && bf_write(f, "12345678", 8) == 8 && bf_size(f) == end + 3);
        CHECK(bf_seek(f, end - 5) == 0 && bf_read(f, p, 20) == 8 && !memcmp(p, "12345678", 8));
        CHECK(bf_seek(f, 0) == 0 && bf_read(f, p, 4) == 4 && !memcmp(p, "OggS", 4));
        CHECK(bf_truncate(f, end) == 0 && bf_size(f) == end && bf_close(f) == 0);
    }
    CHECK(f_mount(NULL, "0:", 0) == FR_OK);
    printf("test_bigfile OK\n");
    return 0;
}
