/* Whole cards copied, block by block, with plain files as the cards: sh mac/drive/test.sh. No drive is touched. */
#include "chip.h"
#include "card.h"
#include "mac.h"
#include "ff.h"
#include "app/app_events.h"
#include "board/board.h"
#include <fcntl.h>
#undef fopen
#undef stat
#undef access
#undef rename
#undef remove
#undef mkdir
#undef fstat
#undef ftruncate
#undef fsync
#undef truncate
static int s_bad, s_told, s_closed;
#define OK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); s_bad++; } } while (0)
static mac_job_t s_job; static int s_gb; static const char *s_drive; static uint32_t s_ss = 512; static bool s_was_gone, s_no_drive; static char s_said[80];
mac_job_t mac_card_job(int *gb) { *gb = s_gb; const mac_job_t j = s_job; s_job = CARD_FILE; return j; }
int mac_card_drive(mac_job_t j, uint64_t *size, uint32_t *ss) { (void)j; if (!s_drive) return -1; int fd = open(s_drive, O_RDWR); struct stat st; fstat(fd, &st); *size = (uint64_t)st.st_size; *ss = s_ss; return fd; }
static int s_erased; void mac_card_erased(void) { s_erased++; }
void mac_card_no_drive(void) { s_no_drive = true; }
void mac_tell(const char *w, const char *m) { (void)m; s_told++; snprintf(s_said, sizeof s_said, "%s", w); }
static double s_most; void mac_progress(const char *w, double p) { (void)w; if (p > s_most) s_most = p; }
static uint64_t s_room = 1ull << 40; uint64_t mac_room(void) { return s_room; }
bool mac_drive_flush(void) { return true; }
void mac_drive_close(void) { s_closed++; }
void mac_drive_gone(void) { s_was_gone = true; }
void mac_card_in_use(void) { }
bool mac_folder_path(char *o, size_t n, bool next) { (void)o; (void)n; (void)next; return false; }      /* mac/folder_test has that */
bool mac_folder_keep(void) { return false; }
bool mac_folder_kept(void) { return false; }
bool mac_folder_again(const char *d) { (void)d; return false; }
void mac_folder_watch(const char *d) { (void)d; }
void mac_first_songs(void) { }
bool mac_card_trash(const char *f) { return !rename(f, "trash.img"); }
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { (void)id; (void)d; (void)n; return ESP_OK; }

