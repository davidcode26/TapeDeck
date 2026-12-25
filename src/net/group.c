#include "net/group.h"
#include "app/app_events.h"
#include "lib/device.h"
#include "lib/extras.h"
#include "lib/history.h"
#include "net/net_hold.h"
#include "net/net_wifi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

static const char *TAG = "group";
#define STACK    (10 * 1024)
#define EVERY_S  60
#define CALL_S   4                           /* whoever doesn't pick up by then isn't there: a phone that sleeps, say */
#define QUIET_S  15                          /* a connection that says nothing for so long is over */

static SemaphoreHandle_t s_lock;             /* everything down to s_fetched */
static char          s_root[128];
static uint8_t       s_key[SEAL_KEY];
static group_info_t  s_info;                 /* without state and ago_s */
static bool          s_trouble;
static int64_t       s_fetched;              /* us; 0: not yet */

static _Atomic bool  s_in, s_net, s_rest, s_busy;
static bool there(void) { return s_in && s_net && !s_rest; }
static _Atomic uint32_t s_asked;             /* goes up with every change of the group */
static TaskHandle_t  s_asks, s_answers;
static net_hold_t   *s_hold;                 /* the asking task's */

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }
static void tell(uint8_t news) { td_post(TD_EVT_GROUP, &news, sizeof news); }

/* ---- a connection ---- */
typedef struct { int fd; uint32_t asked; int quiet_s; } wire_t;
static bool ready(const wire_t *w, bool out)                               /* a second at a time, so that leaving doesn't have to wait */
{
    for (int i = 0; i < w->quiet_s; i++) {
        if (!there() || w->asked != s_asked) return false;
        fd_set f;
        FD_ZERO(&f);
        FD_SET(w->fd, &f);
        struct timeval t = { .tv_sec = 1 };
        const int r = select(w->fd + 1, out ? NULL : &f, out ? &f : NULL, NULL, &t);
        if (r > 0) return true;
        if (r < 0 && errno != EINTR) return false;
    }
    return false;
}
static bool wire_read(void *arg, void *buf, size_t n)
{
    const wire_t *w = arg;
    for (uint8_t *b = buf; n;) {
        if (!ready(w, false)) return false;
        const ssize_t k = recv(w->fd, b, n, 0);
        if (k == 0 || (k < 0 && errno != EAGAIN && errno != EINTR)) return false;
        if (k > 0) { b += k; n -= (size_t)k; }
    }
    return true;
}
static bool wire_write(void *arg, const void *buf, size_t n)
{
    const wire_t *w = arg;
    for (const uint8_t *b = buf; n;) {
        if (!ready(w, true)) return false;
        const ssize_t k = send(w->fd, b, n, 0);
        if (k < 0 && errno != EAGAIN && errno != EINTR) return false;
        if (k > 0) { b += k; n -= (size_t)k; }
    }
    return true;
}
static void by_chance(void *b, size_t n) { esp_fill_random(b, n); }
static void no_waiting(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); }
static share_t *new_share(void) { return heap_caps_malloc(sizeof(share_t), MALLOC_CAP_SPIRAM); }

/* ---- answering ---- */
static void answer_task(void *arg)
{
    (void)arg;
    int fd = -1;
    uint32_t asked = 0;
    for (;;) {
        if (fd >= 0 && (!there() || asked != s_asked)) { close(fd); fd = -1; group_show("", "", 0); }
        if (!there()) { vTaskDelay(pdMS_TO_TICKS(500)); continue; }
        char me[40], tag[SHARE_TAG], root[128];
        uint8_t key[SEAL_KEY];
        lock();
        asked = s_asked;
        memcpy(key, s_key, sizeof key);
        snprintf(me, sizeof me, "%s", s_info.me);
        snprintf(root, sizeof root, "%s", s_root);
        unlock();
        share_tag(key, tag);
        if (fd < 0) {
            struct sockaddr_in a = { .sin_family = AF_INET };
            socklen_t n = sizeof a;
            fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 2) || getsockname(fd, (struct sockaddr *)&a, &n)) {
                if (fd >= 0) close(fd);
                fd = -1;
                vTaskDelay(pdMS_TO_TICKS(3000));
                continue;
            }
            no_waiting(fd);
            group_show(me, tag, ntohs(a.sin_port));
            ESP_LOGI(TAG, "%s answers at port %d", me, ntohs(a.sin_port));
        }
        fd_set f;
        FD_ZERO(&f);
        FD_SET(fd, &f);
        struct timeval t = { .tv_sec = 1 };
        const int r = select(fd + 1, &f, NULL, NULL, &t);
        if (r == 0) continue;
        wire_t w = { .fd = r > 0 ? accept(fd, NULL, NULL) : -1, .asked = asked, .quiet_s = QUIET_S };
        if (w.fd < 0) {                      /* iOS takes the socket away from an app that sleeps: a new one */
            if (r < 0 || (errno != EAGAIN && errno != EINTR && errno != ECONNABORTED)) { close(fd); fd = -1; group_show("", "", 0); vTaskDelay(pdMS_TO_TICKS(500)); }
            continue;
        }
