#include "app/psram.h"
#include "net/group.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/awake.h"
#include "app/clock.h"
#include "app/power.h"
#include "lib/names.h"
#include "lib/device.h"
#include "lib/extras.h"
#include "lib/filters.h"
#include "lib/sounds.h"
#include "lib/history.h"
#include "lib/playlist.h"
#include "lib/tapes.h"
#include "net/knows.h"
#include "netkit/net_hold.h"
#include "net/near.h"
#include "net/net_wifi.h"
#include "net/reach.h"
#include "net/unsent.h"
#include "play/player.h"
#include "server/decks.h"
#include "server/own.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include <ctype.h>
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
#ifndef LEAD_LOW
#define LEAD_LOW 60                         /* ms: the sound that plays here is running short (as in work/jobs.c) */
#endif
#define EVERY_S  60
#define CALL_S   4                           /* whoever doesn't pick up by then isn't there: a phone that sleeps, say */
#define MUSIC_PORT 4540                      /* if nobody else on this device has it */
#define MET_S    180                         /* whoever wasn't seen for so long may have another address now */
#define PLAYERS  3                           /* connections to the music server at the same time; more wait */
#define QUIET_S  15                          /* a connection that says nothing for so long is over */

static SemaphoreHandle_t s_lock;             /* everything down to s_fetched */
static char          s_root[128];
static uint8_t       s_key[SEAL_KEY];
static group_info_t  s_info IN_PSRAM;                 /* without state and ago_s */
static bool          s_trouble;
static int64_t       s_fetched;              /* us; 0: not yet */

static _Atomic bool  s_in, s_net, s_rest, s_busy;
static _Atomic int64_t s_awake_until;       /* us */
static _Atomic bool  s_naps;
static knows_t      *s_knows;                /* with the lock */
static _Atomic uint32_t s_synced;            /* so often it worked, either way */
static bool there(void) { return s_in && s_net && !s_rest; }
static _Atomic uint32_t s_asked;             /* goes up with every change of the group */
static TaskHandle_t  s_asks, s_answers, s_music;
static _Atomic uint16_t s_music_port;
static QueueHandle_t s_calls;
static net_hold_t   *s_hold;                 /* the asking task's */

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }
/* Nothing to do for so long. While the deck sleeps it doesn't come back at all: it would only wake the processor */
static void idle(int ms) { vTaskDelay(pdMS_TO_TICKS(ms)); if (power_rest()) { power_work(true); power_work(false); } }
static void tell(uint8_t news) { td_post(TD_EVT_GROUP, &news, sizeof news); }

/* ---- a connection ---- */
typedef struct { int fd; uint32_t asked; int quiet_s; uint8_t ip[4]; uint32_t sent; char what[64]; } wire_t;       /* ip: who called; what: it wants of the music server, and sent: bytes, for the log */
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
    wire_t *w = arg;
    for (const uint8_t *b = buf; n;) {
        if (!ready(w, true)) return false;
        const ssize_t k = send(w->fd, b, n, 0);
        if (k < 0 && errno != EAGAIN && errno != EINTR) return false;
        if (k > 0) { b += k; n -= (size_t)k; w->sent += (uint32_t)k; }
    }
    return true;
}
static void by_chance(void *b, size_t n) { esp_fill_random(b, n); }
static void no_waiting(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); }
static share_t *new_share(void) { return heap_caps_malloc(sizeof(share_t), MALLOC_CAP_SPIRAM); }

