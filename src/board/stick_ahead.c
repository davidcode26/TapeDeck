#include "board/stick_ahead.h"
#include <stdbool.h>
#include <string.h>
#include "esp_heap_caps.h"

#define SECTOR   512u
#define BLOCK    128u                    /* sectors: 64 KB, at a multiple of it */
#define BLOCKS   8                       /* that are kept: a song that plays, a scan, a search, the folders, the table of files */
#define NONE     UINT32_MAX

static uint8_t *s_mem[BLOCKS];
static uint32_t s_at[BLOCKS], s_used[BLOCKS], s_clock;      /* its first sector; when it was of use last */
static uint32_t s_sectors;                                   /* 0: there is no stick, or none that this is for */
static uint32_t s_reads, s_asked;

void ahead_stop(void)
{
    s_sectors = 0;
    for (int i = 0; i < BLOCKS; i++) s_at[i] = NONE;
}

void ahead_start(uint32_t sectors, uint32_t size)
{
    ahead_stop();
    if (size != SECTOR) return;
    for (int i = 0; i < BLOCKS; i++)
        if (!s_mem[i] && !(s_mem[i] = heap_caps_malloc(BLOCK * SECTOR, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))) return;
    s_sectors = sectors;
}

void ahead_sum(uint32_t *reads, uint32_t *asked) { *reads = s_reads; *asked = s_asked; }

static uint8_t *kept(uint32_t block)
{
    for (int i = 0; i < BLOCKS; i++) if (s_at[i] == block) { s_used[i] = ++s_clock; return s_mem[i]; }
    return NULL;
}

static uint8_t *fetch(ahead_read_t ask, void *dev, uint32_t block)       /* in place of a free one, or else of the one that was of no use for the longest time */
{
    int to = 0;
    for (int i = 0; i < BLOCKS; i++) {
        if (s_at[i] == NONE) { to = i; break; }
        if (s_used[i] < s_used[to]) to = i;
    }
    const uint32_t left = s_sectors - block;
    s_at[to] = NONE;                                         /* until all of it is there */
    s_asked++;
    if (ask(dev, s_mem[to], block, left < BLOCK ? left : BLOCK, SECTOR) != ESP_OK) return NULL;
    s_at[to] = block;
    s_used[to] = ++s_clock;
    return s_mem[to];
}

static bool ours(uint32_t sector, uint32_t n, uint32_t size) { return size == SECTOR && sector < s_sectors && n <= s_sectors - sector; }

esp_err_t ahead_read(ahead_read_t ask, void *dev, uint8_t *to, uint32_t sector, uint32_t n, uint32_t size)
{
    s_reads++;
    if (!ours(sector, n, size)) { s_asked++; return ask(dev, to, sector, n, size); }
    while (n) {
        const uint32_t block = sector / BLOCK * BLOCK, in = sector - block, k = n < BLOCK - in ? n : BLOCK - in;
        const uint8_t *b = kept(block);
        if (!b && k < BLOCK) b = fetch(ask, dev, block);
        if (b) memcpy(to, b + in * SECTOR, k * SECTOR);
        else {                                               /* all of it is wanted: straight to who wants it. Or something beside it can't be read: only what is wanted */
            s_asked++;
            const esp_err_t e = ask(dev, to, sector, k, size);
            if (e != ESP_OK) return e;
        }
        to += k * SECTOR; sector += k; n -= k;
    }
    return ESP_OK;
}

esp_err_t ahead_write(ahead_write_t tell, void *dev, const uint8_t *from, uint32_t sector, uint32_t n, uint32_t size)
{
    const esp_err_t e = tell(dev, from, sector, n, size);
    if (size != SECTOR) return e;
    for (int i = 0; i < BLOCKS; i++) {
        if (s_at[i] == NONE || sector >= s_at[i] + BLOCK || s_at[i] >= sector + n) continue;
        if (e != ESP_OK) { s_at[i] = NONE; continue; }      /* nobody knows how much of it arrived */
        const uint32_t a = sector > s_at[i] ? sector : s_at[i], z = sector + n < s_at[i] + BLOCK ? sector + n : s_at[i] + BLOCK;
        memcpy(s_mem[i] + (a - s_at[i]) * SECTOR, from + (a - sector) * SECTOR, (z - a) * SECTOR);
    }
    return e;
}
