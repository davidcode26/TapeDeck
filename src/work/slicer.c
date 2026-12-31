#ifdef TD_SLICES
#include "work/slicer.h"
#include "lib/library.h"
#include "rec/recorder.h"
#include "work/render.h"
#include "audioprints/slices.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <unistd.h>
#include <string.h>

static const char *TAG = "slicer";
#define PATH TD_ROOT "/slices.bin"
#define LONG SLICER_LONG

static struct { bool tried, ok; long end; uint64_t *done; uint32_t dones, sorted, cap, next, made; uint16_t narrow, wide; uint8_t *a, *b; } p;

static int by_file(const void *a, const void *b) { const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return x < y ? -1 : x > y; }
static bool note(uint64_t file)
{
    if (p.dones == p.cap) { uint64_t *d = realloc(p.done, sizeof *d * (p.cap = p.cap ? p.cap * 2 : 4096)); if (!d) return false; p.done = d; }
    p.done[p.dones++] = file;
    return true;
}

/* what is in the file already; a song the power cut short is written over, and so is a file of other prints */
static void open_it(void)
{
    slices_plan_t narrow, wide;
    p.tried = true;
    if (!slices_plan_make(&narrow, 20, 1) || !slices_plan_make(&wide, 160, 1)) return;
    p.narrow = (uint16_t)slices_record(narrow);
    p.wide = (uint16_t)slices_record(wide);
    FILE *f = fopen(PATH, "r+b");
    char magic[4];
    uint16_t size[2];
    long good = 8;
    if (f && (fread(magic, 4, 1, f) != 1 || memcmp(magic, SLICER_MARK, 4) || fread(size, 2, 2, f) != 2 || size[0] != p.narrow || size[1] != p.wide)) { fclose(f); f = NULL; }
    if (!f) {
        f = fopen(PATH, "w+b");
        size[0] = p.narrow; size[1] = p.wide;
        if (!f || fwrite(SLICER_MARK, 4, 1, f) != 1 || fwrite(size, 2, 2, f) != 2) { ESP_LOGE(TAG, "%s can't be written", PATH); if (f) fclose(f); return; }
    }
    for (;;) {
        uint64_t file; uint32_t ms, n;
        if (fread(&file, 8, 1, f) != 1 || fread(&ms, 4, 1, f) != 1 || fread(&n, 4, 1, f) != 1 || n > LONG || fseek(f, (long)n * (p.narrow + p.wide), SEEK_CUR)) break;
        const long at = ftell(f);
        if (fseek(f, 0, SEEK_END) || ftell(f) < at || fseek(f, at, SEEK_SET)) break;
        if (!note(file)) break;
        good = at;
    }
    qsort(p.done, p.dones, sizeof *p.done, by_file);
    p.a = malloc((size_t)LONG * p.narrow);
    p.b = malloc((size_t)LONG * p.wide);
    /* Not kept open: on a card a file that is open for writing can't be opened by another, and the ear reads this one */
    fclose(f);
    p.end = good;
    p.ok = p.a && p.b;
    ESP_LOGI(TAG, "%u songs are in %s already", (unsigned)p.dones, PATH);
}

static _Atomic uint32_t s_done;
bool slicer_count(uint32_t *done, uint32_t *all) { *done = s_done; *all = library_files_between(0, LIB_NONE); if (*done > *all) *done = *all; return *all != 0; }