/* ---- the music server's connections ---- */
/* The password of the group's music servers: made of the key, which can't be found out from it */
static void music_pass(const uint8_t *key, char out[OWN_PASS])
{
    uint8_t k[SEAL_KEY];
    seal_derive(k, key, (const uint8_t *)"tape deck music.");
    for (int i = 0; i < OWN_PASS - 1; i++) out[i] = "abcdefghijkmnpqrstuvwxyz23456789"[k[i] & 31];
    out[OWN_PASS - 1] = 0;
}
/* a socket that takes calls, and its port. -1: not now */
static int open_port(uint16_t want, int most, uint16_t *port)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(want) };
    socklen_t n = sizeof a;
    const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) return -1;
    if (want) setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &(int){ 1 }, sizeof(int));
    if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, most) || getsockname(fd, (struct sockaddr *)&a, &n)) { close(fd); return -1; }
    no_waiting(fd);
    *port = ntohs(a.sin_port);
    return fd;
}
/* The next call, -1: none within a second. *lost: iOS takes the socket away from an app that sleeps: a new one is needed */
static int take_call(int fd, bool *lost, uint8_t ip[4])
{
    fd_set f;
    FD_ZERO(&f);
    FD_SET(fd, &f);
    struct timeval t = { .tv_sec = 1 };
    const int r = select(fd + 1, &f, NULL, NULL, &t);
    struct sockaddr_in from = { 0 };
    socklen_t fn = sizeof from;
    *lost = false;
    if (r == 0) return -1;
    const int c = r > 0 ? accept(fd, (struct sockaddr *)&from, &fn) : -1;
    if (c < 0) { *lost = r < 0 || (errno != EAGAIN && errno != EINTR && errno != ECONNABORTED); return -1; }
#ifdef SO_NOSIGPIPE
    setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &(int){ 1 }, sizeof(int));
#endif
    memcpy(ip, &from.sin_addr, 4);
    no_waiting(c);
    return c;
}
/* "GET /rest/stream?u=..&id=.. ": stream, and which song. Nothing else of it: the login is in there, too */
static void wants(wire_t *w, const char *b, size_t n)
{
    static const char REST[] = "/rest/";
    size_t at = 0, k = 0, end = 0;
    while (at + sizeof REST - 1 < n && memcmp(b + at, REST, sizeof REST - 1)) at++;
    if (at + sizeof REST - 1 >= n) return;
    for (at += sizeof REST - 1; at < n && isalnum((unsigned char)b[at]) && k < 24; at++) w->what[k++] = b[at];
    w->what[k] = 0;
    for (end = at; end < n && b[end] != ' '; end++) { }
    for (; at + 4 < end; at++) if ((b[at] == '?' || b[at] == '&') && !memcmp(b + at + 1, "id=", 3)) {
        w->what[k++] = ' ';
        for (at += 4; at < end && (isalnum((unsigned char)b[at]) || b[at] == '-') && k < sizeof w->what - 1; at++) w->what[k++] = b[at];
        w->what[k] = 0;
        return;
    }
}
static int wire_some(void *arg, void *buf, size_t n)
{
    wire_t *w = arg;
    while (ready(w, false)) {
        const ssize_t k = recv(w->fd, buf, n, 0);
        if (k > 0) { if (!w->what[0]) wants(w, buf, (size_t)k); return (int)k; }
        if (k == 0 || (errno != EAGAIN && errno != EINTR)) break;
    }
    return 0;
}
static void calm(void *arg) { (void)arg; for (int i = 0; i < 50 && player_lead_ms() < LEAD_LOW; i++) vTaskDelay(pdMS_TO_TICKS(20)); }

