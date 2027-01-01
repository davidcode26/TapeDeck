#include "lib/jpeg_chip.h"
#include "lib/thumbs.h"
#include "app/psram.h"
#include "rec/recorder.h"
#include "lib/cover.h"
#include "lib/library.h"
#include "audiofiles/media_read.h"
#include "lvgl.h"
#include "src/libs/tjpgd/tjpgd.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include "app/app_state.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
#define LOCK()   xSemaphoreTake(s_lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_lock)
/* PSRAM: a small cover has 3872 bytes, under the size from which malloc goes there by itself, and 96 of them are kept */
#define OUTSIDE(n) heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#else
#define OUTSIDE(n) malloc(n)
#define LOCK()
#define UNLOCK()
#endif

/* ---- making one ------------------------------------------------------------------------- */
typedef struct {
    const uint8_t *p, *end;
    uint32_t side, x0, y0;           /* the centre square of the source */
    uint32_t (*sum)[4];              /* THUMB_L squared: B, G, R, pixels */
    uint8_t  *raw;                   /* sources smaller than the thumbnail: kept whole */
} job_t;

static size_t jpg_in(JDEC *jd, uint8_t *buf, size_t n)
{
    job_t *j = jd->device;
    if (n > (size_t)(j->end - j->p)) n = (size_t)(j->end - j->p);
    if (buf) memcpy(buf, j->p, n);
    j->p += n;
    return n;
}

static int jpg_out(JDEC *jd, void *bmp, JRECT *r)
{
    job_t *j = jd->device;
    const uint8_t *s = bmp;
    for (uint32_t y = r->top; y <= r->bottom; y++) {
        for (uint32_t x = r->left; x <= r->right; x++, s += 3) {
            uint32_t sx = x - j->x0, sy = y - j->y0;          /* wraps when left of / above the square */
            if (sx >= j->side || sy >= j->side) continue;
            if (j->raw) { memcpy(j->raw + (sy * j->side + sx) * 3, s, 3); continue; }
            uint32_t *a = j->sum[sy * THUMB_L / j->side * THUMB_L + sx * THUMB_L / j->side];
            a[0] += s[0]; a[1] += s[1]; a[2] += s[2]; a[3]++;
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
    if (!top) {                                   /* the chip may have made the picture smaller: the square is that one's */
        j->side = w < h ? w : h;
        j->x0 = (w - j->side) / 2;
        j->y0 = (h - j->side) / 2;
    }
    jpg_out(jd, (void *)(uintptr_t)bgr, &r);
}

static uint16_t px565(uint32_t b, uint32_t g, uint32_t r) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3); }


bool thumb_make(const uint8_t *jpeg, size_t len, uint16_t *s, uint16_t *l)
{
    job_t j = { .p = jpeg, .end = jpeg + len };
    JDEC jd;
    void *work = malloc(4096);
    j.sum = calloc(THUMB_L * THUMB_L, sizeof *j.sum);
    bool ok = work && j.sum && jd_prepare(&jd, jpg_in, work, 4096, &j) == JDR_OK && jd.width && jd.height;
    if (ok) {
        j.side = jd.width < jd.height ? jd.width : jd.height;
        j.x0 = (jd.width - j.side) / 2;
        j.y0 = (jd.height - j.side) / 2;
        if (j.side < THUMB_L) ok = (j.raw = calloc(j.side * j.side, 3)) != NULL;
        ok = ok && ((!j.raw && jpeg_chip_rows(jpeg, len, 2 * THUMB_L, chip_rows, &jd)) || jd_decomp(&jd, jpg_out, 0) == JDR_OK);      /* the chip's own decoder where there is one and it can */
    }
    if (ok) {
        for (uint32_t i = 0; i < THUMB_L * THUMB_L; i++) {
            uint32_t *a = j.sum[i];
            if (j.raw) {
                const uint8_t *q = j.raw + (i / THUMB_L * j.side / THUMB_L * j.side + i % THUMB_L * j.side / THUMB_L) * 3;
                a[0] = q[0]; a[1] = q[1]; a[2] = q[2]; a[3] = 1;
            }
            for (int k = 0; k < 3; k++) a[k] /= a[3] ? a[3] : 1;
            l[i] = px565(a[0], a[1], a[2]);
        }
        for (uint32_t y = 0; y < THUMB_S; y++) for (uint32_t x = 0; x < THUMB_S; x++) {
            uint32_t c[3] = { 0 }, n = 0;
            for (uint32_t v = y * THUMB_L / THUMB_S; v < (y + 1) * THUMB_L / THUMB_S; v++)
                for (uint32_t u = x * THUMB_L / THUMB_S; u < (x + 1) * THUMB_L / THUMB_S; u++, n++)
                    for (int k = 0; k < 3; k++) c[k] += j.sum[v * THUMB_L + u][k];
            s[y * THUMB_S + x] = px565(c[0] / n, c[1] / n, c[2] / n);
        }
    }
    free(j.raw);
    free(j.sum);
    free(work);
    return ok;
}