/* Songs made at once, each by a task of its own: the workbench's task waits for them, and goes on asking whether it may */
#ifndef TD_APP                                               /* a board: one, by the workbench's task itself */
#define HANDS 1
#else
#include <pthread.h>
#ifdef __APPLE__
#include <pthread/qos.h>
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
bool ios_on_screen(void);                                    /* ios/import.m */
#endif
#endif
#include <unistd.h>
#define HANDS 8
#endif
typedef struct { char path[LIB_PATH_MAX]; uint64_t file; uint32_t ms, id; uint8_t *a, *b; int n; rn_result_t e; _Atomic bool done; } hand_t;
static hand_t s_hand[HANDS];
static _Atomic bool s_stop;
static _Atomic uint32_t s_made, s_ms, s_at_once;
#ifndef TD_APP
typedef struct { bool (*on)(void *); void *ctx; } on_t;
static bool tick(void *ctx, uint32_t permille) { (void)permille; const on_t *o = ctx; return o->on(o->ctx); }
#endif
static bool hand_tick(void *ctx, uint32_t permille) { (void)ctx; (void)permille; return !s_stop; }
static void *hand_run(void *arg) { hand_t *h = arg; h->e = render_slices(h->path, h->a, h->b, LONG, &h->n, hand_tick, NULL); h->done = true; return NULL; }
static int hands(void)
{
#ifndef TD_APP
    return 1;
#else
    const long n = sysconf(_SC_NPROCESSORS_ONLN);            /* all of them: the screen and the music go before these */
    return n < 1 ? 1 : n > HANDS ? HANDS : (int)n;
#endif
}
bool slicer_speed(uint32_t *songs, uint32_t *ms, int percent[4])
{
    uint64_t us[3];
    render_slices_took(us);
    *songs = s_made; *ms = s_ms; percent[3] = (int)s_at_once;
    if (!*songs || !us[0]) return false;
    percent[1] = (int)(us[1] * 100 / us[0]); percent[2] = (int)(us[2] * 100 / us[0]); percent[0] = 100 - percent[1] - percent[2];
    return true;
}

static bool have(uint64_t file, uint32_t were)
{
    if (bsearch(&file, p.done, were < p.dones ? were : p.dones, sizeof *p.done, by_file)) return true;
    for (uint32_t i = were; i < p.dones; i++) if (p.done[i] == file) return true;
    return false;
}

static void begin(void) { if (!p.tried) { open_it(); p.sorted = p.dones; } }
/* the ear may be reading the file just now: it has it for a moment at a time */
static FILE *at_end(void)
{
    FILE *f = NULL;
    for (int tries = 0; tries < 300 && !(f = fopen(PATH, "r+b")); tries++) usleep(100000);
    if (!f || fseek(f, p.end, SEEK_SET)) { ESP_LOGE(TAG, "%s: it can't be written to", PATH); if (f) fclose(f); return NULL; }
    return f;
}
/* false: the next one is written over what there is of this one */
static bool append(FILE *f, uint64_t file, uint32_t ms, const uint8_t *a, const uint8_t *b, uint32_t n)
{
    if (fwrite(&file, 8, 1, f) != 1 || fwrite(&ms, 4, 1, f) != 1 || fwrite(&n, 4, 1, f) != 1 || fwrite(a, p.narrow, n, f) != n || fwrite(b, p.wide, n, f) != n) {
        ESP_LOGE(TAG, "%s: it can't be written to", PATH);
        return false;
    }
    p.end = ftell(f);
    note(file);
    return true;
}
bool slicer_has(uint64_t file) { begin(); return !p.ok || have(file, p.sorted); }        /* no file: none are wanted */
void slicer_sizes(uint16_t *narrow, uint16_t *wide) { *narrow = p.narrow; *wide = p.wide; }
bool slicer_add(uint64_t file, uint32_t ms, const uint8_t *narrow, const uint8_t *wide, uint32_t n)
{
    begin();
    FILE *f = p.ok ? at_end() : NULL;
    if (!f) return false;
    const bool ok = append(f, file, ms, narrow, wide, n);
    return !fclose(f) && ok;
}

