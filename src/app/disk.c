#include "app/disk.h"

#ifdef __riscv                                               /* the linker puts these in front of the card driver and FatFs's lock: src/CMakeLists.txt */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "app/gate.h"
#include "app/led.h"
#include "app/psram.h"
#include "board/board.h"
#include "ff.h"
#include "sdmmc_cmd.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TASKS 4
#define FIRST_PRIO 7                                         /* the music, and what is recorded */
static _Atomic int s_first;                              /* so many of those wait for the card */
static TaskHandle_t s_back[TASKS];
static disk_use_t   s_use;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static disk_sum_t   s_sum;                               /* since switching on */

static uint64_t now(void) { return (uint64_t)esp_timer_get_time(); }
static bool in_back(void)
{
    const TaskHandle_t me = xTaskGetCurrentTaskHandle();
    for (int i = 0; i < TASKS; i++) if (s_back[i] == me) return true;
    return false;
}

void disk_back(void)
{
    if (in_back()) return;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < TASKS; i++) if (!s_back[i]) { s_back[i] = xTaskGetCurrentTaskHandle(); break; }
    portEXIT_CRITICAL(&s_mux);
}

/* Slow spells: a memory stick at times takes 160 ms for every read, however small, for 10 to 30 s. Is that after much was written? Their begin and
 * end are in the log, with what was written before, and by whom last */
#define SLOW_US   100000
#define SLOW_RUN  5                                          /* so many slow reads one after another begin a spell, and so many quick ones end it */
#define SECONDS   64
static uint32_t s_out[SECONDS], s_sec;                       /* written in each of the last seconds: bytes; and which second the latest is */
static uint64_t s_wrote, s_since;                            /* when something was written last; the spell's begin, 0: none */
static uint32_t s_slow, s_quick, s_spell;                    /* reads one after another; and in the spell */
static char s_writer[configMAX_TASK_NAME_LEN];
static uint32_t written_in(uint32_t seconds)                 /* s_mux held */
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < seconds && i < SECONDS && i <= s_sec; i++) n += s_out[(s_sec - i) % SECONDS];
    return n;
}
static void seconds_to(uint64_t t)                           /* s_mux held */
{
    const uint32_t is = (uint32_t)(t / 1000000);
    for (int i = 0; i < SECONDS && s_sec < is; i++) s_out[++s_sec % SECONDS] = 0;
    s_sec = is > s_sec ? is : s_sec;
}
static void spells(uint64_t from, uint64_t to, bool write, uint32_t bytes)
{
    uint32_t in10 = 0, in60 = 0, reads = 0, lasted = 0;
    uint64_t ago = 0;
    char who[sizeof s_writer] = "";
    bool begins = false, ends = false;
    portENTER_CRITICAL(&s_mux);
    seconds_to(to);
    if (write) {
        s_out[s_sec % SECONDS] += bytes;
        s_wrote = to;
        strlcpy(s_writer, pcTaskGetName(NULL), sizeof s_writer);
    } else {
        if (to - from >= SLOW_US) { s_slow++; s_quick = 0; } else { s_quick++; s_slow = 0; }
        if (s_since) s_spell++;
        if (!s_since && s_slow == SLOW_RUN) { begins = true; s_since = from; s_spell = SLOW_RUN; }
        else if (s_since && s_quick == SLOW_RUN) { ends = true; lasted = (uint32_t)((to - s_since) / 1000); reads = s_spell; s_since = 0; }
        if (begins) { in10 = written_in(10); in60 = written_in(60); ago = s_wrote ? (to - s_wrote) / 1000 : 0; memcpy(who, s_writer, sizeof who); }
    }
    portEXIT_CRITICAL(&s_mux);
    if (begins && *who) ESP_LOGW("disk", "reads are slow from here on: %u KB written in the last 10 s, %u KB in the last 60 s, the last %u ms ago by \"%s\"", (unsigned)(in10 / 1024), (unsigned)(in60 / 1024), (unsigned)ago, who);
    else if (begins) ESP_LOGW("disk", "reads are slow from here on: nothing was written since the start");
    if (ends) ESP_LOGW("disk", "reads are quick again after %u ms and %u reads", (unsigned)lasted, (unsigned)reads);
}