/* ---- on the card: thumbs.idx lists albums, thumbs.bin holds the pictures ------------------- */
#define NO_SLOT UINT32_MAX
#define BYTES_S (THUMB_S * THUMB_S * 2)
#define BYTES_L (THUMB_L * THUMB_L * 2)
typedef struct { uint64_t key; uint32_t slot, magic; } rec_t;     /* slot NO_SLOT: no cover */
#define REC_MAGIC 0x33485454u                                     /* "TTH3": bump when sizes change, or which cover is whose */
static char     s_idx[220], s_bin[220];
static rec_t   *s_rec;                                            /* used by the worker only */
static uint32_t s_nrec, s_rec_cap, s_slots;
static bool     s_loaded;
static _Atomic bool s_retry;

static bool rec_add(rec_t r)
{
    if (s_nrec == s_rec_cap) {
        uint32_t cap = s_rec_cap ? s_rec_cap * 2 : 512;
        rec_t *t = realloc(s_rec, cap * sizeof *t);
        if (!t) return false;
        s_rec = t;
        s_rec_cap = cap;
    }
    s_rec[s_nrec++] = r;
    if (r.slot != NO_SLOT && r.slot >= s_slots) s_slots = r.slot + 1;
    return true;
}

static void idx_load(void)
{
    s_loaded = true;
    FILE *f = fopen(s_idx, "rb");
    if (!f) return;
    rec_t r[64];
    size_t n;
    bool good = true;
    while (good && (n = fread(r, sizeof *r, 64, f)) > 0)
        for (size_t i = 0; i < n && good; i++) good = r[i].magic == REC_MAGIC && rec_add(r[i]);
    good = good && ftell(f) == (long)(s_nrec * sizeof *r);        /* not cut off mid-record */
    fclose(f);
    if (!good) { remove(s_idx); remove(s_bin); s_nrec = s_slots = 0; }     /* it's only a cache */
}

static void idx_drop_missing(void)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < s_nrec; i++) if (s_rec[i].slot != NO_SLOT) s_rec[n++] = s_rec[i];
    s_nrec = n;
    FILE *f = fopen(s_idx, "wb");
    if (!f) return;
    fwrite(s_rec, sizeof *s_rec, n, f);
    fclose(f);
}

static void store(uint64_t key, bool has, const uint16_t *s, const uint16_t *l)
{
    rec_t r = { key, has ? s_slots : NO_SLOT, REC_MAGIC };
    if (has) {
        FILE *f = fopen(s_bin, "r+b");
        if (!f) f = fopen(s_bin, "wb");
        if (!f) return;
        bool ok = fseek(f, (long)r.slot * (BYTES_S + BYTES_L), SEEK_SET) == 0 && fwrite(s, 1, BYTES_S, f) == BYTES_S &&
                  fwrite(l, 1, BYTES_L, f) == BYTES_L;
        if (fclose(f) != 0 || !ok) return;
    }
    FILE *f = fopen(s_idx, "ab");
    if (!f) return;
    bool ok = fwrite(&r, sizeof r, 1, f) == 1;
    if (fclose(f) == 0 && ok) rec_add(r);
}

