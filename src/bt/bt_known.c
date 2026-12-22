#include "bt/bt_known.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <string.h>

static struct { uint8_t n; known_t d[KNOWN_MAX]; } s;

static SemaphoreHandle_t lock(void)
{
    static _Atomic(SemaphoreHandle_t) m;
    static _Atomic bool read;
    if (!m) {                                /* the first two to ask may both make one: one of them stays */
        SemaphoreHandle_t mine = xSemaphoreCreateMutex(), none = NULL;
        if (!__atomic_compare_exchange_n((SemaphoreHandle_t *)&m, &none, mine, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) vSemaphoreDelete(mine);
    }
    xSemaphoreTake(m, portMAX_DELAY);
    if (!read) {
        nvs_handle_t h;
        size_t len = sizeof s;
        if (nvs_open("td", NVS_READONLY, &h) == ESP_OK) {
            if (nvs_get_blob(h, "known", &s, &len) != ESP_OK || len != sizeof s || s.n > KNOWN_MAX) memset(&s, 0, sizeof s);
            nvs_close(h);
        }
        for (int i = 0; i < s.n; i++) s.d[i].name[sizeof s.d[i].name - 1] = 0;
        read = true;
    }
    return m;
}

static void save(void)
{
    nvs_handle_t h;
    if (nvs_open("td", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "known", &s, sizeof s);
    nvs_commit(h);
    nvs_close(h);
}

static int find(const uint8_t bda[6], known_kind_t k)
{
    for (int i = 0; i < s.n; i++) if (s.d[i].kind == k && !memcmp(s.d[i].bda, bda, 6)) return i;
    return -1;
}

static void take_out(int i)
{
    memmove(&s.d[i], &s.d[i + 1], (size_t)(--s.n - i) * sizeof s.d[0]);
    memset(&s.d[s.n], 0, sizeof s.d[0]);
}

bool known_is(const uint8_t bda[6], known_kind_t k)
{
    SemaphoreHandle_t m = lock();
    const bool is = find(bda, k) >= 0;
    xSemaphoreGive(m);
    return is;
}

bool known_any(known_kind_t k)
{
    SemaphoreHandle_t m = lock();
    bool any = false;
    for (int i = 0; i < s.n; i++) any |= s.d[i].kind == k;
    xSemaphoreGive(m);
    return any;
}

bool known_add(const uint8_t bda[6], known_kind_t k, const char *name, uint8_t gone[6])
{
    known_t d = { .kind = k };
    memcpy(d.bda, bda, 6);
    if (name) snprintf(d.name, sizeof d.name, "%s", name);
    for (char *c = d.name; *c; c++) if ((unsigned char)*c < ' ') *c = ' ';
    bool full = false;
    SemaphoreHandle_t m = lock();
    int at = find(bda, k);
    if (at >= 0 && !d.name[0]) memcpy(d.name, s.d[at].name, sizeof d.name);
    if (at != 0 || memcmp(&s.d[0], &d, sizeof d)) {
        if (at < 0) {
            int n = 0, last = 0;
            for (int i = 0; i < s.n; i++) if (s.d[i].kind == k) { n++; last = i; }
            if (n >= KNOWN_EACH) {
                memcpy(gone, s.d[last].bda, 6);
                take_out(last);
                full = find(gone, k == KNOWN_PHONE ? KNOWN_SPEAKER : KNOWN_PHONE) < 0;
            }
        } else take_out(at);
        memmove(&s.d[1], &s.d[0], (size_t)s.n++ * sizeof s.d[0]);
        s.d[0] = d;
        save();
    }
    xSemaphoreGive(m);
    return full;
}

void known_forget(const uint8_t bda[6])
{
    SemaphoreHandle_t m = lock();
    const int was = s.n;
    for (int i = s.n - 1; i >= 0; i--) if (!memcmp(s.d[i].bda, bda, 6)) take_out(i);
    if (s.n != was) save();
    xSemaphoreGive(m);
}

int known_list(known_t out[KNOWN_MAX])
{
    SemaphoreHandle_t m = lock();
    const int n = s.n;
    memcpy(out, s.d, (size_t)n * sizeof s.d[0]);
    xSemaphoreGive(m);
    return n;
}