/* The light of a disk: on from a question to its answer, green for a read and red for a write; where there was both since the last look, red. Most take a thousandth of a second and the LED's own message a good part of that, so
 * who reads doesn't send it: a timer does, and looks again every 30 ms, as long as there is something to see */
#ifdef TAPEDECK_BOARD_COREBOARD1
#define LIT_US 30000
static _Atomic bool s_asking, s_writing, s_looks;             /* s_writing: what is asked is a write */
static _Atomic uint32_t s_asks, s_puts;                       /* how often; and how often to write */
static esp_timer_handle_t s_light;                           /* whoever has set s_looks may touch it */
static void light_look(void *arg)
{
    (void)arg;
    static uint32_t seen, seen_puts;
    const uint32_t n = s_asks, puts = s_puts;
    const bool lit = s_asking || n != seen, red = (s_asking && s_writing) || puts != seen_puts;
    seen = n;
    seen_puts = puts;
    led_want(LED_DISK, !lit ? LED_FREE : red ? LED_DIM_RED : LED_DIM_GREEN);
    if (!lit) {
        s_looks = false;
        if (s_asks == n || atomic_exchange(&s_looks, true)) return;       /* else one came just now, and found it still looking */
    }
    if (esp_timer_start_once(s_light, LIT_US) != ESP_OK) s_looks = false;
}
static void light_asks(bool write)
{
    s_writing = write;
    s_asking = true;
    if (write) s_puts++;                     /* before s_asks: who sees that one sees this one */
    s_asks++;
    if (atomic_exchange(&s_looks, true)) return;
    if (!s_light && esp_timer_create(&(esp_timer_create_args_t){ .callback = light_look, .name = "disk" }, &s_light) != ESP_OK) { s_light = NULL; return; }      /* no light, then */
    if (esp_timer_start_once(s_light, 0) != ESP_OK) s_looks = false;
}
static void light_did(void) { s_asking = false; }
#else
static void light_asks(bool write) { (void)write; }
static void light_did(void) { }
#endif
uint64_t disk_asks(bool write) { light_asks(write); return now(); }
void disk_did(uint64_t from, bool write, uint32_t bytes)
{
    const uint64_t to = now();
    light_did();
    const bool back = in_back();
    spells(from, to, write, bytes);
    portENTER_CRITICAL(&s_mux);
    disk_use_did(&s_use, from, to, back, write, bytes);
    if (write) { s_sum.written += bytes; s_sum.writes++; }
    else { s_sum.read += bytes; s_sum.reads++; }
    portEXIT_CRITICAL(&s_mux);
}

/* FatFs says which sectors are free again when a file goes, and the card may forget what was in them (discard: SD cards say whether they know it).
 * That is only a favor to the card, and everybody waits meanwhile: a card that takes long over it isn't told any more until the next start. */