static uint8_t at(uint32_t seed, size_t i) { return (uint8_t)((i * 2654435761u + seed) >> 13); }
static void put(const char *name, uint32_t seed, size_t n)
{
    char p[100];
    snprintf(p, sizeof p, BOARD_SD_ROOT "/TapeDeck/%s", name);
    card_mkdir(BOARD_SD_ROOT "/TapeDeck", 0777);
    FILE *f = card_fopen(p, "wb");
    OK(f);
    if (!f) return;
    for (size_t i = 0; i < n; i++) putc(at(seed, i), f);
    OK(!fclose(f));
}
static bool has(const char *name, uint32_t seed, size_t n)
{
    char p[100];
    snprintf(p, sizeof p, BOARD_SD_ROOT "/TapeDeck/%s", name);
    FILE *f = card_fopen(p, "rb");
    if (!f) return false;
    bool ok = true;
    for (size_t i = 0; i < n && ok; i++) ok = getc(f) == at(seed, i);
    ok = ok && getc(f) == EOF;
    fclose(f);
    return ok;
}
static void blank(const char *f, uint64_t size, bool dirt)
{
    int fd = open(f, O_RDWR | O_CREAT | O_TRUNC, 0644);
    static uint8_t b[1 << 20];
    memset(b, 0xE5, sizeof b);
    for (int i = 0; dirt && i < 100; i++) pwrite(fd, b, sizeof b, (off_t)i << 20);         /* what was on it before */
    ftruncate(fd, (off_t)size);
    close(fd);
}
static void le(uint8_t *p, uint64_t v, int n) { for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> 8 * i); }
int main(int argc, char **argv)
{
    const int step = argc > 1 ? atoi(argv[1]) : 0, gb = argc > 2 ? atoi(argv[2]) : 64;
    struct stat st;
    uint64_t all, room;
    switch (step) {
    case 1:                                             /* a card with files, one deleted, and out */
        s_job = CARD_FORMAT; s_gb = gb;
        OK(board_sd_mount() == ESP_OK);
        put("a.flac", 1, 5000000); put("gone.flac", 2, 3000000); put("b.flac", 3, 7654321);
        OK(!card_remove(BOARD_SD_ROOT "/TapeDeck/gone.flac")); put("c.flac", 4, 6000001);
        OK(board_sd_sleep(true));
        break;
    case 2:
        stat("Tape Deck Card.img", &st);
        blank("real.img", (uint64_t)st.st_size + 1000 * 512, true);
        s_job = CARD_OUT; s_drive = "real.img";
        OK(board_sd_mount() == ESP_OK && s_told == 1 && !strcmp(s_said, "The card is ready") && s_closed == 1);
        OK(s_most > 0.99 && s_most < 1.01);
        OK(has("a.flac", 1, 5000000) && !mac_card_live());
        break;
    case 3:                                             /* used live, and more put on it */
        s_job = CARD_LIVE; s_drive = "real.img";
        OK(board_sd_mount() == ESP_OK && mac_card_live() && !s_told);
        OK(has("a.flac", 1, 5000000) && has("b.flac", 3, 7654321) && has("c.flac", 4, 6000001) && !has("gone.flac", 2, 3000000));
        put("live.flac", 5, 4000000);
        OK(board_sd_sleep(true) && board_sd_sleep(false) && board_sd_space(&all, &room));
        mac_card_end();
        OK(s_closed == 1 && !has("a.flac", 1, 5000000) && !s_was_gone);
        break;
    case 4:                                             /* the deck's own is as it was; then the other in its place */
        s_job = CARD_IN; s_drive = "real.img";
        s_room = 1000;
        OK(board_sd_mount() == ESP_OK && !strcmp(s_said, "There isn't enough room on this Mac") && has("c.flac", 4, 6000001) && !has("live.flac", 5, 4000000));
        break;
    case 5:
        s_job = CARD_IN; s_drive = "real.img";
        OK(board_sd_mount() == ESP_OK && !s_told && has("live.flac", 5, 4000000) && has("a.flac", 1, 5000000) && s_closed == 1);
        put("after.flac", 6, 100000);
        OK(!stat("Tape Deck Card.img", &st) && st.st_blocks * 512ll < 60000000 && !stat("trash.img", &st) && access("Tape Deck Card.new", F_OK));
        break;
    case 6:                                             /* too small, no such thing, not a deck's, no FAT: nothing changes */
        blank("small.img", 1000000000, false);
        s_job = CARD_OUT; s_drive = "small.img";
        OK(board_sd_mount() == ESP_OK && !strcmp(s_said, "That card is too small") && has("after.flac", 6, 100000));
        break;
    case 7:
        s_job = CARD_IN; s_drive = "small.img";
        OK(board_sd_mount() == ESP_OK && !strcmp(s_said, "There is no FAT32 or exFAT on it") && has("after.flac", 6, 100000));
        break;
    case 8:
        s_job = CARD_LIVE; s_drive = "small.img";
        OK(board_sd_mount() == ESP_OK && s_no_drive && s_closed == 1 && !mac_card_live() && has("after.flac", 6, 100000));
        break;
    case 9: {                                           /* a drive with a GPT: its songs' part starts 200 MB in */
        static uint8_t b[512], v[1 << 20];
        int img = open("Tape Deck Card.img", O_RDONLY), to = open("gpt.img", O_RDWR | O_CREAT | O_TRUNC, 0644);
        pread(img, b, 512, 0);
        const uint64_t from = (uint64_t)b[454] | b[455] << 8 | b[456] << 16 | (uint64_t)b[457] << 24, base = 409640;
        fstat(img, &st);
        for (off_t o = 0; o < 100 << 20; o += sizeof v) { pread(img, v, sizeof v, (off_t)from * 512 + o); pwrite(to, v, sizeof v, (off_t)base * 512 + o); }
        const uint64_t sectors = (uint64_t)st.st_size / 512 - from;
        ftruncate(to, (off_t)(base + sectors + 40) * 512);
        memset(b, 0, 512); b[450] = 0xEE; le(b + 454, 1, 4); le(b + 458, base + sectors + 39, 4); b[510] = 0x55; b[511] = 0xAA; pwrite(to, b, 512, 0);
        memset(b, 0, 512); memcpy(b, "EFI PART", 8); le(b + 72, 2, 8); le(b + 80, 128, 4); le(b + 84, 128, 4); pwrite(to, b, 512, 512);
        memset(b, 0, 512); le(b, 0xC12A7328, 4); le(b + 32, 40, 8); le(b + 40, 409639, 8); le(b + 128, 0xEBD0A0A2, 4); le(b + 160, base, 8); le(b + 168, base + sectors - 1, 8); pwrite(to, b, 512, 1024);
        close(img); close(to);
        s_job = CARD_LIVE; s_drive = "gpt.img";
        OK(board_sd_mount() == ESP_OK && mac_card_live() && has("live.flac", 5, 4000000) && has("b.flac", 3, 7654321));
        put("gpt.flac", 7, 2000000);
        OK(has("gpt.flac", 7, 2000000));
        mac_card_gone();                                /* pulled out */
        OK(s_was_gone && !has("gpt.flac", 7, 2000000) && !card_fopen(BOARD_SD_ROOT "/TapeDeck/x", "wb"));
        mac_card_end();
        break;
    }
    case 10: s_job = CARD_IN; s_drive = "gpt.img"; OK(board_sd_mount() == ESP_OK && !s_told && has("gpt.flac", 7, 2000000) && has("a.flac", 1, 5000000)); put("last.flac", 8, 900000); break;
    case 11: OK(board_sd_mount() == ESP_OK && has("last.flac", 8, 900000) && has("gpt.flac", 7, 2000000)); break;
    case 12: s_job = CARD_LIVE; OK(board_sd_mount() == ESP_OK && s_no_drive && has("last.flac", 8, 900000)); break;           /* no drive, or no password */
    case 13:                                            /* the drive with the GPT, formatted while the deck uses it: the other kind than the card's */
    case 14: {
        const bool fat = (gb > 32) == (step == 13);
        static uint8_t b[512]; static const uint8_t none[512];
        s_job = CARD_ERASE; s_gb = fat ? 32 : 64; s_drive = "gpt.img";
        OK(board_sd_mount() == ESP_OK && mac_card_live() && !s_told && s_erased == 1 && !has("gpt.flac", 7, 2000000));
        put("again.flac", 9, 700000); OK(board_sd_sleep(true)); mac_card_end();
        int f = open("gpt.img", O_RDONLY); fstat(f, &st);
        OK(pread(f, b, 512, 0) == 512 && b[510] == 0x55 && b[450] == (fat ? 0x0C : 0x07));
        OK(pread(f, b, 512, 512) == 512 && !memcmp(b, none, 512) && pread(f, b, 512, st.st_size - 512) == 512 && !memcmp(b, none, 512));
        close(f);
        break;
    }
    case 15: s_job = CARD_LIVE; s_drive = "gpt.img"; OK(board_sd_mount() == ESP_OK && mac_card_live() && !s_erased && has("again.flac", 9, 700000)); mac_card_end(); break;
    case 16:                                            /* over 2 TB: told, untouched */
        truncate("gpt.img", 3000000000000ll);
        s_job = CARD_ERASE; s_gb = 64; s_drive = "gpt.img"; OK(board_sd_mount() == ESP_OK && s_told == 1 && !s_erased && mac_card_live() && has("again.flac", 9, 700000)); mac_card_end(); break;
    }
    return s_bad != 0;
}