/* ---- in memory ------------------------------------------------------------------------------- */
#define NSMALL 96
#define NLARGE 2
#define NREQ   40
typedef struct { uint64_t key; uint32_t used; int8_t state; uint16_t *px; } slot_t;   /* state: 0 free, 1, -1 */
static slot_t   s_small[NSMALL] IN_PSRAM, s_large[NLARGE];
static struct { uint64_t key; uint32_t id; bool large; } s_req[NREQ] IN_PSRAM;                  /* the last is served first */
static uint32_t s_nreq, s_clock;
static _Atomic uint32_t s_gen;

/* The soundscapes' paths. All else that a key is made of is in memory, but a path is on the card, and the screen's task doesn't read that: it gets 0
 * for one that isn't here, and the worker looks */
#define NSCAPES 32
static struct { uint32_t id1; uint64_t path; } s_scape[NSCAPES] IN_PSRAM;
static uint32_t s_scapes;
static uint64_t key_of(uint32_t id, bool read)
{
    const char *a = library_text(id, LIB_ALBUM), *p = library_text(id, LIB_FOLDER);
    uint64_t h = 14695981039346656037ull;
    if (library_format(id) == MF_SCAPE) {        /* they share an album, but each is painted for itself */
        bool is = false;
        LOCK();
        for (int i = 0; i < NSCAPES && !is; i++) if (s_scape[i].id1 == id + 1) { h = s_scape[i].path; is = true; }
        UNLOCK();
        if (!is) {
            if (!read) return 0;
            h = library_path_hash(id);
            LOCK();
            s_scape[s_scapes % NSCAPES].id1 = id + 1;
            s_scape[s_scapes++ % NSCAPES].path = h;
            UNLOCK();
        }
    }
    else for (; *p; p++) h = (h ^ (uint8_t)*p) * 1099511628211ull;
    h *= 1099511628211ull;
    for (; *a; a++) h = (h ^ (uint8_t)*a) * 1099511628211ull;
    return h;
}

static slot_t *mem_find(uint64_t key, bool large)
{
    slot_t *t = large ? s_large : s_small;
    for (int i = 0; i < (large ? NLARGE : NSMALL); i++) if (t[i].state && t[i].key == key) return &t[i];
    return NULL;
}

static void mem_put(uint64_t key, bool large, int state, const uint16_t *px)
{
    slot_t *t = large ? s_large : s_small, *v = t;
    for (int i = 0; i < (large ? NLARGE : NSMALL); i++) {
        if (!t[i].state) { v = &t[i]; break; }
        if (t[i].used < v->used) v = &t[i];
    }
    size_t n = large ? BYTES_L : BYTES_S;
    if (!v->px && !(v->px = OUTSIDE(n))) return;        /* a small one is under the size that malloc keeps internal */
    if (state > 0) memcpy(v->px, px, n);
    v->key = key;
    v->state = (int8_t)state;
    v->used = ++s_clock;
}