bool slicer_work(bool (*on_fn)(void *), void *ctx)
{
    lib_status_t st;
    uint64_t file;
    uint32_t ms, id;
    library_status(&st);
    if (st.scanning) return false;
    begin();
    if (!p.ok) return false;
    for (int k = 0; (id = library_next_file(p.next, &file, &ms)) != LIB_NONE; k++) {
        if (k == 256) return true;
        if (!have(file, p.sorted)) break;
        p.next = id + 1;
    }
    s_done = library_files_between(0, id == LIB_NONE ? id : p.next);      /* the file also has songs of other decks, and some that are gone */
    if (id == LIB_NONE) {
        if (p.made) { ESP_LOGI(TAG, "all done: %u songs made now, %u in the file", (unsigned)p.made, (unsigned)p.dones); p.made = 0; }
        return false;
    }
    /* that one, and the next ones that have none */
    const int most = hands();
    int n = 0;
    for (uint32_t from = id, looked = 0; n < most && looked < 64 && (id = library_next_file(from, &file, &ms)) != LIB_NONE; from = id + 1, looked++) {
        hand_t *h = &s_hand[n];
        if (have(file, p.sorted)) continue;
        if (!h->a) h->a = malloc((size_t)LONG * p.narrow);
        if (!h->b) h->b = malloc((size_t)LONG * p.wide);
        if (!h->a || !h->b) break;
        if (!*library_path(id, h->path)) { if (!n) return false; break; }
        h->file = file; h->ms = ms; h->id = id; h->n = 0; h->done = false;
        n++;
    }
    if (!n) return false;
    const int64_t t0 = esp_timer_get_time();
    s_stop = false;
#ifndef TD_APP
    (void)hand_run;
    on_t on = { on_fn, ctx };
    s_hand[0].e = render_slices(s_hand[0].path, s_hand[0].a, s_hand[0].b, LONG, &s_hand[0].n, tick, &on);
#else
    pthread_t task[HANDS];
    bool runs[HANDS];
    /* at the workbench's own rank a phone keeps them to its small cores. While the app is on the screen they get a rank that
     * lends them the fast ones as well; out of sight it is work in the background, as on a computer */
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 1 << 20);
#ifdef __APPLE__
#if TARGET_OS_IPHONE
    pthread_attr_set_qos_class_np(&at, ios_on_screen() ? QOS_CLASS_USER_INITIATED : QOS_CLASS_UTILITY, 0);
#else
    pthread_attr_set_qos_class_np(&at, QOS_CLASS_UTILITY, 0);
#endif
#endif
    for (int i = 0; i < n; i++) runs[i] = !pthread_create(&task[i], &at, hand_run, &s_hand[i]);
    pthread_attr_destroy(&at);
    s_at_once = (uint32_t)n;
    for (;;) {
        bool all = true;
        for (int i = 0; i < n; i++) all &= !runs[i] || s_hand[i].done;
        if (all) break;
        if (!on_fn(ctx)) s_stop = true;                      /* they leave their songs, which are begun again later */
        usleep(20000);
    }
    for (int i = 0; i < n; i++) if (runs[i]) pthread_join(task[i], NULL); else s_hand[i].e = RN_ERR_MEM;
#endif
    FILE *f = at_end();
    if (!f) return false;
    bool whole = true;                                       /* so far each was written, or can't be listened to: none is to be tried again */
    uint32_t wrote = 0;
    for (int i = 0; i < n; i++) {
        const hand_t *h = &s_hand[i];
        if (h->e == RN_STOPPED || h->e == RN_ERR_MEM) { whole = false; continue; }
        const uint32_t count = (uint32_t)h->n;               /* 0: it can't be listened to; not tried again */
        if (!append(f, h->file, h->ms, h->a, h->b, count)) { fclose(f); return false; }
        wrote++;
        if (whole) p.next = h->id + 1;
        if (++p.made % 50 == 0) ESP_LOGI(TAG, "%u songs made now, %u in the file; at library id %u", (unsigned)p.made, (unsigned)p.dones, (unsigned)h->id);
    }
    fflush(f);
    fsync(fileno(f));                                      /* on a card the file's length is only written down then: without it a deck that was switched off began anew */
    fclose(f);
    s_done = library_files_between(0, p.next);
    if (wrote) { s_made += wrote; s_ms += (uint32_t)((esp_timer_get_time() - t0) / 1000); }
    return true;
}
#else
typedef int slicer_not_built;
#endif
