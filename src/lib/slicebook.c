#include "lib/slicebook.h"
#include "audioprints/slices.h"
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sys/stat.h>

static _Atomic(book_t *) s_book[SLICES_KINDS];
static const struct { const char *name; uint32_t magic, size; int width; } k_kind[SLICES_KINDS] = {
    { "narrow", 0x314E5354u /* "TSN1" */, SLICE_NARROW, SLICES_SCAN_WIDTH }, { "wide", 0x31575354u /* "TSW1" */, SLICE_WIDE, SLICES_CONFIRM_WIDTH },
};

bool slicebook_open(const char *root)
{
    char p[220];
    snprintf(p, sizeof p, "%s/Tables", root);
    if (mkdir(p, 0775) && errno != EEXIST) return false;
    for (int k = 0; k < SLICES_KINDS; k++) {
        slices_plan_t plan;
        if (s_book[k]) continue;
        if (!slices_plan_make(&plan, k_kind[k].width, 1) || slices_record(plan) != k_kind[k].size) return false;
        snprintf(p, sizeof p, "%s/Tables/%s", root, k_kind[k].name);
        if (!(s_book[k] = book_open(p, k_kind[k].magic, k_kind[k].size, SLICES_LONGEST))) return false;
    }
    return true;
}
book_t *slicebook(slices_kind_t kind) { return s_book[kind]; }
void slicebook_rest(void) { for (int k = 0; k < SLICES_KINDS; k++) if (s_book[k]) book_rest(s_book[k]); }
bool slicebook_has(uint64_t file, uint32_t ms) { book_t *b = s_book[SLICES_NARROW]; return b && book_find(b, file, ms) != BOOK_NONE; }
/* The wide ones first: whoever has the narrow ones takes the song for done */
bool slicebook_add(uint64_t file, uint32_t ms, const uint8_t *narrow, const uint8_t *wide, uint32_t blocks)
{
    book_t *n = s_book[SLICES_NARROW], *w = s_book[SLICES_WIDE];
    return n && w && book_add(w, file, ms, wide, blocks) && book_add(n, file, ms, narrow, blocks);
}
bool slicebook_keep(void)
{
    bool ok = true;
    for (int k = SLICES_KINDS - 1; k >= 0; k--) ok = s_book[k] && book_keep(s_book[k]) && ok;
    return ok;
}