/* ---- a picture that came with a song ---- */
#define OFFER_MOST (1024 * 1024)
static struct { uint64_t key; uint8_t *img; size_t len; } s_offer;
static _Atomic uint32_t s_offered;
static void take_offer(uint16_t *s, uint16_t *l)
{
    LOCK();
    const uint64_t key = s_offer.key;
    uint8_t *img = s_offer.img;
    const size_t len = s_offer.len;
    s_offer.img = NULL;
    UNLOCK();
    if (!img) return;
    bool has = false, none = false;
    for (uint32_t i = 0; i < s_nrec; i++) if (s_rec[i].key == key) *(s_rec[i].slot == NO_SLOT ? &none : &has) = true;
    if (!has && thumb_make(img, len, s, l)) {
        if (none) idx_drop_missing();
        store(key, true, s, l);
        LOCK();
        for (int i = 0; i < NSMALL; i++) if (s_small[i].key == key && s_small[i].state < 0) s_small[i].state = 0;
        for (int i = 0; i < NLARGE; i++) if (s_large[i].key == key && s_large[i].state < 0) s_large[i].state = 0;
        mem_put(key, false, 1, s);
        mem_put(key, true, 1, l);
        s_gen++;
        s_offered++;
        UNLOCK();
    }
    free(img);
}

/* finds or makes one requested thumbnail; false when nothing is waiting */
static bool work_one(void)
{
    static uint16_t *s, *l;
    if (!s) s = OUTSIDE(BYTES_S);
    if (!l) l = malloc(BYTES_L);
    if (!s || !l) return false;
    if (!s_loaded) idx_load();
    if (s_retry) { s_retry = false; idx_drop_missing(); }
    take_offer(s, l);
    LOCK();
    bool any = s_nreq > 0;
    uint64_t key = any ? s_req[s_nreq - 1].key : 0;
    uint32_t id = any ? s_req[s_nreq - 1].id : 0;
    bool large = any && s_req[s_nreq - 1].large;
    UNLOCK();
    if (!any) return false;
    if (!key) {                                  /* a soundscape: now it has one, and who asked for it asks again */
        key_of(id, true);
        LOCK();
        for (uint32_t i = 0; i < s_nreq;) if (!s_req[i].key && s_req[i].id == id) memmove(&s_req[i], &s_req[i + 1], (--s_nreq - i) * sizeof s_req[0]); else i++;
        s_gen++;
        UNLOCK();
        return true;
    }

    int state = 0;
    for (uint32_t i = 0; i < s_nrec && !state; i++) {
        if (s_rec[i].key != key) continue;
        state = -1;
        if (s_rec[i].slot == NO_SLOT) break;
        FILE *f = fopen(s_bin, "rb");
        if (f && fseek(f, (long)s_rec[i].slot * (BYTES_S + BYTES_L) + (large ? BYTES_S : 0), SEEK_SET) == 0 &&
            fread(large ? l : s, 1, large ? BYTES_L : BYTES_S, f) == (large ? BYTES_L : BYTES_S))
            state = 1;
        if (f) fclose(f);
    }
    if (!state) {
        lib_track_t *t = malloc(sizeof *t);
        uint8_t *img = NULL;
        size_t len;
        const cover_t c = t && library_get(id, t) ? cover_find(t, &img, &len) : COVER_NONE;
        if (c != COVER_LATER) state = c == COVER_HERE && thumb_make(img, len, s, l) ? 1 : -1;
        free(img);
        free(t);
        if (state) store(key, state > 0, s, l);
    }
    LOCK();
    if (state) mem_put(key, large, state, large ? l : s);      /* else: thumbs_again */
    for (uint32_t i = 0; i < s_nreq;) {
        if (s_req[i].key == key && s_req[i].large == large) { memmove(&s_req[i], &s_req[i + 1], (--s_nreq - i) * sizeof s_req[0]); }
        else i++;
    }
    if (state) s_gen++;
    UNLOCK();
    return true;
}

#ifdef ESP_PLATFORM
static void (*_Atomic s_first)(void);
bool thumbs_first(void (*job)(void))
{
    if (!s_task) return false;
    atomic_store(&s_first, job);
    xTaskNotifyGive(s_task);
    return true;
}

static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        void (*first)(void) = atomic_exchange(&s_first, NULL);
        if (first) { first(); continue; }
        if (app_state_get() == DECK_RECORDING || recorder_radio()) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500)); continue; }   /* the recorder has the card */
        if (work_one()) vTaskDelay(1);
        else ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}