#define FREE_LONG_US 100000
#define FREE_LONGS   3
static void knows_free(sdmmc_card_t *card)
{
    static bool said;
    if (said) return;
    said = true;
    ESP_LOGI("disk", "the card %s", sdmmc_can_discard(card) == ESP_OK ? "is told which sectors are free again" : "has no discard: it isn't told which sectors are free again");
}
esp_err_t __real_sdmmc_erase_sectors(sdmmc_card_t *card, size_t at, size_t n, sdmmc_erase_arg_t how);
esp_err_t __wrap_sdmmc_erase_sectors(sdmmc_card_t *card, size_t at, size_t n, sdmmc_erase_arg_t how)
{
    static int longs;                                    /* FatFs's lock is held: one at a time */
    if (longs >= FREE_LONGS) return ESP_OK;
    const uint64_t t = disk_asks(true);
    const esp_err_t e = __real_sdmmc_erase_sectors(card, at, n, how);
    const uint64_t took = now() - t;
    disk_did(t, true, 0);
    if (e != ESP_OK) longs = FREE_LONGS;
    else if (took > FREE_LONG_US) longs++;
    if (longs >= FREE_LONGS) ESP_LOGW("disk", "the card isn't told any more which sectors are free: %s, %u ms for %u sectors", esp_err_to_name(e), (unsigned)(took / 1000), (unsigned)n);
    return ESP_OK;                                       /* nobody needs it to have worked */
}
esp_err_t __real_sdmmc_read_sectors(sdmmc_card_t *card, void *dst, size_t at, size_t n);
esp_err_t __wrap_sdmmc_read_sectors(sdmmc_card_t *card, void *dst, size_t at, size_t n)
{
    const uint64_t t = disk_asks(false);
    const esp_err_t e = __real_sdmmc_read_sectors(card, dst, at, n);
    disk_did(t, false, (uint32_t)n * 512);
    knows_free(card);
    return e;
}
esp_err_t __real_sdmmc_write_sectors(sdmmc_card_t *card, const void *src, size_t at, size_t n);
esp_err_t __wrap_sdmmc_write_sectors(sdmmc_card_t *card, const void *src, size_t at, size_t n)
{
    const uint64_t t = disk_asks(true);
    const esp_err_t e = __real_sdmmc_write_sectors(card, src, at, n);
    disk_did(t, true, (uint32_t)n * 512);
    return e;
}
/* Who has the lock, or had it last: for the log, when somebody waited long. FatFs keeps it for all of a step, however many sectors that reads */
#define LONG_US 3000000
static char s_holder[FF_VOLUMES + 1][configMAX_TASK_NAME_LEN];
static uint64_t busy_ms(void) { return (s_use.busy[0] + s_use.busy[1]) / 1000; }
int __real_ff_mutex_take(int vol);
static const gate_lock_t k_lock = { __real_ff_mutex_take, ff_mutex_give };
bool disk_lost(int vol) { return gate_shut(&k_lock, vol, 4); }      /* 10 s each */
/* The screen's task has nothing to do here: lib/lines.h's asks the card for it. If it is here all the same, the log says what for, but not each time */
static TaskHandle_t s_draws;
static uint32_t s_drew;
static void screen_is_here(void)
{
    static uint64_t told;
    if (!s_draws) { if (now() - told > 1000000) { told = now(); s_draws = xTaskGetHandle("taskLVGL"); } return; }
    if (xTaskGetCurrentTaskHandle() != s_draws) return;
    s_drew++;
    if (told && now() - told < 10000000) return;
    told = now();
    char what[72];
    disk_what(what, sizeof what);
    ESP_LOGW("disk", "the SCREEN waits for the card, for the %u. time: %s", (unsigned)s_drew, what);
}
int __wrap_ff_mutex_take(int vol)
{
    screen_is_here();
    const uint64_t t = now();
    /* FreeRTOS hands a mutex to nobody: who gives it back on one core and wants it again at once has it before whoever waited on the
     * other one is awake, over and over. The music waited for a second and more that way. So the others wait until it has had its turn */
    const bool first = uxTaskPriorityGet(NULL) >= FIRST_PRIO;
    if (first) s_first++;
    /* only at a volume's own lock. The system's lock (FF_VOLUMES) is taken by whoever holds a volume's: waiting there for the music, which
     * waits for that volume, was 10 s of silence, until FatFs gave up */
    else while (vol < FF_VOLUMES && s_first) vTaskDelay(1);
    char who[configMAX_TASK_NAME_LEN];
    memcpy(who, s_holder[vol], sizeof who);
    const uint64_t reads = s_sum.reads, writes = s_sum.writes, busy = busy_ms(), read = s_sum.read;
    const int ok = gate_take(&k_lock, vol);
    if (first) s_first--;
    const uint64_t to = now();
    if (to - t > LONG_US) ESP_LOGW("disk", "%s waited %u ms for \"%s\"%s: %u reads (%u KB) and %u writes meanwhile, which took %u ms, \"%s\" was the last", pcTaskGetName(NULL), (unsigned)((to - t) / 1000),
                                   who, ok ? "" : " and gave up", (unsigned)(s_sum.reads - reads), (unsigned)((s_sum.read - read) / 1024), (unsigned)(s_sum.writes - writes), (unsigned)(busy_ms() - busy), s_holder[vol]);
    if (ok) strlcpy(s_holder[vol], pcTaskGetName(NULL), sizeof s_holder[vol]);
    if (to - t > 100 && !in_back()) {
        portENTER_CRITICAL(&s_mux);
        disk_use_waited(&s_use, to, (uint32_t)(to - t));
        portEXIT_CRITICAL(&s_mux);
    }
    return ok;
}