/* ---- who is in the group: by their addresses, as they were found, and of those that have synced (they know the key) ---- */
static struct { uint8_t ip[4]; int64_t when; char name[24]; } s_met[2 * GROUP_MOST];      /* with the lock; when: 0: none */
static _Atomic uint32_t s_seen;              /* how often it was looked who is there */
static _Atomic int64_t s_seen_at;
static void met(const uint8_t ip[4], const char *name)       /* name: NULL: not known here */
{
    int at = 0;
    lock();
    for (int i = 0; i < 2 * GROUP_MOST; i++) {
        if (s_met[i].when && !memcmp(s_met[i].ip, ip, 4)) { at = i; break; }
        if (s_met[i].when < s_met[at].when) at = i;
    }
    if (memcmp(s_met[at].ip, ip, 4)) s_met[at].name[0] = 0;
    memcpy(s_met[at].ip, ip, 4);
    if (name) snprintf(s_met[at].name, sizeof s_met[at].name, "%s", name);
    s_met[at].when = esp_timer_get_time();
    unlock();
}
/* Not too long ago. While it is still asking those it found, which takes minutes the first time, they count however long ago that was */
static bool lately(int64_t when) { return when && ((s_busy && when >= s_seen_at) || esp_timer_get_time() - when < MET_S * 1000000ll); }
static void who_is(const uint8_t ip[4], char out[24])
{
    snprintf(out, 24, "somebody at .%u", ip[3]);
    lock();
    for (int i = 0; i < 2 * GROUP_MOST; i++) if (s_met[i].when && s_met[i].name[0] && !memcmp(s_met[i].ip, ip, 4)) snprintf(out, 24, "%s", s_met[i].name);
    unlock();
}
static bool have_met(const uint8_t ip[4])
{
    bool yes = false;
    lock();
    for (int i = 0; i < 2 * GROUP_MOST; i++) yes |= !memcmp(s_met[i].ip, ip, 4) && lately(s_met[i].when);
    unlock();
    return yes;
}
static bool somebody(void)
{
    bool yes = false;
    lock();
    for (int i = 0; i < 2 * GROUP_MOST; i++) yes |= lately(s_met[i].when);
    unlock();
    return yes;
}
/* Its music server has no port open unless somebody is there who may use it */
static bool serves(void) { return there() && (app_settings()->others_play || somebody()); }
static bool member(const uint8_t ip[4])
{
    if (have_met(ip)) return true;
    if (esp_timer_get_time() - s_seen_at < 10 * 1000000ll) return false;       /* strangers don't keep it busy */
    const uint32_t seen = s_seen;                                              /* perhaps it has just come */
    group_now();
    for (int i = 0; i < 80 && s_seen == seen && there(); i++) vTaskDelay(pdMS_TO_TICKS(100));
    return have_met(ip);
}
static void player_in_task(void *arg)
{
    (void)arg;
    for (wire_t w;;) {
        if (xQueueReceive(s_calls, &w, portMAX_DELAY) != pdTRUE) continue;
        if (!app_settings()->others_play && !member(w.ip)) { ESP_LOGI(TAG, "a player that isn't in the group asked"); close(w.fd); continue; }
        char me[40], pass[OWN_PASS];
        lock();
        snprintf(me, sizeof me, "%s", s_info.me);
        music_pass(s_key, pass);
        unlock();
        const int64_t from = esp_timer_get_time();
        own_answer(&(own_io_t){ wire_some, wire_write, calm, &w }, pass, me);
        char who[24];
        who_is(w.ip, who);
        ESP_LOGI(TAG, "%s asked for %s: %u bytes in %u ms", who, w.what[0] ? w.what : "nothing", (unsigned)w.sent, (unsigned)((esp_timer_get_time() - from) / 1000));
        shutdown(w.fd, SHUT_WR);
        close(w.fd);
    }
}
static void music_task(void *arg)
{
    (void)arg;
    int fd = -1;
    uint32_t asked = 0;
    for (;;) {
        if (fd >= 0 && (!serves() || asked != s_asked)) { close(fd); fd = -1; s_music_port = 0; ESP_LOGI(TAG, "its songs: nobody there"); }
        if (!serves()) { idle(500); continue; }
        if (fd < 0) {
            uint16_t port;
            asked = s_asked;
            if ((fd = open_port(MUSIC_PORT, 4, &port)) < 0 && (fd = open_port(0, 4, &port)) < 0) { vTaskDelay(pdMS_TO_TICKS(3000)); continue; }
            s_music_port = port;
            ESP_LOGI(TAG, "its songs at port %u", port);
        }
        bool lost;
        wire_t w = { .asked = asked, .quiet_s = QUIET_S };
        w.fd = take_call(fd, &lost, w.ip);
        if (w.fd >= 0 && !own_local(w.ip)) close(w.fd);              /* from the internet: never */
        else if (w.fd >= 0 && xQueueSend(s_calls, &w, pdMS_TO_TICKS(2000)) != pdTRUE) close(w.fd);
        if (lost) { close(fd); fd = -1; s_music_port = 0; vTaskDelay(pdMS_TO_TICKS(500)); }
    }
}

