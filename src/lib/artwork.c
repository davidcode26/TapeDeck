#include "lib/jpeg_chip.h"
#include "lib/artwork.h"
#include "lvgl.h"
#include "src/libs/tjpgd/tjpgd.h"
#include <stdlib.h>
#include <string.h>

/* The decoder hands over blocks of at most 16 rows, from top to bottom. They never touch more than 17 rows of the
 * result, so sums are kept for that many, not for all: 100 KB instead of 2.4 MB. */
#define ROWS 18

typedef struct {
    const uint8_t *p, *end;
    artwork_t *a;
    uint32_t w, h;                   /* of the source */
    uint32_t (*sum)[4];              /* ROWS rows of B, G, R, pixels; NULL: the size stays */
    uint32_t done;                   /* rows of the result that are finished */
} job_t;

static uint16_t px565(uint32_t b, uint32_t g, uint32_t r) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3); }

static size_t jpg_in(JDEC *jd, uint8_t *buf, size_t n)
{
    job_t *j = jd->device;
    if (n > (size_t)(j->end - j->p)) n = (size_t)(j->end - j->p);
    if (buf) memcpy(buf, j->p, n);
    j->p += n;
    return n;
}

static void finish_rows(job_t *j, uint32_t upto)
{
    artwork_t *a = j->a;
    for (; j->done < upto; j->done++) {
        uint32_t (*s)[4] = j->sum + j->done % ROWS * a->w;
        for (uint32_t x = 0; x < a->w; x++) {
            const uint32_t n = s[x][3] ? s[x][3] : 1;
            a->px[j->done * a->w + x] = px565(s[x][0] / n, s[x][1] / n, s[x][2] / n);
        }
        memset(s, 0, a->w * sizeof *s);
    }
}

static int jpg_out(JDEC *jd, void *bmp, JRECT *r)
{
    job_t *j = jd->device;
    artwork_t *a = j->a;
    const uint8_t *s = bmp;
    if (j->sum) finish_rows(j, r->top * a->h / j->h);          /* rows above this block get nothing more */
    for (uint32_t y = r->top; y <= r->bottom; y++) {
        const uint32_t dy = y * a->h / j->h;
        for (uint32_t x = r->left; x <= r->right; x++, s += 3) {
            if (!j->sum) { a->px[y * a->w + x] = px565(s[0], s[1], s[2]); continue; }
            uint32_t *q = j->sum[dy % ROWS * a->w + x * a->w / j->w];
            q[0] += s[0]; q[1] += s[1]; q[2] += s[2]; q[3]++;
        }
    }
    return 1;
}

/* the chip's decoder hands the picture over in rows: as the blocks of the one in software come, only wider */
static void chip_rows(void *ctx, const uint8_t *bgr, uint32_t w, uint32_t h, uint32_t top, uint32_t rows)
{
    JDEC *jd = ctx;
    job_t *j = jd->device;
    JRECT r = { .left = 0, .right = (uint16_t)(w - 1), .top = (uint16_t)top, .bottom = (uint16_t)(top + rows - 1) };
    if (!top) { j->w = w; j->h = h; }             /* the chip may have made the picture smaller */
    jpg_out(jd, (void *)(uintptr_t)bgr, &r);
}

static void fit(uint32_t w, uint32_t h, uint32_t side, uint16_t *ow, uint16_t *oh)
{
    const uint32_t most = w > h ? w : h;
    *ow = (uint16_t)(w * side / most ? w * side / most : 1);
    *oh = (uint16_t)(h * side / most ? h * side / most : 1);
}

static void make_small(artwork_t *a)
{
    fit(a->w, a->h, ART_S, &a->sw, &a->sh);
    for (uint32_t y = 0; y < a->sh; y++) for (uint32_t x = 0; x < a->sw; x++) {
        const uint32_t x0 = x * a->w / a->sw, y0 = y * a->h / a->sh;
        uint32_t x1 = (x + 1) * a->w / a->sw, y1 = (y + 1) * a->h / a->sh, r = 0, g = 0, b = 0;
        if (x1 <= x0) x1 = x0 + 1;
        if (y1 <= y0) y1 = y0 + 1;
        const uint32_t n = (x1 - x0) * (y1 - y0);
        for (uint32_t v = y0; v < y1; v++) for (uint32_t u = x0; u < x1; u++) {
            const uint16_t c = a->px[v * a->w + u];
            r += c >> 11; g += c >> 5 & 63; b += c & 31;
        }
        a->small[y * a->sw + x] = (uint16_t)((r + n / 2) / n << 11 | (g + n / 2) / n << 5 | (b + n / 2) / n);
    }
}

artwork_t *artwork_make(const uint8_t *jpeg, size_t len)
{
    if (!jpeg || len < 4) return NULL;
    artwork_t *a = calloc(1, sizeof *a);
    void *work = malloc(4096);
    job_t j = { .p = jpeg, .end = jpeg + len, .a = a };
    JDEC jd;
    bool ok = a && work && jd_prepare(&jd, jpg_in, work, 4096, &j) == JDR_OK && jd.width && jd.height;
    if (ok) {
        j.w = jd.width;
        j.h = jd.height;
        a->w = jd.width;
        a->h = jd.height;
        const bool shrink = j.w > ART_L || j.h > ART_L;
        if (shrink) fit(j.w, j.h, ART_L, &a->w, &a->h);
        a->px = calloc((size_t)a->w * a->h, sizeof *a->px);
        if (shrink) j.sum = calloc((size_t)ROWS * a->w, sizeof *j.sum);
        ok = a->px && (!shrink || j.sum) && ((shrink && jpeg_chip_rows(jpeg, len, 2 * ART_L, chip_rows, &jd)) || jd_decomp(&jd, jpg_out, 0) == JDR_OK);   /* the chip's own decoder where there is one and it can */
        if (ok && shrink) finish_rows(&j, a->h);
    }
    free(j.sum);
    free(work);
    if (!ok) { artwork_free(a); return NULL; }
    make_small(a);
    stripes_from(a->small, (uint32_t)a->sw * a->sh, &a->stripes);
    return a;
}

void artwork_free(artwork_t *a)
{
    if (!a) return;
    free(a->px);
    free(a);
}