/* Where FatFs looks for room next. A file that is written anew sends it back to where that file was, to use the hole. That holds one cluster; for the
 * next one it reads its table from there on, past all that is stored: 3,638 reads in one go for 17 GB on a stick, with everybody waiting, the music
 * too: 3 s, and up to 40 s on a slow stick. So it goes on where it was. The holes have their turn when it has come to the end */
static FATFS *s_fs;                                      /* the card's, or the stick's */
/* Files that are open: FatFs keeps no names, and the log wants them */
#define OPEN 40
static struct { FIL *f; uint64_t at; FSIZE_t had; char path[72]; } s_open[OPEN] IN_PSRAM;
/* The file that the calling task is at, for the log: what is read so slowly? */
static _Thread_local FIL *s_mine;
void disk_what(char *out, size_t cap)
{
    FIL *f = s_mine;
    strlcpy(out, f ? "a file" : "a folder or its tables", cap);
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; f && i < OPEN; i++) if (s_open[i].f == f) { strlcpy(out, s_open[i].path, cap); break; }
    portEXIT_CRITICAL(&s_mux);
}
#define WRAPPED(ret, name, args, pass) ret __real_##name args; ret __wrap_##name args { FIL *const was = s_mine; s_mine = f; const ret r = __real_##name pass; s_mine = was; return r; }
WRAPPED(FRESULT, f_read, (FIL *f, void *to, UINT n, UINT *did), (f, to, n, did))
WRAPPED(FRESULT, f_write, (FIL *f, const void *of, UINT n, UINT *did), (f, of, n, did))
WRAPPED(FRESULT, f_lseek, (FIL *f, FSIZE_t at), (f, at))
WRAPPED(FRESULT, f_sync, (FIL *f), (f))
static void opened(FIL *f, const char *path)
{
    const size_t n = strlen(path), cut = n < sizeof s_open->path ? 0 : n - sizeof s_open->path + 1;      /* the end of a long one */
    const uint64_t t = now();
    portENTER_CRITICAL(&s_mux);
    int at = -1;
    for (int i = 0; i < OPEN && at < 0; i++) if (s_open[i].f == f) at = i;
    for (int i = 0; i < OPEN && at < 0; i++) if (!s_open[i].f) at = i;
    if (at >= 0) { s_open[at].f = f; s_open[at].at = t; s_open[at].had = f_size(f); strlcpy(s_open[at].path, path + cut, sizeof s_open->path); }
    portEXIT_CRITICAL(&s_mux);
}
FRESULT __real_f_close(FIL *f);
FRESULT __wrap_f_close(FIL *f)
{
    const bool wrote = f->flag & FA_WRITE;
    char path[sizeof s_open->path] = "a file";
    const uint64_t t = now();
    const FSIZE_t size = f_size(f);
    FSIZE_t had = size;
    uint64_t at = t;
    portENTER_CRITICAL(&s_mux);                              /* before it is closed: after that another one may be opened at the same place */
    for (int i = 0; i < OPEN; i++) if (s_open[i].f == f) { memcpy(path, s_open[i].path, sizeof path); had = s_open[i].had; at = s_open[i].at; s_open[i].f = NULL; }
    portEXIT_CRITICAL(&s_mux);
    const FRESULT r = __real_f_close(f);
    if (wrote) ESP_LOGI("disk", "\"%s\" closed %s in %u ms%s: %u KB, %u KB when it was opened %u ms before", pcTaskGetName(NULL), path, (unsigned)((now() - t) / 1000), r == FR_OK ? "" : ", FAILED",
             (unsigned)(size / 1024), (unsigned)(had / 1024), (unsigned)((t - at) / 1000));
    return r;
}
FRESULT __real_f_open(FIL *f, const TCHAR *path, BYTE mode);
FRESULT __wrap_f_open(FIL *f, const TCHAR *path, BYTE mode)
{
    FATFS *fs = s_fs;
    const WORD id = fs ? fs->id : 0;
    const DWORD at = fs ? fs->last_clst : 0;
    const FRESULT r = __real_f_open(f, path, mode);
    if (r != FR_OK) return r;
    if (mode & FA_CREATE_ALWAYS && f->obj.fs == fs && fs->id == id && at >= 2 && at < fs->n_fatent) fs->last_clst = at;
    s_fs = f->obj.fs;
    /* who writes to which file; one without a size is new, or is written anew */
    opened(f, path);
    if (mode & FA_WRITE) ESP_LOGI("disk", "\"%s\" opens %s to write: %s, %u KB", pcTaskGetName(NULL), path, f_size(f) ? "it is there" : "new or anew", (unsigned)(f_size(f) / 1024));
    return r;
}

