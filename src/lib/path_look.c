#include "app/psram.h"
#include "lib/path_look.h"
#include "lib/search.h"
#include "songid/song_id.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define AT_ONCE 64                                           /* so many paths, and it looks whether the text is another one */
static SemaphoreHandle_t s_lock, s_go;
static TaskHandle_t s_task;
/* under the lock */
static char     s_typed[LIB_PATH_MAX] IN_PSRAM, s_root[LIB_PATH_MAX] IN_PSRAM;
static uint32_t s_text, s_news = 1;                          /* count up: another text, another list */
static bool     s_done;
static path_look_t *s_have;
static int      s_n;

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

typedef struct { uint32_t text; char plain[LIB_PATH_MAX]; bool slash; } want_t;
static void want_now(want_t *w)                              /* locked */
{
    const size_t n = strlen(s_typed);
    w->text = s_text;
    w->slash = n && s_typed[n - 1] == '/';
    text_plain(w->plain, sizeof w->plain, s_typed);
}
static void drop(int i) { memmove(&s_have[i], &s_have[i + 1], (size_t)(--s_n - i) * sizeof *s_have); s_news++; }
/* false: there is no place that anything could still take */
static bool put(const char *path, size_t n, bool folder)     /* locked */
{
    int file = -1;
    for (int i = 0; i < s_n; i++) {
        if (s_have[i].folder == folder && !strncmp(s_have[i].path, path, n) && !s_have[i].path[n]) return true;       /* the folder of many, or it was kept */
        if (!s_have[i].folder) file = i;
    }
    if (s_n == PATH_LOOKS) {
        if (file < 0) return false;
        if (!folder) return true;
        drop(file);
    }
    s_have[s_n].folder = folder;
    memcpy(s_have[s_n].path, path, n);
    s_have[s_n++].path[n] = 0;
    s_news++;
    return true;
}
/* Once around, or until there is enough. false: something else is typed now */
static bool around(const want_t *w, uint32_t *at)
{
    char path[LIB_PATH_MAX];
    const uint32_t from = *at;
    bool wrapped = false;
    for (int k = 1;; k++) {
        uint64_t file;
        uint32_t ms;
        const uint32_t id = library_next_file(*at, &file, &ms);
        if (id == LIB_NONE || (wrapped && id >= from)) {
            if (wrapped || !from) { if (id == LIB_NONE) *at = 0; return true; }
            wrapped = true;
            *at = 0;
            continue;
        }
        *at = id + 1;
        const char *p = search_path_own(library_path(id, path), s_root);
        const size_t n = search_path(p, w->plain, w->slash);
        if (!n && k % AT_ONCE) continue;
        lock();
        const bool same = w->text == s_text, room = !same || !n || put(p, n, p[n] == '/');
        unlock();
        if (!same) return false;
        if (!room) return true;
        if (k % (16 * AT_ONCE) == 0) vTaskDelay(1);          /* others want to do something, too */
    }
}
static void look_task(void *arg)
{
    static want_t w IN_PSRAM;
    uint32_t at = 0;
    (void)arg;
    for (;;) {
        xSemaphoreTake(s_go, portMAX_DELAY);
        lock();
        bool more = !s_done;                                 /* what woke it may have been seen to in the last round */
        unlock();
        while (more) {
            lock();
            want_now(&w);
            for (int i = s_n; i-- > 0;) {                    /* what still fits stays where it is */
                const char *p = s_have[i].path;
                if (!*w.plain || search_path(p, w.plain, w.slash) != strlen(p)) drop(i);
            }
            unlock();
            if (*w.plain) {
                library_reading(true);
                more = !around(&w, &at);
                library_reading(false);
            } else more = false;
            lock();
            if (w.text != s_text) more = true;
            else { s_done = true; s_news++; }
            unlock();
        }
    }
}

bool path_look(const char *root, const char *typed)
{
    if (!typed) typed = "";
    if (!s_task) {
        if (!*typed) return true;
        if (!s_lock) s_lock = xSemaphoreCreateMutex();
        if (!s_go) s_go = xSemaphoreCreateBinary();
        if (!s_have) s_have = heap_caps_calloc(PATH_LOOKS, sizeof *s_have, MALLOC_CAP_SPIRAM);
        if (!s_lock || !s_go || !s_have) return false;
        if (xTaskCreatePinnedToCoreWithCaps(look_task, "path_look", 8192, NULL, 1, &s_task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) { s_task = NULL; return false; }
    }
    lock();
    if (!*s_root) snprintf(s_root, sizeof s_root, "%s", root);
    if (strcmp(s_typed, typed)) {
        snprintf(s_typed, sizeof s_typed, "%s", typed);
        s_text++;
        s_done = false;
        xSemaphoreGive(s_go);
    }
    unlock();
    return true;
}

static int by_name(const void *a, const void *b)
{
    const path_look_t *x = a, *y = b;
    return x->folder != y->folder ? y->folder - x->folder : strcasecmp(x->path, y->path);
}
int path_look_have(path_look_t out[PATH_LOOKS], uint32_t *seen, bool *done)
{
    *done = false;
    if (!s_task) return -1;
    lock();
    const int n = s_news == *seen ? -1 : s_n;
    if (n > 0) memcpy(out, s_have, (size_t)n * sizeof *out);
    *seen = s_news;
    *done = s_done;
    unlock();
    if (n > 1) qsort(out, (size_t)n, sizeof *out, by_name);
    return n;
}