#ifdef SO_NOSIGPIPE
        setsockopt(w.fd, SOL_SOCKET, SO_NOSIGPIPE, &(int){ 1 }, sizeof(int));
#endif
        no_waiting(w.fd);
        share_t *s = new_share();
        if (s) {
            bool news;
            const share_end_t e = share_answer(s, &(share_io_t){ wire_read, wire_write, by_chance, &w }, key, root, me, &news);
            if (e == SHARE_STRANGER) ESP_LOGW(TAG, "a stranger asked");
            else if (news) group_now();
        }
        heap_caps_free(s);
        close(w.fd);
    }
}

/* ---- asking ---- */
static uint32_t own_news(void) { return history_own() + extras_own(); }
static uint32_t s_look_asked;
static bool look_on(void) { return there() && s_look_asked == s_asked; }

static share_end_t ask(const group_peer_t *p, const uint8_t *key, const char *root, const char *me, uint32_t asked, bool news, share_got_t *got)
{
    memset(got, 0, sizeof *got);
    wire_t w = { .fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP), .asked = asked, .quiet_s = CALL_S };
    if (w.fd < 0) return SHARE_BROKE_OFF;
    no_waiting(w.fd);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(p->port) };
    memcpy(&a.sin_addr, p->ip, 4);
    share_end_t e = SHARE_BROKE_OFF;
    int err = 0;
    socklen_t n = sizeof err;
    const bool connected = connect(w.fd, (struct sockaddr *)&a, sizeof a) == 0 || (errno == EINPROGRESS && ready(&w, true) && getsockopt(w.fd, SOL_SOCKET, SO_ERROR, &err, &n) == 0 && !err);
    w.quiet_s = QUIET_S;
    share_t *s = connected ? new_share() : NULL;
    if (s) e = share_ask(s, &(share_io_t){ wire_read, wire_write, by_chance, &w }, key, root, me, news, got);
    heap_caps_free(s);
    close(w.fd);
    return e;
}

static void on_net(bool up, void *arg)
{
    (void)arg;
    s_net = up;
    ESP_LOGI(TAG, "network: %d", up);
    if (s_asks) xTaskNotifyGive(s_asks);
}

static void ask_task(void *arg)
{
    (void)arg;
    static group_peer_t peer[GROUP_MOST];    /* this task's */
    uint32_t told = UINT32_MAX;              /* own() when the others heard of it */
    for (;;) {
        if (s_in && !s_hold) s_hold = net_acquire(on_net, NULL);
        if (!s_in && s_hold) { net_release(s_hold); s_hold = NULL; s_net = false; }
        if (!there()) { tell(0); ulTaskNotifyTake(pdTRUE, portMAX_DELAY); continue; }
        char me[40], tag[SHARE_TAG], root[128];
        uint8_t key[SEAL_KEY];
        lock();
        const uint32_t asked = s_look_asked = s_asked;
        memcpy(key, s_key, sizeof key);
        snprintf(me, sizeof me, "%s", s_info.me);
        snprintf(root, sizeof root, "%s", s_root);
        unlock();
        share_tag(key, tag);
        s_busy = true;
        const int n = group_look(me, tag, peer, look_on);
        ESP_LOGI(TAG, "%d others here", n);
        const uint32_t own = own_news();
        uint8_t news = 0;
        bool bad = false, good = false, more = false;
        for (int i = 0; i < n && look_on(); i++) {
            share_got_t got;
            const share_end_t e = ask(&peer[i], key, root, me, asked, own != told, &got);
            ESP_LOGI(TAG, "%s: %d, %u files, %u bytes, %u covers and lyrics", peer[i].name, e, (unsigned)got.files, (unsigned)got.bytes, (unsigned)got.extras);
            news |= (uint8_t)((got.bytes != 0) | (got.extras != 0) << 1);
            more |= got.more;
            if (e == SHARE_OK) good = true; else bad = true;
        }
        if (good && !bad) told = own;
        s_busy = false;
        lock();
        if (asked == s_asked) {
            s_info.n = n;
            for (int i = 0; i < n; i++) snprintf(s_info.name[i], sizeof s_info.name[i], "%s", peer[i].name);
            s_trouble = bad && !good;
            if (good) s_fetched = esp_timer_get_time();
        }
        unlock();
        tell(news);
        for (int i = 0; !more && i < EVERY_S / 2 && own_news() == own && !ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2000)); i++) {}
    }
}