/* ---- the time: a board learns it here if it can't reach the internet, and where it is. The apps have both from their system ---- */
static void say_time(char *out, size_t cap)
{
    int64_t utc;
#ifdef TD_APP
    const bool sure = clock_greenwich(&utc);
#else
    const bool sure = clock_sure(&utc);
#endif
    const zone_t *z = clock_picked();
    if (sure) snprintf(out, cap, "%lld\t%s", (long long)utc, z ? z->id : "");
}
#ifdef TD_APP
#define TOLD NULL
#else
#define TOLD told_time
static void told_time(int64_t utc, const char *zone)
{
    td_group_time_t t = { .utc = utc };
    snprintf(t.zone, sizeof t.zone, "%s", zone);
    td_post(TD_EVT_GROUP_TIME, &t, sizeof t);
}
#endif

/* ---- who has what (net/knows.h) ---- with the lock */
static void k_begin(void *a, const char *who) { (void)a; lock(); if (s_knows) knows_begin(s_knows, who); unlock(); }
static void k_has(void *a, const char *who, const char *of, uint32_t ed, uint32_t size, bool sure) { (void)a; lock(); if (s_knows) knows_far(s_knows, who, of, (knows_far_t){ ed, size }, sure); unlock(); }
static bool k_line(void *a, int i, char *out, size_t cap) { (void)a; lock(); const bool ok = s_knows && knows_line(s_knows, i, out, cap); unlock(); return ok; }
static void k_heard(void *a, const char *line, const char *from) { (void)a; lock(); if (s_knows) knows_hear(s_knows, line, from); unlock(); }
static const share_knows_t k_knows = { k_begin, k_has, k_line, k_heard, NULL };

static void mine(void *me, const char *of, uint32_t ed, uint32_t size) { k_has(NULL, me, of, ed, size, true); }
static int64_t utc_now(void) { int64_t t; return clock_greenwich(&t) ? t : 0; }
static void seen(const char *who) { const int64_t utc = utc_now(); lock(); if (s_knows) knows_seen(s_knows, who, esp_timer_get_time() / 1000, utc); unlock(); }
static void knows_file(char *out, size_t cap, const char *more) { snprintf(out, cap, "%s/Sync/.knows.tsv%s", s_root, more); }
static void knows_load(void)                  /* with the lock */
{
    char p[160], l[160];
    knows_file(p, sizeof p, "");
    FILE *f = fopen(p, "rb");
    while (f && fgets(l, sizeof l, f)) { l[strcspn(l, "\n")] = 0; knows_hear(s_knows, l, ""); }
    if (f) fclose(f);
    knows_changed(s_knows);
}
static void knows_save(void)                  /* the asking task's, while the card is there */
{
    char p[160], tmp[168], l[160];
    lock();
    const bool yes = s_knows && knows_changed(s_knows);
    unlock();
    if (!yes) return;
    knows_file(p, sizeof p, "");
    knows_file(tmp, sizeof tmp, ".tmp");
    FILE *f = fopen(tmp, "wb");
    bool ok = f != NULL;
    for (int i = 0; ok && k_line(NULL, i, l, sizeof l); i++) ok = fprintf(f, "%s\n", l) > 0;
    if (f && fclose(f)) ok = false;
    if (ok) { remove(p); ok = rename(tmp, p) == 0; }
    if (!ok) ESP_LOGW(TAG, "who has what isn't saved");                  /* it is found out anew */
}
static uint8_t short_of(uint32_t h) { return (uint8_t)(h ^ h >> 8 ^ h >> 16 ^ h >> 24); }
int group_air(const uint8_t *air, size_t n)
{
    uint8_t has, f;
    int is = -1;
    if (!s_lock) return -1;
    lock();
    if (s_in && s_knows && wake_ours(air, n, s_key, &has, &f)) {
        const char *who = NULL;
        for (int i = 0; !who && i < knows_count(s_knows); i++) if (wake_is(air, n, s_key, knows_name(s_knows, i))) who = knows_name(s_knows, i);
        const bool wants = !(f & WAKE_BUSY) && (!who || knows_lacks(s_knows, who) || short_of(knows_sum(s_knows, who)) != has);
        if (who && !(f & WAKE_BUSY)) knows_seen(s_knows, who, esp_timer_get_time() / 1000, 0);
        is = f | (wants ? GROUP_AIR_WANTS : 0);
    }
    unlock();
    return is;
}
static _Atomic uint8_t s_has;
uint8_t group_has(void) { return s_has; }
static uint32_t have(void) { lock(); const uint32_t h = s_knows ? knows_sum(s_knows, s_info.me) : 0; unlock(); return h; }

