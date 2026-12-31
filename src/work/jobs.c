#include "work/jobs.h"
#include "app/psram.h"
#include "app/awake.h"
#include "app/app_state.h"
#include "app/disk.h"
#include "app/power.h"
#include "lib/library.h"
#include "lib/lyrics.h"
#include "lib/playlist.h"
#include "audiofiles/media_read.h"
#include "play/player.h"
#include "rec/rec_files.h"
#include "rec/recorder.h"
#include "audiofiles/tag_edit.h"
#include "work/borrowed.h"
#include "work/listener.h"
#include "work/printer.h"
#ifdef TD_SLICES
#include "work/slicer.h"
#endif
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *TAG = "jobs";

#define DIR_TMP   TD_ROOT "/.jobs"
#define LIST_FILE TD_ROOT "/jobs.bin"
#define MAGIC     0x424A4454u               /* "TDJB" */
#define VERSION   2
#define JOURNAL   DIR_TMP "/label.bin"
#ifndef LABEL_AGAIN_MS
#define LABEL_AGAIN_MS 5000                 /* the file was busy */
#endif
#define DELETE_AT_ONCE 20                   /* songs of a tape, before looking at the messages again */
#define DELETE_TRIES   60                   /* the file was busy, and nobody plays it */
#define LOOK_AGAIN_MS 10000                 /* for songs without a print */
#define STACK     (32 * 1024)               /* libopus */

typedef enum { M_ADD, M_CANCEL, M_RETRY, M_CLEAR, M_PAUSE } msg_kind_t;
typedef struct { msg_kind_t kind; uint32_t id; job_t *job; } msg_t;      /* job: owned by the message */

static QueueHandle_t     s_msgs;
static SemaphoreHandle_t s_lock;            /* s_jobs, s_n: written by the task under it, read by the task without */
static job_t            *s_jobs;
static uint32_t          s_n, s_next_id = 1;
static _Atomic bool       s_paused;
static _Atomic job_hold_t s_hold;
/* the task's own */
static bool      s_dirty;                   /* the list on the card is out of date */
static uint32_t  s_running;                 /* id, 0 = none */
static bool      s_cancel;                  /* the running one has been taken off the list */
static uint32_t  s_got;                     /* messages so far */

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

static void tell(uint32_t id, job_state_t st, bool library)
{
    td_job_ev_t e = { .id = id, .state = (uint8_t)st, .library = library };
    td_post(TD_EVT_JOBS, &e, sizeof e);
}

static job_t *find(uint32_t id) { for (uint32_t i = 0; i < s_n; i++) if (s_jobs[i].id == id) return &s_jobs[i]; return NULL; }

static void drop(uint32_t i)                /* lock held */
{
    s_n--;
    memmove(s_jobs + i, s_jobs + i + 1, (s_n - i) * sizeof *s_jobs);
    s_dirty = true;
}

/* ---- the list on the card ---- */
typedef struct { uint32_t magic, version, size, n, next_id, paused; } head_t;