FRESULT __real_f_open_spot(FIL *f, const TCHAR *drive, const FF_SPOT *spot);
FRESULT __wrap_f_open_spot(FIL *f, const TCHAR *drive, const FF_SPOT *spot)      /* a song, by its place: its name isn't known here */
{
    const FRESULT r = __real_f_open_spot(f, drive, spot);
    char name[40];
    snprintf(name, sizeof name, "a song at cluster %lu", (unsigned long)spot->sclust);
    if (r == FR_OK) opened(f, name);
    return r;
}

bool disk_free(void)
{
    portENTER_CRITICAL(&s_mux);
    const bool ok = disk_use_free(&s_use, now());
    portEXIT_CRITICAL(&s_mux);
    return ok;
}
bool disk_now(disk_use_now_t *out)
{
    portENTER_CRITICAL(&s_mux);
    disk_use_now(&s_use, now(), out);
    portEXIT_CRITICAL(&s_mux);
    return true;
}
void disk_log(void)
{
    disk_use_now_t n;
    disk_now(&n);
    ESP_LOGI("disk", "card busy %u %% in front (%u KB/s), %u %% in the background (%u KB/s); longest read %u ms, write %u ms, wait in front %u ms",
             n.front, (unsigned)n.front_kb, n.back, (unsigned)n.back_kb, (unsigned)n.read_most, (unsigned)n.write_most, (unsigned)n.waited_most);
}
void disk_sum(disk_sum_t *out)
{
    portENTER_CRITICAL(&s_mux);
    *out = s_sum;
    portEXIT_CRITICAL(&s_mux);
}
#else
void disk_back(void) { }
void disk_sum(disk_sum_t *out) { *out = (disk_sum_t){ 0 }; }
void disk_what(char *out, size_t cap) { if (cap) *out = 0; }
bool disk_free(void) { return true; }
uint64_t disk_asks(bool write) { (void)write; return 0; }
bool disk_now(disk_use_now_t *out) { (void)out; return false; }
void disk_log(void) { }
#endif