/* ---- answering ---- */
static void answer_task(void *arg)
{
    (void)arg;
    int fd = -1;
    uint32_t asked = 0;
    uint16_t port = 0, music = 0;
    for (;;) {
        if (fd >= 0 && (!there() || asked != s_asked)) { close(fd); fd = -1; group_show("", "", 0, 0); }
        if (!there()) { idle(500); continue; }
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
            for (int i = 0; i < 20 && !s_music_port && serves(); i++) vTaskDelay(pdMS_TO_TICKS(100));       /* so that it is said only once */
            if ((fd = open_port(0, 2, &port)) < 0) { vTaskDelay(pdMS_TO_TICKS(3000)); continue; }
            group_show(me, tag, port, music = s_music_port);
            ESP_LOGI(TAG, "%s answers at port %d", me, port);
        } else if (music != s_music_port) group_show(me, tag, port, music = s_music_port);
        bool lost;
        wire_t w = { .asked = asked, .quiet_s = QUIET_S };
        w.fd = take_call(fd, &lost, w.ip);
        if (lost) { close(fd); fd = -1; group_show("", "", 0, 0); vTaskDelay(pdMS_TO_TICKS(500)); }
        if (w.fd < 0) continue;
        share_t *s = new_share();
        if (s) {
            bool news;
            const int64_t from = esp_timer_get_time();
            const share_end_t e = share_answer(s, &(share_io_t){ wire_read, wire_write, by_chance, &w, say_time, NULL, &k_knows }, key, root, me, &news);
            if (e == SHARE_STRANGER) ESP_LOGW(TAG, "a stranger asked");
            else if (e == SHARE_OK) { met(w.ip, NULL); s_synced++; s_has = short_of(have()); }
            char who[24];
            who_is(w.ip, who);
            ESP_LOGI(TAG, "%s compared its lists with ours: %d, %u bytes to it, in %u ms%s", who, (int)e, (unsigned)w.sent, (unsigned)((esp_timer_get_time() - from) / 1000), news ? ", it has news" : "");
            if (news) group_now();
        }
        heap_caps_free(s);
        close(w.fd);
    }
}

/* ---- asking ---- */
static uint32_t own_news(void) { return history_own() + extras_own() + tapes_own() + playlist_changes() + decks_own() + filters_own(); }
static uint8_t tapes(void)                    /* 4: other tapes are here now */
{
    const deck_state_t st = app_state_get();
    return tapes_look(st == DECK_RECORDING || st == DECK_REC_PAUSED || st == DECK_REC_STANDBY) ? 4 : 0;
}
/* ---- how long the network is kept ---- */
static bool may_hold(void)
{
#ifndef TD_APP
    const deck_state_t st = app_state_get();
    if (app_settings()->rec_source == REC_SRC_BT && (st == DECK_RECORDING || st == DECK_REC_PAUSED || st == DECK_REC_STANDBY)) return false;       /* one antenna, and that can't be repeated */
    bool own;
    net_is_on(&own);
    return own || power_plugged() || esp_timer_get_time() < s_awake_until || reach_held() || net_wanted_by_others(s_hold);
#else
    return true;
#endif
}
void group_awake(uint32_t s)
{
    const int64_t until = esp_timer_get_time() + s * 1000000ll;
    if (until > s_awake_until) s_awake_until = until;
    if (s_naps) group_now();
}
bool group_naps(void) { return s_naps; }
bool group_net_stays(void) { return net_wanted_by_others(s_hold) || power_plugged(); }

/* Holds on to the others when one is near and one of the two lacks something (net/unsent.h): on a board that turns the Wi-Fi on, and an app
 * wakes the board. true: that has just begun, so look at once. The asking task's */