#endif

void thumbs_init(const char *dir)
{
    snprintf(s_idx, sizeof s_idx, "%s/thumbs.idx", dir);
    snprintf(s_bin, sizeof s_bin, "%s/thumbs.bin", dir);
#ifdef ESP_PLATFORM
    if (s_task) return;
    s_lock = xSemaphoreCreateMutex();
    if (s_lock) xTaskCreatePinnedToCoreWithCaps(worker, "thumbs", 8192, NULL, 2, &s_task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);        /* its stack: it reads the card and waits, and never ends */
#else
    s_loaded = false;
    s_nrec = s_slots = s_nreq = 0;
    memset(s_scape, 0, sizeof s_scape);
    for (int i = 0; i < NSMALL; i++) s_small[i].state = 0;
    for (int i = 0; i < NLARGE; i++) s_large[i].state = 0;
#endif
}

int thumbs_get(uint32_t id, bool large, uint16_t *px)
{
    if (!s_idx[0]) return -1;                              /* no card */
#ifdef ESP_PLATFORM
    if (!s_task) return -1;
#endif
#ifdef ESP_PLATFORM
    const uint64_t key = key_of(id, false);
#else
    const uint64_t key = key_of(id, true);
#endif
    int r = 0;
    LOCK();
    slot_t *t = key ? mem_find(key, large) : NULL;
    if (t) {
        t->used = ++s_clock;
        r = t->state;
        if (r > 0) memcpy(px, t->px, large ? BYTES_L : BYTES_S);
    } else {
        for (uint32_t i = 0; i < s_nreq; i++) if (s_req[i].key == key && s_req[i].large == large && (key || s_req[i].id == id)) goto asked;
        if (s_nreq == NREQ) memmove(&s_req[0], &s_req[1], --s_nreq * sizeof s_req[0]);     /* the oldest has scrolled away */
        s_req[s_nreq].key = key;
        s_req[s_nreq].id = id;
        s_req[s_nreq++].large = large;
    }
asked:
    UNLOCK();
#ifdef ESP_PLATFORM
    if (!r) xTaskNotifyGive(s_task);
#endif
    return r;
}

uint32_t thumbs_generation(void) { return s_gen; }
uint32_t thumbs_offered(void)    { return s_offered; }
void     thumbs_again(void)      { s_gen++; }

void thumbs_offer(uint32_t id, const uint8_t *img, size_t len)
{
    if (!s_idx[0] || !len || len > OFFER_MOST) return;
#ifdef ESP_PLATFORM
    if (!s_task) return;
#endif
    const uint64_t key = key_of(id, true);
    uint8_t *own = malloc(len);
    if (!own) return;
    memcpy(own, img, len);
    LOCK();
    uint8_t *old = s_offer.img;                            /* only the last one counts */
    s_offer.key = key;
    s_offer.img = own;
    s_offer.len = len;
    UNLOCK();
    free(old);
#ifdef ESP_PLATFORM
    xTaskNotifyGive(s_task);
#endif
}

void thumbs_retry_missing(void)
{
#ifdef ESP_PLATFORM
    if (!s_task) return;
#endif
    LOCK();
    for (int i = 0; i < NSMALL; i++) if (s_small[i].state < 0) s_small[i].state = 0;
    for (int i = 0; i < NLARGE; i++) if (s_large[i].state < 0) s_large[i].state = 0;
    s_retry = true;
    s_gen++;                                               /* and the rows that are on screen ask again */
    s_offered++;
    UNLOCK();
#ifdef ESP_PLATFORM
    xTaskNotifyGive(s_task);
#endif
}

#ifndef ESP_PLATFORM
bool thumbs_work(void);
bool thumbs_work(void) { return work_one(); }              /* host: no task, the test turns the crank */
#endif
