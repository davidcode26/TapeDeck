/* How a board finds the others of its group and is found, as mac/bonjour.c does it for the apps. */
#if !defined(TD_APP) || defined(GROUP_FIND)
#include "net/group.h"
#include "app/psram.h"
#include "minimdns/mdns_ask.h"
#include "minimdns/mdns_say.h"
#include "net/net_wifi.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <arpa/inet.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SERVICE "_tapedeck._tcp.local"
#define LOOK_MS 3000

static _Atomic(SemaphoreHandle_t) s_lock;    /* s_say */
static ms_what_t        s_say;
static _Atomic uint32_t s_said;              /* goes up when that changes */
static TaskHandle_t     s_task;

static bool address(uint8_t ip[4])
{
    static net_info_t i IN_PSRAM;                     /* the answering task's: large */
    struct in_addr a;
    net_info(&i);
    if (i.state != NET_ONLINE || !inet_aton(i.ip, &a)) return false;
    memcpy(ip, &a, 4);
    return ip[0] != 0;
}
static bool same(void *arg) { return *(const uint32_t *)arg == s_said; }
static void say_task(void *arg)
{
    (void)arg;
    for (;;) {
        ms_what_t w;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        w = s_say;
        uint32_t as_of = s_said;
        xSemaphoreGive(s_lock);
        if (w.port) ms_serve(&w, address, same, &as_of); else ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

void group_show(const char *name, const char *tag, uint16_t port, uint16_t music)
{
    if (!s_lock && !(s_lock = xSemaphoreCreateMutex())) return;
    char m[8];
    snprintf(m, sizeof m, "%u", music);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memset(&s_say, 0, sizeof s_say);
    s_say.service = SERVICE;
    s_say.port = port;
    s_say.others = group_heard;
    snprintf(s_say.name, sizeof s_say.name, "%s", name);
    if (!ms_txt(&s_say, "group", tag) || !ms_txt(&s_say, "name", name) || !ms_txt(&s_say, "music", m)) s_say.port = 0;
    s_said++;
    xSemaphoreGive(s_lock);
    if (!s_task && port && xTaskCreatePinnedToCoreWithCaps(say_task, "group_say", 6144, NULL, 2, &s_task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) s_task = NULL;
    if (s_task) xTaskNotifyGive(s_task);
}

static bool goes_on(void *arg) { return ((bool (*)(void))arg)(); }
int group_look(const char *me, const char *tag, group_peer_t out[GROUP_MOST], bool (*go_on)(void))
{
    md_found_t *f = heap_caps_calloc(1, sizeof *f, MALLOC_CAP_SPIRAM);
    int n = 0;
    if (!f) return 0;
    f->service = SERVICE;
    md_browse(f, LOOK_MS, NULL, goes_on, (void *)go_on);
    for (int i = 0; i < f->n && n < GROUP_MOST; i++) {
        const md_service_t *s = &f->s[i];
        group_peer_t p = { .port = s->port };
        char t[SHARE_TAG], m[8] = "";
        if (!s->port || !s->ip[0] || !md_txt(s, "group", t, sizeof t) || strcmp(t, tag) || !md_txt(s, "name", p.name, sizeof p.name) || !p.name[0] || !strcmp(p.name, me)) continue;
        if (md_txt(s, "music", m, sizeof m)) p.music = (uint16_t)strtoul(m, NULL, 10);
        memcpy(p.ip, s->ip, 4);
        snprintf(p.host, sizeof p.host, "%.63s", s->host);
        out[n++] = p;
    }
    heap_caps_free(f);
    return n;
}
#endif