static bool after_them(void)
{
    static unsent_t u;
    static reach_t *hold;
    static int64_t said;
    const bool on = s_in && !s_rest && net_on();
    const int air = on ? near_boards() : 0;
    const deck_state_t st = app_state_get();
    const int64_t now = esp_timer_get_time() / 1000;
    unsent_in_t in = { .near = air & NEAR_WANTS, .busy = st == DECK_PLAYING || st == DECK_RECORDING, .board = air & NEAR_ASLEEP, .synced = s_synced };
    lock();
    for (int i = 0; on && s_knows && i < knows_count(s_knows); i++) in.near |= knows_near(s_knows, i, now) && knows_lacks(s_knows, knows_name(s_knows, i));
    unlock();
    in.have = have();
    if (!in.busy || now - said > UN_BATCH_MS) { said = now; s_has = short_of(in.have); }
    const bool was = u.trying;
    const unsent_out_t o = unsent_next(&u, &in, now);
#ifndef TD_APP
    static awake_t *up;
    awake_keep(&up, "syncing", o.try || o.soon);
#endif
    reach_keep(&hold, "syncing", o.try);
    if (o.wake) near_ask(WAKE_USUAL, 3, true, NULL);
    if (o.try != was) ESP_LOGI(TAG, "%s", o.try ? "one is near, and we aren't alike" : in.near ? "that didn't work: later again" : "those that are near are alike");
    return o.try && !was;
}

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
    if (s) e = share_ask(s, &(share_io_t){ wire_read, wire_write, by_chance, &w, NULL, TOLD, &k_knows }, key, root, me, news, got);
    heap_caps_free(s);
    close(w.fd);
    return e;
}