/* ---- from the outside ---- */
static void save(const char *code)
{
    nvs_handle_t h;
    if (nvs_open("group", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_str(h, "code", code) != ESP_OK || nvs_commit(h) != ESP_OK) ESP_LOGW(TAG, "the group isn't saved");
    nvs_close(h);
}
static bool enter(const char *code)
{
    uint8_t key[SEAL_KEY];
    char tidy[SHARE_CODE], dir[240];
    if (!share_code_read(code, key, tidy) || !device_dir(s_root, dir, sizeof dir)) return false;
    lock();
    memcpy(s_key, key, sizeof key);
    snprintf(s_info.code, sizeof s_info.code, "%s", tidy);
    snprintf(s_info.me, sizeof s_info.me, "%s", device_name(dir));
    s_info.n = 0;
    s_fetched = 0;
    s_trouble = false;
    s_asked++;
    s_in = true;
    unlock();
    if (!s_asks && xTaskCreatePinnedToCoreWithCaps(ask_task, "group", STACK, NULL, 2, &s_asks, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) s_asks = NULL;
    if (!s_answers && xTaskCreatePinnedToCoreWithCaps(answer_task, "group_in", STACK, NULL, 2, &s_answers, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) s_answers = NULL;
    group_now();
    return true;
}
void group_init(const char *root)
{
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return;
    snprintf(s_root, sizeof s_root, "%s", root);
    char code[SHARE_CODE] = "";
    size_t n = sizeof code;
    nvs_handle_t h;
    if (nvs_open("group", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_str(h, "code", code, &n) != ESP_OK) code[0] = 0;
    nvs_close(h);
    if (code[0] && !enter(code)) ESP_LOGW(TAG, "not in the group: a wrong code, or the card can't be written to");
}
bool group_join(const char *code)
{
    char made[SHARE_CODE];
    if (!s_lock) return false;
    if (!code[0]) { share_code_new(made, by_chance); code = made; }
    if (!enter(code)) return false;
    group_info_t i;
    group_info(&i);
    save(i.code);
    return true;
}
void group_leave(void)
{
    if (!s_lock) return;
    lock();
    s_in = false;
    s_asked++;
    memset(s_key, 0, sizeof s_key);
    s_info.code[0] = 0;
    s_info.n = 0;
    unlock();
    save("");
    group_now();
}
void group_rest(bool rest) { if (s_rest != rest) { s_rest = rest; ESP_LOGI(TAG, "%s", rest ? "resting" : "back"); group_now(); } }
void group_now(void) { if (s_asks) xTaskNotifyGive(s_asks); }
void group_info(group_info_t *out)
{
    memset(out, 0, sizeof *out);
    if (!s_lock) return;
    lock();
    *out = s_info;
    out->ago_s = s_fetched ? (uint32_t)((esp_timer_get_time() - s_fetched) / 1000000) : UINT32_MAX;
    out->state = !s_in ? GROUP_NONE : !s_net ? GROUP_NO_WIFI : s_busy ? GROUP_BUSY : s_trouble ? GROUP_TROUBLE : s_info.n ? GROUP_FINE : GROUP_ALONE;
    unlock();
}

#ifndef __APPLE__
bool group_can_scan(void) { return false; }
void group_scan(void) {}
/* the boards find each other once they have Bluetooth pairing (docs/SYNC.md, 8) */
void group_show(const char *name, const char *tag, uint16_t port) { (void)name; (void)tag; (void)port; }
int  group_look(const char *me, const char *tag, group_peer_t out[GROUP_MOST], bool (*go_on)(void)) { (void)me; (void)tag; (void)out; (void)go_on; return 0; }
#endif