static void save(void)
{
    if (!s_dirty) return;
    FILE *f = fopen(LIST_FILE ".tmp", "wb");
    if (!f) return;
    const head_t h = { MAGIC, VERSION, sizeof(job_t), s_n, s_next_id, s_paused };
    bool ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(s_jobs, sizeof *s_jobs, s_n, f) == s_n;
    if (fflush(f) != 0 || fsync(fileno(f)) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    if (ok) { remove(LIST_FILE); ok = rename(LIST_FILE ".tmp", LIST_FILE) == 0; }
    if (ok) s_dirty = false;                /* else again after the next change */
}

static void load(void)
{
    FILE *f = fopen(LIST_FILE, "rb");
    if (!f) f = fopen(LIST_FILE ".tmp", "rb");              /* cut off between remove and rename */
    if (!f) return;
    head_t h;
    if (fread(&h, sizeof h, 1, f) == 1 && h.magic == MAGIC && h.version == VERSION && h.size == sizeof(job_t) && h.n <= JOBS_MAX
        && fread(s_jobs, sizeof *s_jobs, h.n, f) == h.n) {
        s_n = h.n;
        s_next_id = h.next_id ? h.next_id : 1;
        s_paused = h.paused != 0;
        for (uint32_t i = 0; i < s_n; i++) {
            job_t *j = &s_jobs[i];
            j->src[sizeof j->src - 1] = j->dst[sizeof j->dst - 1] = 0;
            if (j->id >= s_next_id) s_next_id = j->id + 1;
            if (j->state != JOB_DONE && j->state != JOB_FAILED) { j->state = JOB_WAITING; j->permille = 0; }     /* cut off: from the start */
        }
    }
    fclose(f);
}

/* ---- what is to be deleted ---- */
/* the files a JOB_DELETE is about: one song, or what is left of a tape's list */
static uint32_t doomed(const job_t *j, char ***paths)
{
    if (j->dst[0]) {
        char tmp[sizeof j->src + 4];
        snprintf(tmp, sizeof tmp, "%s.tmp", j->src);
        if (!rf_exists(j->src) && rf_exists(tmp)) rename(tmp, j->src);      /* cut off in write_list, between remove and rename: the new one is whole */
        return playlist_paths(TD_TAPE_DIR, j->src, paths);
    }
    *paths = malloc(sizeof **paths);
    if (*paths && !(**paths = strdup(j->src))) { free(*paths); *paths = NULL; }
    return *paths ? 1 : 0;
}

/* out of sight, and out of every job that waits for one of them */
static void hide(const job_t *j)
{
    char **p;
    const uint32_t n = doomed(j, &p);
    library_remove_all(p, n);
    lock();
    for (uint32_t i = s_n; i-- > 0;) {
        const job_t *o = &s_jobs[i];
        if (o->kind == JOB_DELETE || o->state > JOB_RUNNING) continue;
        for (uint32_t k = 0; k < n; k++) {
            if (strcmp(o->src, p[k])) continue;
            if (o->id == s_running) s_cancel = true;
            drop(i);
            break;
        }
    }
    unlock();
    playlist_paths_free(p, n);
}

/* the user has changed their mind, or it can't be done: what is still there is in the library again */
static void bring_back(const job_t *j)
{
    char **p;
    const uint32_t n = doomed(j, &p);
    for (uint32_t i = 0; i < n; i++) if (rf_exists(p[i])) library_add(p[i]);
    playlist_paths_free(p, n);
    if (!j->dst[0]) return;
    char to[300];
    snprintf(to, sizeof to, TD_TAPE_DIR "/%s.m3u8", j->dst);
    rf_playlists_lock(true);
    if (!rf_exists(to) && rename(j->src, to) != 0) ESP_LOGE(TAG, "%s couldn't be put back", j->dst);
    rf_playlists_lock(false);
    playlist_touched();
}

/* ---- messages ---- */
static void add(job_t *j)
{
    if (j->kind == JOB_LABEL) {
        for (uint32_t i = 0; i < s_n; i++) {                 /* changed their mind: only the last one counts */
            if (s_jobs[i].kind != JOB_LABEL || strcmp(s_jobs[i].src, j->src)) continue;
            lock(); drop(i); unlock();
            break;
        }
    }
    for (uint32_t i = 0; i < s_n; i++)                       /* asked for twice */
        if (j->kind != JOB_EFFECTS && s_jobs[i].kind == j->kind && s_jobs[i].state <= JOB_RUNNING && !strcmp(s_jobs[i].src, j->src)) return;
    lock();
    if (s_n == JOBS_MAX) for (uint32_t i = 0; i < s_n; i++) if (s_jobs[i].state == JOB_DONE) { drop(i); break; }
    bool ok = s_n < JOBS_MAX;
    if (ok) {
        j->id = s_next_id++;
        j->state = JOB_WAITING;
        j->error = 0;
        j->permille = 0;
        if (j->kind != JOB_DOUBLE && j->kind != JOB_LABEL && j->kind != JOB_DELETE) j->dst[0] = 0;
        j->source_deleted = false;
        s_jobs[s_n++] = *j;
        s_dirty = true;
    }
    unlock();
    if (ok && j->kind == JOB_LABEL) library_label(j->src, j->dst, j->dst + strlen(j->dst) + 1, false);   /* shown at once */
    if (ok && j->kind == JOB_DELETE) hide(j);
    if (ok) { tell(j->id, JOB_WAITING, j->kind == JOB_LABEL || j->kind == JOB_DELETE); return; }
    ESP_LOGW(TAG, "the list is full");
    if (j->kind == JOB_DELETE && j->dst[0]) bring_back(j);
    tell(0, JOB_FAILED, j->kind == JOB_DELETE);
}

static void handle(msg_t *m)
{
    job_t *j = m->id ? find(m->id) : NULL;
    switch (m->kind) {
    case M_ADD:
        add(m->job);
        free(m->job);
        break;
    case M_CANCEL:
        if (!j) break;
        if (j->id == s_running) s_cancel = true;
        const bool back = j->kind == JOB_DELETE;
        if (back) bring_back(j);
        lock(); drop((uint32_t)(j - s_jobs)); unlock();
        tell(m->id, JOB_GONE, back);
        break;
    case M_RETRY:
        if (!j || j->state != JOB_FAILED) break;
        lock(); j->state = JOB_WAITING; j->error = 0; j->permille = 0; unlock();
        s_dirty = true;
        if (j->kind == JOB_DELETE) hide(j);
        tell(m->id, JOB_WAITING, true);
        break;
    case M_CLEAR:
        lock();
        for (uint32_t i = s_n; i-- > 0;) if (s_jobs[i].state == JOB_DONE) drop(i);
        unlock();
        tell(0, JOB_GONE, false);
        break;
    case M_PAUSE:
        s_paused = m->id != 0;
        s_dirty = true;
        tell(0, JOB_WAITING, false);
        break;
    }
}

static void read_messages(TickType_t wait)
{
    static awake_t *awake;
    msg_t m;
    /* the idle task has to run now and then: the watchdog waits for it. (With its priority, 0, half of the free time would be its) */
    static TickType_t slept;
    if (!wait && xTaskGetTickCount() - slept >= pdMS_TO_TICKS(100)) wait = 1;
    const bool sleeps = wait != 0;
    do awake_keep(&awake, "workbench", jobs_busy());        /* everything that changes it happens on this task */
    while (xQueueReceive(s_msgs, &m, wait) == pdTRUE && (handle(&m), s_got++, wait = 0, true));
    if (sleeps) slept = xTaskGetTickCount();
    save();
}

/* ---- keeping out of the way ---- */
/* The processor belongs to everybody else first, by priority. The card doesn't know of priorities: it is asked for small pieces, and
 * not while it is busy. */
static void card_is_free(void) { while (!disk_free() && !s_cancel) read_messages(pdMS_TO_TICKS(20)); }

/* returns when there's nothing in the way. false: the job isn't wanted any more */
static bool gate(void)
{
    read_messages(0);
    if (s_paused && !s_cancel) {
        s_hold = HOLD_PAUSED;
        tell(s_running, JOB_RUNNING, false);
        while (s_paused && !s_cancel) read_messages(pdMS_TO_TICKS(100));
        s_hold = HOLD_NO;
        tell(s_running, JOB_RUNNING, false);
    }
    card_is_free();
    return !s_cancel;
}

static bool tick(void *ctx, uint32_t permille)
{
    TickType_t *told = ctx, now = xTaskGetTickCount();
    if (!gate()) return false;
    if (now - *told > pdMS_TO_TICKS(1000)) {
        *told = now;
        job_t *j = find(s_running);
        lock(); if (j) j->permille = (uint16_t)permille; unlock();
        tell(s_running, JOB_RUNNING, false);
    }
    return true;
}

/* ---- one job ---- */
static bool duration(const char *path, uint32_t *ms)
{
    media_info_t *mi = malloc(sizeof *mi);
    bool ok = mi && media_probe(path, mi) == 0 && mi->duration_ms;
    if (ok) *ms = mi->duration_ms;
    free(mi);
    return ok;
}

/* "dir/stem" and what comes after it */
static bool name_next_to(const char *src, const char *suffix, const char *ext, char *out, size_t cap)
{
    const char *slash = strrchr(src, '/'), *dot = strrchr(src, '.');
    if (!slash || !dot || dot < slash) return false;
    char dir[LIB_PATH_MAX], stem[200];
    snprintf(dir, sizeof dir, "%.*s", (int)(slash - src), src);
    snprintf(stem, sizeof stem, "%.*s%s", (int)(dot - slash - 1), slash + 1, suffix);
    return rf_unique_path(out, cap, dir, stem, ext) == 0;
}

static bool is_open(uint32_t id) { return id != LIB_NONE && (player_current_id() == id || player_copy_id() == id); }

/* The copy is in the library: put it in the source's place, and only then let go of the source. */
static bool replace_source(const job_t *j)
{
    if (playlist_replace(TD_TAPE_DIR, j->src, j->dst) < 0) { ESP_LOGE(TAG, "a playlist couldn't be changed: %s stays", j->src); return false; }
    uint32_t id = library_find(j->src);
    library_remove(j->src);                                  /* from here on nobody can start to play it */
    while (is_open(id)) {
        s_hold = HOLD_PLAYBACK;                              /* it is being listened to: until the song is over */
        read_messages(pdMS_TO_TICKS(500));
        if (s_cancel) { library_add(j->src); s_hold = HOLD_NO; return false; }
    }
    s_hold = HOLD_NO;
    /* somebody may be reading its cover or lyrics just now: FatFs doesn't delete what is open */
    for (int i = 0; i < 50; i++) {
        if (remove(j->src) == 0) return true;
        read_messages(pdMS_TO_TICKS(100));
    }
    ESP_LOGE(TAG, "%s can't be deleted", j->src);
    library_add(j->src);
    return false;
}

static void set_done(uint32_t id, job_state_t st, rn_result_t err, bool deleted)
{
    job_t *j = find(id);
    if (j) {
        lock();
        j->state = (uint8_t)st;
        j->error = (uint8_t)err;
        j->permille = st == JOB_DONE ? 1000 : 0;
        j->source_deleted = deleted;
        unlock();
        s_dirty = true;
    }
    save();
    tell(id, j ? st : JOB_GONE, st == JOB_DONE);
}

static void run(const job_t *job)
{
    static job_t j IN_PSRAM;                                          /* a copy: the list may move while we work */
    j = *job;
    s_running = j.id;
    s_cancel = false;
    lock(); find(j.id)->state = JOB_RUNNING; unlock();
    s_dirty = true;
    tell(j.id, JOB_RUNNING, false);

    if (j.kind == JOB_DOUBLE) {
        uint32_t ms;
        if (!gate()) { s_running = 0; save(); return; }
        rn_result_t e = strcmp(j.src, j.dst) && duration(j.dst, &ms) && library_find(j.dst) != LIB_NONE ? RN_OK : RN_ERR_READ;      /* nothing goes unless the other is sound */
        if (e == RN_OK && rf_exists(j.src) && !replace_source(&j)) e = RN_ERR_WRITE;
        set_done(j.id, e == RN_OK ? JOB_DONE : JOB_FAILED, e, e == RN_OK);
        s_running = 0;
        return;
    }

    static const char *const exts[] = { [RN_TO_OPUS] = "opus", [RN_TO_WAV] = "wav", [RN_TO_FLAC] = "flac" };
    const rn_to_t to = j.to <= RN_TO_FLAC ? (rn_to_t)j.to : RN_TO_OPUS;
    const char *ext = exts[to];
    char tmp[sizeof DIR_TMP + 16];
    snprintf(tmp, sizeof tmp, DIR_TMP "/work.%s", ext);
    rn_result_t rc = RN_OK;
    /* dst is written down before the file gets that name: if it is there, only the end is missing */
    if (!j.dst[0] || !rf_exists(j.dst)) {
        TickType_t told = xTaskGetTickCount();
        if (!gate()) rc = RN_STOPPED;
        else if (j.kind == JOB_CONVERT) rc = render_convert(j.src, tmp, to, j.kbps, tick, &told);
        else if (j.kind == JOB_SPEECH) rc = render_speech(j.src, tmp, to, j.kbps, tick, &told);
        else if (j.kind == JOB_VOCALS) {
            char *words = lyrics_text(j.src);
            rc = render_vocals(j.src, tmp, words, tick, &told);
            free(words);
        }
        else rc = render_effects(j.src, tmp, to, j.kbps, &j.fx, tick, &told);
        /* read it back: a copy that isn't as long as its source is no copy */
        uint32_t was = 0, is = 0;
        if (rc == RN_OK && (!duration(tmp, &is) || !duration(j.src, &was) || (j.kind == JOB_CONVERT && (is + 30 < was || is > was + 30)))) {
            ESP_LOGE(TAG, "%s: %u ms became %u", j.src, (unsigned)was, (unsigned)is);
            rc = RN_ERR_WRITE;
        }
        if (rc == RN_OK && !name_next_to(j.src, j.kind == JOB_EFFECTS ? " (edited)" : j.kind == JOB_SPEECH ? " (speech)" : j.kind == JOB_VOCALS ? ".karaoke" : "", ext, j.dst, sizeof j.dst)) rc = RN_ERR_WRITE;
        if (rc == RN_OK) {
            job_t *l = find(j.id);
            lock(); if (l) memcpy(l->dst, j.dst, sizeof l->dst); unlock();
            s_dirty = true;
            save();
            if (rename(tmp, j.dst) != 0) rc = RN_ERR_WRITE;
        }
        if (rc != RN_OK) remove(tmp);
    }
    if (rc == RN_STOPPED) { s_running = 0; save(); return; }
    bool ok = rc == RN_OK, deleted = false;
    if (ok && library_add(j.dst) == LIB_NONE) { ok = false; rc = RN_ERR_READ; }
    if (ok) library_made_from(j.dst, j.src, j.kind == JOB_CONVERT || j.kind == JOB_VOCALS);
    if (ok && j.kind == JOB_CONVERT && j.delete_source && rf_exists(j.src)) deleted = replace_source(&j);
    else if (ok && j.kind == JOB_CONVERT && j.delete_source) { library_remove(j.src); deleted = true; }
    /* named while it was being converted: that goes for the copy that stays */
    if (deleted) for (uint32_t i = 0; i < s_n; i++) {
        if (s_jobs[i].kind != JOB_LABEL || s_jobs[i].state != JOB_WAITING || strcmp(s_jobs[i].src, j.src)) continue;
        lock(); memcpy(s_jobs[i].src, j.dst, sizeof j.dst); unlock();
        library_label(s_jobs[i].src, s_jobs[i].dst, s_jobs[i].dst + strlen(s_jobs[i].dst) + 1, false);
        s_dirty = true;
    }
    if (!ok) ESP_LOGE(TAG, "%s: failed (%d)", j.src, rc);
    set_done(j.id, ok ? JOB_DONE : JOB_FAILED, rc, deleted);
    s_running = 0;
}

/* false: it is being played, or read */
static bool delete_file(const char *path, bool *played)
{
    const uint32_t id = player_current_id(), copy = player_copy_id();
    if ((id != LIB_NONE && library_is_at(id, path)) || (copy != LIB_NONE && library_is_at(copy, path))) { *played = true; return false; }
    library_remove(path);                                    /* a scan may have found it again */
    if (remove(path) == 0) library_remove(path);
    return !rf_exists(path);
}

/* what is left of a tape's list */
static bool write_list(const char *file, char *const *paths, uint32_t n)
{
    char tmp[270];
    snprintf(tmp, sizeof tmp, "%s.tmp", file);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = true;
    for (uint32_t i = 0; i < n && ok; i++) ok = fprintf(f, "%s\n", paths[i]) > 0;
    if (fflush(f) != 0 || fsync(fileno(f)) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    if (ok) { remove(file); ok = rename(tmp, file) == 0; }
    else remove(tmp);
    return ok;
}

/* the list isn't needed any more. First what a power cut may have left half written, or it would pass for the list */
static bool drop_list(const char *file)
{
    char tmp[270];
    snprintf(tmp, sizeof tmp, "%s.tmp", file);
    remove(tmp);
    return remove(file) == 0;
}

/* A few files of job i. Those that are gone leave its list at once: a new recording may get the name of one, and has to stay.
 * NOW: there is more to do, LATER: the rest is busy */
typedef enum { DEL_DONE, DEL_NOW, DEL_LATER, DEL_FAILED } del_t;
static del_t delete_some(uint32_t i)
{
    static job_t j IN_PSRAM;                                          /* a copy, as in run */
    j = s_jobs[i];
    char **p;
    const uint32_t n = doomed(&j, &p), some = n < DELETE_AT_ONCE ? n : DELETE_AT_ONCE;
    char *busy[DELETE_AT_ONCE], *gone[DELETE_AT_ONCE];
    uint32_t nbusy = 0, ngone = 0;
    bool played = false;
    for (uint32_t k = 0; k < some; k++) {
        if (delete_file(p[k], &played)) gone[ngone++] = p[k];
        else busy[nbusy++] = p[k];
    }
    if (playlist_drop(TD_TAPE_DIR, gone, ngone) < 0) ESP_LOGW(TAG, "a tape still lists a deleted song");      /* it is skipped there */
    /* the busy ones to the end */
    const uint32_t left = n - ngone;
    memmove(p, p + some, (n - some) * sizeof *p);
    memcpy(p + (n - some), busy, nbusy * sizeof *p);
    for (uint32_t k = 0; k < ngone; k++) free(gone[k]);
    bool ok = true;
    if (j.dst[0] && ngone) ok = left ? write_list(j.src, p, left) : drop_list(j.src);
    else if (j.dst[0] && !n) drop_list(j.src);
    playlist_paths_free(p, left);
    if (!left) return DEL_DONE;
    if (ngone && ok) return DEL_NOW;
    if (ngone || played) return DEL_LATER;
    lock(); const bool enough = ++s_jobs[i].permille >= DELETE_TRIES; unlock();
    return enough ? DEL_FAILED : DEL_LATER;
}

/* Goes over what is to be deleted. Returns how long to wait before the next time. */
static TickType_t deletes(void)
{
    const deck_state_t st = app_state_get();
    const bool taping = st == DECK_RECORDING || st == DECK_REC_PAUSED || recorder_radio();
    TickType_t wait = portMAX_DELAY;
    for (uint32_t i = 0; i < s_n;) {
        const uint32_t id = s_jobs[i].id;
        if (s_jobs[i].kind != JOB_DELETE || s_jobs[i].state != JOB_WAITING) { i++; continue; }
        const del_t r = taping ? DEL_LATER : delete_some(i);
        if (r == DEL_DONE) { lock(); drop(i); unlock(); tell(id, JOB_GONE, true); continue; }
        if (r == DEL_NOW) wait = 0;
        else if (r == DEL_LATER && wait) wait = pdMS_TO_TICKS(LABEL_AGAIN_MS);
        else if (r == DEL_FAILED) {
            static job_t j IN_PSRAM;
            j = s_jobs[i];
            ESP_LOGE(TAG, "%s can't be deleted", j.src);
            char **p;                                        /* the tape stays off, its songs come back; RETRY finds them in the list */
            const uint32_t n = doomed(&j, &p);
            for (uint32_t k = 0; k < n; k++) if (rf_exists(p[k])) library_add(p[k]);
            playlist_paths_free(p, n);
            set_done(id, JOB_FAILED, RN_ERR_WRITE, false);
        }
        i++;
    }
    save();
    return wait;
}

/* Goes once over the labels that wait; those whose file is busy stay. Returns whether any are left. */
static bool labels(void)
{
    const deck_state_t st = app_state_get();
    const bool taping = st == DECK_RECORDING || st == DECK_REC_PAUSED || recorder_radio();
    bool left = false;
    for (uint32_t i = 0; i < s_n;) {
        static job_t j IN_PSRAM;                                      /* a copy, as in run */
        j = s_jobs[i];
        if (j.kind != JOB_LABEL || j.state != JOB_WAITING) { i++; continue; }
        const char *place = j.dst + strlen(j.dst) + 1;
        const uint32_t id = library_find(j.src);
        te_result_t rc = TE_BUSY;
        if (!rf_exists(j.src)) rc = TE_OK;                   /* gone: nothing to label */
        else if (!taping && !is_open(id)) rc = tag_edit(j.src, JOURNAL, j.dst, place);
        if (rc == TE_BUSY) { left = true; i++; continue; }
        if (rc == TE_OK) {
            library_label(j.src, j.dst, place, true);
            lock(); drop(i); unlock();
            tell(j.id, JOB_GONE, true);
        } else {
            ESP_LOGE(TAG, "%s couldn't be labelled (%d)", j.src, rc);
            media_info_t *mi = malloc(sizeof *mi);           /* what the file says is what counts */
            if (mi && media_probe(j.src, mi) == 0 && mi->title[0]) library_label(j.src, mi->title, mi->place, true);
            free(mi);
            set_done(j.id, JOB_FAILED, rc == TE_ERROR ? RN_ERR_WRITE : RN_ERR_READ, false);
            i++;
        }
    }
    save();
    return left;
}

/* ---- when there is nothing on the bench ---- */
static bool print_on(void *ctx)
{
    const uint32_t *before = ctx;
    read_messages(0);
    while (!disk_free() && s_got == *before && !power_rest()) read_messages(pdMS_TO_TICKS(20));
    return s_got == *before && !power_rest();
}
/* false: there is nothing to do there either */
static bool prints(void)
{
    uint32_t before = s_got;
    s_cancel = false;
    power_work(true);
    /* On the chip a song takes half a minute to read and decode, a library hours: there the ear's prints come first, so it
     * can hear the songs as they are made, and the first kind of print after them. */
    const bool more = listener_first(print_on, &before) || listener_tables(print_on, &before)
#ifndef TD_NO_PRINTS                        /* the boards make neither kind (src/CMakeLists.txt): what is on the card stays */
#if defined(TD_SLICES) && (defined(ESP_PLATFORM) && !defined(__APPLE__))
                      || slicer_work(print_on, &before)
#endif
#endif
                      || printer_work(print_on, &before)      /* on a board: only looks after those it got from the others */
#ifndef TD_NO_PRINTS
#if defined(TD_SLICES) && (!defined(ESP_PLATFORM) || defined(__APPLE__))
                      || slicer_work(print_on, &before)
#endif
#endif
                      || listener_work(print_on, &before) || borrowed_work(print_on, &before);
    power_work(false);
    return more;
}

static void jobs_task(void *arg)
{
    (void)arg;
    disk_back();
    for (;;) {
        const job_t *next = NULL;
        TickType_t wait = deletes();
        if (labels() && wait) wait = pdMS_TO_TICKS(LABEL_AGAIN_MS);
        if (!wait) { read_messages(1); continue; }           /* a long tape: the screen may have something to say */
        for (uint32_t i = 0; i < s_n && !next; i++) if (s_jobs[i].state == JOB_WAITING && s_jobs[i].kind != JOB_LABEL && s_jobs[i].kind != JOB_DELETE) next = &s_jobs[i];
        s_hold = s_paused ? HOLD_PAUSED : HOLD_NO;
#ifdef TD_NO_WORKBENCH                      /* a job that an earlier version left waiting stays so: only labels and deleting are done */
        next = NULL;
#endif
        if (next && !s_paused) run(next);
        else if (s_paused || !prints()) read_messages(s_paused || wait < pdMS_TO_TICKS(LOOK_AGAIN_MS) ? wait : pdMS_TO_TICKS(LOOK_AGAIN_MS));
        read_messages(0);
    }
}

/* ---- any task ---- */
bool jobs_init(void)
{
    if (s_msgs) return true;
    if (rf_mkdirs(DIR_TMP)) return false;
    tag_edit_resume(JOURNAL);                                /* before anybody reads or plays that file */
    remove(DIR_TMP "/work.wav");
    remove(DIR_TMP "/work.opus");
    remove(DIR_TMP "/work.flac");
    s_lock = xSemaphoreCreateMutex();
    s_jobs = heap_caps_calloc(JOBS_MAX, sizeof *s_jobs, MALLOC_CAP_SPIRAM);
    s_msgs = xQueueCreate(16, sizeof(msg_t));
    if (!s_lock || !s_jobs || !s_msgs) return false;
    load();
    /* The lowest priority but the idle task's, on the player's core: it only gets what nobody else wants. */
    return xTaskCreatePinnedToCoreWithCaps(jobs_task, "jobs", STACK, NULL, 1, NULL, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
}

static bool send(msg_t m) { return s_msgs && xQueueSend(s_msgs, &m, pdMS_TO_TICKS(50)) == pdTRUE; }

bool jobs_add(const job_t *j)
{
#ifdef TD_NO_WORKBENCH                      /* the boards (src/CMakeLists.txt): nothing is converted or given effects there */
    (void)j;
    return false;
#endif
    job_t *c = heap_caps_malloc(sizeof *c, MALLOC_CAP_SPIRAM);
    if (!c) return false;
    *c = *j;
    if (send((msg_t){ .kind = M_ADD, .job = c })) return true;
    free(c);
    return false;
}
bool jobs_label(const char *path, const char *title, const char *place)
{
    job_t j = { .kind = JOB_LABEL };
    snprintf(j.src, sizeof j.src, "%s", path);
    snprintf(j.dst, TE_NAME, "%s", title);
    snprintf(j.dst + strlen(j.dst) + 1, TE_PLACE, "%s", place);
    return j.dst[0] && jobs_add(&j);
}
bool jobs_delete(const char *path)
{
    job_t j = { .kind = JOB_DELETE };
    return (size_t)snprintf(j.src, sizeof j.src, "%s", path) < sizeof j.src && jobs_add(&j);
}
bool jobs_delete_tape(const char *name)
{
    job_t j = { .kind = JOB_DELETE };
    char from[300];
    snprintf(from, sizeof from, TD_TAPE_DIR "/%s.m3u8", name);
    snprintf(j.dst, sizeof j.dst, "%s", name);
    /* moved away first: what is recorded on a tape of that name from now on is another tape */
    rf_playlists_lock(true);
    bool ok = false;
    for (unsigned i = 1; i < 1000 && !ok; i++) {
        snprintf(j.src, sizeof j.src, DIR_TMP "/tape%u.m3u8", i);
        if (rf_exists(j.src)) continue;
        ok = rename(from, j.src) == 0;
        break;
    }
    rf_playlists_lock(false);
    if (ok && !jobs_add(&j)) { rename(j.src, from); ok = false; }
    playlist_touched();
    return ok;
}
void jobs_cancel(uint32_t id)  { send((msg_t){ .kind = M_CANCEL, .id = id }); }
void jobs_retry(uint32_t id)   { send((msg_t){ .kind = M_RETRY, .id = id }); }
void jobs_clear_done(void)     { send((msg_t){ .kind = M_CLEAR }); }
void jobs_pause(bool on)       { send((msg_t){ .kind = M_PAUSE, .id = on }); }
bool jobs_paused(void)         { return s_paused; }
job_hold_t jobs_hold(void)     { return s_hold; }

bool jobs_busy(void)
{
    if (!s_lock || !s_jobs || s_paused) return false;
    bool any = false;
    lock();
    for (uint32_t i = 0; i < s_n && !any; i++) any = s_jobs[i].kind != JOB_LABEL && s_jobs[i].kind != JOB_DELETE && (s_jobs[i].state == JOB_WAITING || s_jobs[i].state == JOB_RUNNING);
    unlock();
    return any;
}

uint32_t jobs_list(job_t *out, uint32_t cap)
{
    if (!s_lock || !s_jobs) return 0;
    lock();
    uint32_t n = s_n < cap ? s_n : cap;
    memcpy(out, s_jobs, n * sizeof *out);
    unlock();
    return n;
}