static atomic_bool s_came;                   /* somebody, since it was last looked: the round ends with the one it is at */
/* Said without being asked. Both count at once. One that comes is then looked for, which takes a few seconds. What is said often is no reason to look all the time */
void group_heard(const char *name, bool here)
{
    static _Atomic int64_t last;
    if (!s_in || !decks_heard(name, here)) return;
    const int64_t now = esp_timer_get_time();
    ESP_LOGI(TAG, "%s %s", name, here ? "comes" : "goes");
    tell(0);
    if (here && last && now - last < 10 * 1000000ll) return;
    if (here) { last = now; s_came = true; }
    group_now();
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
    static group_peer_t peer[GROUP_MOST] IN_PSRAM;    /* this task's */
    int again = 0;                           /* looked again so often for a music server that opens only now that we are here */
    uint32_t told = UINT32_MAX;              /* own() when the others heard of it */
    uint32_t written = UINT32_MAX;           /* own() when it was last written down */
    int64_t wrote = 0;
    bool all_mine = false;                   /* what is here of the others' files is counted: that only changes when they are fetched */
    uint32_t mine_of = 0;
    for (;;) {
        if (mine_of != s_asked) { mine_of = s_asked; all_mine = false; }
        after_them();
        const bool may = s_in && may_hold();
        const bool naps = s_in && !may;
        if (naps != s_naps) { s_naps = naps; tell(0); }        /* then nobody counts as gone */
        if (may && !s_hold) s_hold = net_acquire(on_net, NULL);
        if (!may && s_hold) { net_release(s_hold); s_hold = NULL; s_net = false; }
        if (!there()) {                      /* without a network, what changes is still written down when it does */
            const bool alone = s_in && !s_rest;
            const int64_t now = esp_timer_get_time();
            if (s_naps && own_news() == written && now - wrote < EVERY_S * 1000000ll) { idle(2000); continue; }        /* somebody may want the network any time */
            power_work(true);                /* the card is there meanwhile */
            if (alone) decks_write();
            const bool less = !s_in ? decks_forget() : !s_rest && !s_naps && decks_look(NULL, 0, "", true, there);
            const uint8_t other = alone ? tapes() : 0;
            if (alone) { share_have(s_root, all_mine ? s_info.me : NULL, mine, s_info.me); all_mine = true; knows_save(); written = own_news(); wrote = now; }
            power_work(false);
            tell((uint8_t)(other | (less ? 4 : 0)));
            for (int i = 0; alone && !s_naps && i < EVERY_S / 2 && !after_them() && !ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2000)); i++) {}
            if (!alone) ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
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
        s_came = false;
        decks_asking();
        const int n = group_look(me, tag, peer, look_on);
        ESP_LOGI(TAG, "%d others here", n);
        bool shut = false;
        s_seen_at = esp_timer_get_time();
        for (int i = 0; i < n; i++) { met(peer[i].ip, peer[i].name); seen(peer[i].name); shut |= !peer[i].music; }
        s_seen++;
        bool came = false;
        for (int i = 0; i < n; i++) came |= peer[i].music && decks_heard(peer[i].name, true);
        bool named = false;
        for (int i = 0; i < n; i++) named |= names_host(peer[i].name, peer[i].host);
        if (named) tell(4);                  /* the headings have it */
        if (came) tell(0);                   /* the screen needn't wait until they have all been asked */
        char pass[OWN_PASS];
        music_pass(key, pass);
        decks_found(peer, n, pass);          /* a song may be waited for */
        uint8_t news = tapes();
        decks_write();
        share_have(root, all_mine ? me : NULL, mine, me);
        all_mine = true;
        written = own_news();
        wrote = esp_timer_get_time();
        if (look_on() && decks_look(peer, n, pass, false, look_on)) tell(4);      /* said once: the lists of songs are made anew for it, which takes a phone up to 3 s */
        const uint32_t own = own_news();
        bool bad = false, good = false, more = false;
        for (int i = 0; i < n && look_on(); i++) {
            if (s_came) { bad = true; break; }
            share_got_t got;
            const share_end_t e = ask(&peer[i], key, root, me, asked, own != told, &got);
            ESP_LOGI(TAG, "%s: %d, %u files, %u bytes, %u covers and lyrics, %u bytes of sounds", peer[i].name, e, (unsigned)got.files, (unsigned)got.bytes, (unsigned)got.extras, (unsigned)got.sounds);
            news |= (uint8_t)((got.bytes != 0) | (got.extras != 0) << 1);
            more |= got.more;
            if (e == SHARE_OK) { good = true; s_synced++; } else bad = true;
            if (got.bytes) share_have(root, NULL, mine, me);
            if (got.sounds) sounds_arrived();
        }
        knows_save();
        if (good && !bad) told = own;
        if (news & 1) news |= tapes();
        if (news & 1 && look_on() && decks_look(peer, n, pass, false, look_on)) news |= 4;      /* perhaps their songs */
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
        again = shut ? again + 1 : 0;
        if (shut && again < 3) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(3000)); continue; }
        for (int i = 0; !more && i < (decks_doubt() ? 2 : reach_held() ? 5 : EVERY_S / 2) && own_news() == own && !ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2000)) && !after_them(); i++)
            if (s_in && !may_hold()) break;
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
static bool enter(const char *code, bool first)                /* first: it was in it before, this is the start */
{
    uint8_t key[SEAL_KEY];
    char tidy[SHARE_CODE], dir[240];
    if (!share_code_read(code, key, tidy) || !device_dir(s_root, dir, sizeof dir)) return false;
    lock();
    const bool other = strcmp(s_info.code, tidy) != 0;
    memcpy(s_key, key, sizeof key);
    snprintf(s_info.code, sizeof s_info.code, "%s", tidy);
    snprintf(s_info.me, sizeof s_info.me, "%s", device_name(dir));
    if (!s_knows && (s_knows = knows_new(s_info.me))) knows_load();
    if (s_knows && other && !first) knows_forget(s_knows);
    s_info.n = 0;
    s_fetched = 0;
    s_trouble = false;
    s_asked++;
    memset(s_met, 0, sizeof s_met);
    s_in = true;
    unlock();
#ifndef TD_APP
    char ssid[33], pass[65];
    share_wifi(key, ssid, pass);
    net_group(ssid, pass);
#endif
    decks_expect();
    if (!s_asks && xTaskCreatePinnedToCoreWithCaps(ask_task, "group", STACK, NULL, 2, &s_asks, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) s_asks = NULL;
    if (!s_calls && (s_calls = xQueueCreateWithCaps(2, sizeof(wire_t), MALLOC_CAP_SPIRAM)))
        for (int i = 0; i < PLAYERS; i++) xTaskCreatePinnedToCoreWithCaps(player_in_task, "music_out", STACK, NULL, 2, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_calls && !s_music && xTaskCreatePinnedToCoreWithCaps(music_task, "music_in", 4096, NULL, 2, &s_music, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) s_music = NULL;
    if (!s_answers && xTaskCreatePinnedToCoreWithCaps(answer_task, "group_in", STACK, NULL, 2, &s_answers, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) s_answers = NULL;
    group_now();
    return true;
}
void group_init(const char *root)
{
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return;
    snprintf(s_root, sizeof s_root, "%s", root);
#ifndef TD_APP
    char dir[240];
    if (device_dir(s_root, dir, sizeof dir)) snprintf(s_info.me, sizeof s_info.me, "%s", device_name(dir));      /* what it is called when it wants to join */
#endif
    reach_on_change(group_now);
    char code[SHARE_CODE] = "";
    size_t n = sizeof code;
    nvs_handle_t h;
    esp_err_t e = nvs_open("group", NVS_READONLY, &h);
    if (e == ESP_OK) {
        e = nvs_get_str(h, "code", code, &n);
        nvs_close(h);
    }
    if (e == ESP_ERR_NVS_NOT_FOUND || (e == ESP_OK && !code[0])) decks_none();      /* if it just can't be read, nobody's prints are thrown away */
    if (e != ESP_OK) return;
    if (code[0] && !enter(code, true)) ESP_LOGW(TAG, "not in the group: a wrong code, or the card can't be written to");
}
bool group_join(const char *code)
{
    char made[SHARE_CODE];
    if (!s_lock) return false;
    if (!code[0]) { share_code_new(made, by_chance); code = made; }
    if (!enter(code, false)) return false;
    group_awake(300);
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
    memset(s_met, 0, sizeof s_met);
    memset(s_key, 0, sizeof s_key);
    s_info.code[0] = 0;
    s_info.n = 0;
    unlock();
    net_group(NULL, NULL);
    save("");
    group_now();
}
void group_rest(bool rest) { if (s_rest != rest) { s_rest = rest; ESP_LOGI(TAG, "%s", rest ? "resting" : "back"); group_now(); } }
void group_now(void) { if (s_asks) xTaskNotifyGive(s_asks); }
bool group_key(uint8_t key[SEAL_KEY], char me[40])
{
    me[0] = 0;
    if (!s_lock) return false;
    lock();
    memcpy(key, s_key, SEAL_KEY);
    snprintf(me, 40, "%s", s_info.me);
    const bool in = s_in;
    unlock();
    return in;
}
void group_info(group_info_t *out)
{
    memset(out, 0, sizeof *out);
    if (!s_lock) return;
    lock();
    *out = s_info;
    if (s_in && s_music_port) { out->music = s_music_port; if (app_settings()->others_play) music_pass(s_key, out->pass); }
    const int64_t utc = utc_now(), now = esp_timer_get_time() / 1000;
    for (int i = 0; s_in && s_knows && i < knows_count(s_knows); i++) {
        if (!knows_waited(s_knows, i, utc)) continue;
        if (!out->waits++) snprintf(out->waits_name, sizeof out->waits_name, "%s", knows_name(s_knows, i));
        out->waits_near += knows_near(s_knows, i, now);
    }
    out->ago_s = s_fetched ? (uint32_t)((esp_timer_get_time() - s_fetched) / 1000000) : UINT32_MAX;
    out->state = !s_in ? GROUP_NONE : !s_net ? GROUP_NO_WIFI : s_busy ? GROUP_BUSY : s_trouble ? GROUP_TROUBLE : s_info.n ? GROUP_FINE : GROUP_ALONE;
    unlock();
}

#ifndef TD_APP
bool group_can_scan(void) { return false; }
void group_scan(void) {}
#endif
