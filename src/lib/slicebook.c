#include "lib/slicebook.h"
#include "audioprints/slices.h"
#include "esp_log.h"
#include <dirent.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define MAGIC 0x314E5354u                                    /* "TSN1" */
static _Atomic(book_t *) s_book;

/* The wide ones, 10 KB a song, and the notes of how far the other decks' lists of those had been gone through (server/decks.c) */
static void wide_ones(const char *dir)
{
    static const char *const end[] = { "tbl", "list", "tmp", "ltmp" };
    char p[420];
    bool any = false;
    for (int i = 0; i < 4; i++) { snprintf(p, sizeof p, "%s/wide.%s", dir, end[i]); any |= !remove(p); }
    if (!any) return;
    ESP_LOGI("slices", "the wide ones are gone: nothing needs them any more");
    DIR *d = opendir(dir);
    for (struct dirent *e; d && (e = readdir(d)); ) {
        const size_t n = strlen(e->d_name);
        if (n < 13 || n > 150 || strncmp(e->d_name, "sliced-", 7) || strcmp(e->d_name + n - 6, "-1.tbl")) continue;
        snprintf(p, sizeof p, "%s/%.150s", dir, e->d_name);
        remove(p);
    }
    if (d) closedir(d);
}

bool slicebook_open(const char *root)
{
    char p[220];
    slices_plan_t plan;
    snprintf(p, sizeof p, "%s/Tables", root);
    if (mkdir(p, 0775) && errno != EEXIST) return false;
    if (s_book) return true;
    if (!slices_plan_make(&plan, SLICES_SCAN_WIDTH, 1) || slices_record(plan) != SLICE_NARROW) return false;
    snprintf(p, sizeof p, "%s/Tables/narrow", root);
    if (!(s_book = book_open(p, MAGIC, SLICE_NARROW, SLICES_LONGEST))) return false;
    snprintf(p, sizeof p, "%s/Tables", root);
    wide_ones(p);
    return true;
}
book_t *slicebook(void) { return s_book; }
void slicebook_rest(void) { if (s_book) book_rest(s_book); }
bool slicebook_has(uint64_t file, uint32_t ms) { book_t *b = s_book; return b && book_find(b, file, ms) != BOOK_NONE; }
bool slicebook_add(uint64_t file, uint32_t ms, const uint8_t *slices, uint32_t blocks) { book_t *b = s_book; return b && book_add(b, file, ms, slices, blocks); }
bool slicebook_keep(void) { book_t *b = s_book; return b && book_keep(b); }
