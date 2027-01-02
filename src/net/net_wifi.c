#include "net/net_wifi.h"
#include "app/called.h"
#include "net/net_clock.h"
#include "net/net_wire.h"
#include "app/app_events.h"
#include "app/awake.h"
#include "esp_heap_caps.h"
#include <stdatomic.h>
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

static const char *TAG = "wifi";

/* The task alone runs the radio. Others change the brain under the lock and wake the task; what the driver
 * reports comes through the queue. */
typedef struct { enum { EV_WAKE, EV_SCANNED, EV_LOST, EV_ADDRESS, EV_GUESTS } what; uint8_t reason; esp_ip4_addr_t ip; } ev_t;

static net_brain_t      *s_brain;           /* under s_lock */
static net_book_t       *s_book;            /* the task's, for writing the flash */
static char              s_ip[16];
static uint32_t          s_wire_ip;         /* the cable's; under s_lock */
static SemaphoreHandle_t s_lock;
static QueueHandle_t     s_queue;
static awake_t          *s_awake;           /* the task's: from before the driver is touched until it has let go */
static bool              s_stack, s_netif, s_sntp;   /* the task's */

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void wake(void) { const ev_t e = { .what = EV_WAKE }; xQueueSend(s_queue, &e, 0); }     /* full: it is awake */
static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

/* ---- the flash ---- */
static net_mode_t s_mode;
static void load(void)
{
    net_book_t *k = s_book;
    nvs_handle_t h;
    size_t len = sizeof *k;
    uint8_t mode = NET_PROHIBIT;
    if (nvs_open("wifi", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_blob(h, "nets", k, &len) == ESP_OK && len == sizeof *k && net_book_ok(k)) s_brain->book = *k;
    nvs_get_u8(h, "on", &mode);
    nvs_close(h);
    memset(k, 0, sizeof *k);
    s_mode = mode <= NET_ALWAYS ? (net_mode_t)mode : NET_ALLOW;
}

static void save(const net_book_t *k, net_mode_t mode)
{
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READWRITE, &h) != ESP_OK) return;
    esp_err_t e = nvs_set_u8(h, "on", (uint8_t)mode);
    if (k && e == ESP_OK) e = nvs_set_blob(h, "nets", k, sizeof *k);
    if (e == ESP_OK) e = nvs_commit(h);
    if (e != ESP_OK) ESP_LOGE(TAG, "not saved: %s", esp_err_to_name(e));
    nvs_close(h);
}

/* ---- the time ---- in place of the library's own, which would set the clock to Greenwich's */
void sntp_sync_time(struct timeval *tv)
{
    const int64_t utc = tv->tv_sec;
    td_post(TD_EVT_UTC, &utc, sizeof utc);
    net_clock_heard();
}

static void ask_the_time(void)
{
    if (s_sntp) return;
    esp_sntp_config_t c = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    c.wait_for_sync = false;
    s_sntp = esp_netif_sntp_init(&c) == ESP_OK;
}
static void stop_the_time(void)
{
    if (s_sntp) esp_netif_sntp_deinit();
    s_sntp = false;
}

/* ---- the driver ---- */
static void on_driver(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    ev_t e = { .what = EV_WAKE };
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) { e.what = EV_ADDRESS; e.ip = ((const ip_event_got_ip_t *)data)->ip_info.ip; }
    else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) { esp_wifi_disconnect(); return; }          /* EV_LOST follows */
    else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) { e.what = EV_SCANNED; e.reason = (uint8_t)(((const wifi_event_sta_scan_done_t *)data)->status != 0); }
    else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) { e.what = EV_LOST; e.reason = ((const wifi_event_sta_disconnected_t *)data)->reason; }
#ifndef TD_APP
    else if (base == WIFI_EVENT && (id == WIFI_EVENT_AP_STACONNECTED || id == WIFI_EVENT_AP_STADISCONNECTED)) e.what = EV_GUESTS;
#endif
    else return;
    xQueueSend(s_queue, &e, pdMS_TO_TICKS(200));
}

static net_trouble_t trouble(uint8_t reason)
{
    switch (reason) {
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_MIC_FAILURE:
    case WIFI_REASON_AUTH_FAIL:                          return NET_WRONG_PASSWORD;
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:      return NET_NOT_FOUND;
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:  return NET_UNSAFE;
    default:                                             return NET_FAILED;
    }
}

static volatile bool s_wifi_up, s_bt;
static _Atomic int s_quicks;
static _Atomic uint32_t s_quick_till;           /* ms, 0: not by the clock */
static SemaphoreHandle_t s_pausing;
static void pauses(void)                        /* the radio's: as whoever holds it, the clock and Bluetooth want it now */
{
#ifdef TD_HEADLESS
    static bool quick;                          /* the driver begins with its pauses */
    if (!s_pausing) return;
    xSemaphoreTake(s_pausing, portMAX_DELAY);
    if (!s_wifi_up) quick = false;
    const bool want = s_wifi_up && !s_bt && (s_quicks > 0 || s_quick_till);
    if (want != quick) {
        const esp_err_t e = esp_wifi_set_ps(want ? WIFI_PS_NONE : WIFI_PS_MIN_MODEM);
        if (e == ESP_OK) quick = want; else ESP_LOGW(TAG, "the radio's pauses: %s", esp_err_to_name(e));
        ESP_LOGD(TAG, "the radio %s", quick ? "stays awake" : "naps");
    }
    xSemaphoreGive(s_pausing);
#endif
}
static uint32_t quick_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000) | 1; }
void net_beside_bt(bool bt) { s_bt = bt; pauses(); }
void net_quick(bool on) { s_quicks += on ? 1 : -1; pauses(); }
void net_quick_for(uint32_t ms)
{
    const bool was = s_quick_till != 0;
    s_quick_till = (quick_ms() + ms) | 1;
    if (!was) pauses();
}
void net_quick_turn(void)
{
    uint32_t t = s_quick_till;
    if (t && (int32_t)(quick_ms() - t) >= 0 && atomic_compare_exchange_strong(&s_quick_till, &t, 0)) pauses();
}

/* a network of its own. The network stack gives its guests their addresses; this deck is 192.168.4.1 */
static esp_err_t be_a_net(const net_saved_t *s)
{
#ifndef TD_APP
    static bool s_ap;
    if (!s_ap && !(s_ap = esp_netif_create_default_wifi_ap() != NULL)) return ESP_ERR_NO_MEM;
    wifi_config_t c = { .ap = { .ssid_len = (uint8_t)strlen(s->ssid), .channel = 6, .authmode = s->pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN,     /* no password: an open one */ .max_connection = 8, .beacon_interval = 100, .pmf_cfg.capable = true } };
    memcpy(c.ap.ssid, s->ssid, strnlen(s->ssid, sizeof c.ap.ssid));
    memcpy(c.ap.password, s->pass, strnlen(s->pass, sizeof c.ap.password));
    esp_err_t e = esp_wifi_set_mode(WIFI_MODE_AP);
    if (e == ESP_OK) e = esp_wifi_set_config(WIFI_IF_AP, &c);
    memset(&c, 0, sizeof c);
    return e;
#else
    (void)s;
    return ESP_FAIL;
#endif
}

/* these stay: the network stack can't be taken down again */
static esp_err_t net_stack(void)
{
    if (s_stack) return ESP_OK;
    esp_err_t e = esp_netif_init();
    if (e != ESP_OK) return e;
    e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return e;
    s_stack = true;
    return ESP_OK;
}

static esp_err_t start_radio(const net_saved_t *own)
{
    esp_err_t e;
    if ((e = net_stack()) != ESP_OK) return e;
    if (!s_netif) {                         /* these stay, too */
        if (!esp_netif_create_default_wifi_sta()) return ESP_ERR_NO_MEM;
        if ((e = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_driver, NULL)) != ESP_OK) return e;
        if ((e = esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_driver, NULL)) != ESP_OK) return e;
        s_netif = true;
    }
    const size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.nvs_enable = 0;
    if ((e = esp_wifi_init(&cfg)) != ESP_OK) return e;
    if ((e = esp_wifi_set_storage(WIFI_STORAGE_RAM)) != ESP_OK || (e = own ? be_a_net(own) : esp_wifi_set_mode(WIFI_MODE_STA)) != ESP_OK || (e = esp_wifi_start()) != ESP_OK) {
        esp_wifi_stop();
        esp_wifi_deinit();
        return e;
    }
    s_wifi_up = true;
    pauses();
    ESP_LOGI(TAG, "on: takes %d KB of internal memory, %u KB left", (int)(before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)) / 1024,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    return ESP_OK;
}

static void stop_radio(void)
{
    stop_the_time();
    s_wifi_up = false;
    esp_wifi_disconnect();
    esp_wifi_stop();
    const esp_err_t e = esp_wifi_deinit();
    ESP_LOGI(TAG, "off: %s", esp_err_to_name(e));
}

static esp_err_t join_net(const net_saved_t *s)
{
    wifi_config_t c = { 0 };
    memcpy(c.sta.ssid, s->ssid, strnlen(s->ssid, sizeof c.sta.ssid));
    memcpy(c.sta.password, s->pass, strnlen(s->pass, sizeof c.sta.password));
    c.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    c.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    c.sta.threshold.authmode = s->pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    c.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    c.sta.pmf_cfg.capable = true;
    c.sta.owe_enabled = !s->pass[0];
    c.sta.failure_retry_cnt = 1;
    esp_err_t e = esp_wifi_set_config(WIFI_IF_STA, &c);
    if (e == ESP_OK) e = esp_wifi_connect();
    memset(&c, 0, sizeof c);
    return e;
}

static net_lock_t lock_of(wifi_auth_mode_t m)
{
    switch (m) {
    case WIFI_AUTH_OPEN:
    case WIFI_AUTH_OWE:           return NET_OPEN;
    case WIFI_AUTH_WPA2_PSK:
    case WIFI_AUTH_WPA_WPA2_PSK:
    case WIFI_AUTH_WPA3_PSK:
    case WIFI_AUTH_WPA2_WPA3_PSK: return NET_LOCKED;
    default:                      return NET_CANT;
    }
}

/* the strongest come first; what doesn't fit is let go */
static void take_scan(bool failed)
{
    uint16_t n = 40;
    wifi_ap_record_t *r = failed ? NULL : heap_caps_calloc(n, sizeof *r, MALLOC_CAP_SPIRAM);
    net_t *seen = r ? heap_caps_calloc(n, sizeof *seen, MALLOC_CAP_SPIRAM) : NULL;
    int m = -1;
    if (seen && esp_wifi_scan_get_ap_records(&n, r) == ESP_OK) {
        for (m = 0; m < n; m++) {
            memcpy(seen[m].ssid, r[m].ssid, NET_SSID - 1);
            seen[m].rssi = r[m].rssi;
            seen[m].chan = r[m].primary;
            seen[m].lock = lock_of(r[m].authmode);
        }
    } else esp_wifi_clear_ap_list();
    lock();
    nb_scanned(s_brain, seen, m);
    unlock();
    free(seen);
    free(r);
}

/* ---- the task ---- */
static void heard(const ev_t *e)
{
    switch (e->what) {
    case EV_WAKE:    return;
    case EV_SCANNED: take_scan(e->reason); return;
    case EV_LOST:
        ESP_LOGI(TAG, "disconnected, reason %u", e->reason);
        lock();
        nb_lost(s_brain, trouble(e->reason));
        unlock();
        return;
    case EV_ADDRESS:
        lock();
        nb_address(s_brain);
        snprintf(s_ip, sizeof s_ip, IPSTR, IP2STR(&e->ip));
        unlock();
        ask_the_time();
        return;
    case EV_GUESTS: {
        uint8_t n = 0;
#ifndef TD_APP
        wifi_sta_list_t *l = calloc(1, sizeof *l);
        if (l && esp_wifi_ap_get_sta_list(l) == ESP_OK) n = (uint8_t)l->num;
        free(l);
#endif
        ESP_LOGI(TAG, "%u on its own network", n);
        lock();
        nb_guests(s_brain, n);
        unlock();
        return;
    }
    }
}

static void act(net_act_t a, const net_saved_t *to)
{
    esp_err_t e = ESP_OK;
    switch (a) {
    case NA_NONE:  return;
    case NA_START:
    case NA_START_OWN:
        awake_keep(&s_awake, "Wi-Fi", true);
        if (a == NA_START_OWN) ESP_LOGI(TAG, "no network to join: making one, \"%s\"", to->ssid);
        if ((e = start_radio(a == NA_START_OWN ? to : NULL)) == ESP_OK) return;
        if (a == NA_START_OWN) ESP_LOGE(TAG, "its own network didn't start: %s, %u KB of the chip's own memory free", esp_err_to_name(e), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
        lock();
        nb_broken(s_brain);
        unlock();
        awake_keep(&s_awake, "Wi-Fi", false);
        break;
    case NA_STOP:
        stop_radio();
        xQueueReset(s_queue);               /* what it said last is of no interest */
        awake_keep(&s_awake, "Wi-Fi", false);
        break;
    case NA_SCAN:
        if ((e = esp_wifi_scan_start(NULL, false)) != ESP_OK) { lock(); nb_scanned(s_brain, NULL, -1); unlock(); }
        break;
    case NA_JOIN:
        ESP_LOGI(TAG, "joining \"%s\"", to->ssid);
        if ((e = join_net(to)) != ESP_OK) { lock(); nb_lost(s_brain, NET_FAILED); unlock(); }
        break;
    case NA_LEAVE:
        esp_wifi_disconnect();
        break;
    }
    if (e != ESP_OK) ESP_LOGE(TAG, "step %d: %s", a, esp_err_to_name(e));
}

__attribute__((unused)) static void on_wire(bool in, uint32_t ip)   /* not through the queue: that is emptied when the radio goes off */
{
    lock();
    nb_wire(s_brain, in, ip != 0);
    s_wire_ip = ip;
    unlock();
    wake();
}
static void wire_turn(bool in, uint32_t ip)
{
    static bool was;
    static uint32_t was_ip;
    if (in != was) ESP_LOGI(TAG, "%s", in ? "the network cable is in: no Wi-Fi" : "the network cable is out: Wi-Fi again");
    if (ip && ip != was_ip) ESP_LOGI(TAG, "by cable: " IPSTR, IP2STR(&(esp_ip4_addr_t){ .addr = ip }));
    if (ip) ask_the_time();
    else if (was && !in) stop_the_time();   /* asked for again once there is another network */
    was = in;
    was_ip = ip;
}

static void wifi_task(void *arg)
{
    (void)arg;
#ifdef TAPEDECK_BOARD_COREBOARD1             /* before anything else: with the cable in the radio is never on */
    if (net_stack() == ESP_OK) net_wire_start(on_wire);
#endif
    for (;;) {
        net_act_t a;
        net_wanted_t w;
        net_state_t st;
        bool wired;
        uint32_t ip;
        do {
            w = net_wanted();
            lock();
            nb_need(s_brain, w.need, w.look);
            a = nb_next(s_brain, now_ms());
            net_saved_t to = s_brain->now;
            const bool write = s_brain->save;
            const net_mode_t mode = s_mode;
            s_brain->save = false;
            if (write) *s_book = s_brain->book;
            st = nb_state(s_brain);
            wired = s_brain->wire != NW_OUT;
            ip = s_wire_ip;
            unlock();
            if (write) save(s_book, mode);
            act(a, &to);
            memset(&to, 0, sizeof to);
            if (write) memset(s_book, 0, sizeof *s_book);
        } while (a != NA_NONE);
        wire_turn(wired, ip);
        net_tell(w, st == NET_ONLINE ? NET_YES : st == NET_OFF || st == NET_IDLE ? NET_NO : NET_PERHAPS);
        td_post(TD_EVT_WIFI, NULL, 0);
        lock();
        const int64_t ms = nb_wait_ms(s_brain, now_ms());
        unlock();
        ev_t e;
        if (xQueueReceive(s_queue, &e, ms == INT64_MAX ? portMAX_DELAY : (TickType_t)ms + 1)) heard(&e);
    }
}

/* The network it makes when it can join none. Without a screen that is an open one, also in a group: nobody could get to its page
 * (http://192.168.4.1/) to say which to join, or to read a password */
static void set_spare(void)
{
    net_saved_t own = { 0 };
#ifndef TD_HEADLESS
    own = s_brain->group;
#endif
    if (!own.ssid[0]) snprintf(own.ssid, sizeof own.ssid, "%s", deck_called());
    nb_spare(s_brain, s_mode == NET_ALWAYS ? &own : NULL);
}
static void set_mode(void)                  /* with the lock, or before the task is there */
{
    nb_on(s_brain, s_mode != NET_PROHIBIT);
    if (s_mode != NET_ALWAYS) nb_own_stays(s_brain, false);
    set_spare();
}
static void keep_up(void)                   /* without the lock: the task is told */
{
    static net_hold_t *hold;
    if (s_mode == NET_ALWAYS && !hold) hold = net_acquire(NULL, NULL);
    if (s_mode != NET_ALWAYS && hold) { net_release(hold); hold = NULL; }
}

void net_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_pausing = xSemaphoreCreateMutex();
    s_queue = xQueueCreate(12, sizeof(ev_t));
    s_brain = heap_caps_calloc(1, sizeof *s_brain, MALLOC_CAP_SPIRAM);
    s_book = heap_caps_calloc(1, sizeof *s_book, MALLOC_CAP_SPIRAM);
    if (!s_lock || !s_queue || !s_brain || !s_book) { s_queue = NULL; ESP_LOGE(TAG, "no memory for Wi-Fi"); return; }
    load();
#ifdef TD_NET                               /* the apps: the network is the computer's or the phone's, there is nothing to switch on or to pick */
    s_mode = NET_ALLOW;
    s_brain->book = (net_book_t){ .n = 1, .s = { { .ssid = TD_NET } } };
#endif
#ifdef TD_HEADLESS
    s_mode = NET_ALWAYS;                    /* whatever was saved: otherwise nobody could get to its page */
#endif
    set_mode();
    keep_up();
    if (xTaskCreatePinnedToCore(wifi_task, "net", 5120, NULL, 4, NULL, 0) != pdPASS) { s_queue = NULL; ESP_LOGE(TAG, "no memory for Wi-Fi"); }
}

/* ---- for the others ---- */
void net_info(net_info_t *o)
{
    memset(o, 0, sizeof *o);
    if (!s_queue) return;
    lock();
    const net_brain_t *b = s_brain;
    o->state = nb_state(b);
    o->mode = s_mode;
    const char *ssid;
    o->asked = nb_asked(b, &ssid);
    if (o->state == NET_JOINING || o->state == NET_ONLINE) memcpy(o->ssid, ssid, sizeof o->ssid);
    o->wired = b->wire != NW_OUT;
    if (o->wired) { o->asked = false; o->ssid[0] = 0; }
    o->own = !o->wired && b->phase == NP_OWN;
    o->guests = b->guests;
    if (o->own) snprintf(o->ip, sizeof o->ip, "192.168.4.1");
    else if (o->wired) { if (s_wire_ip) snprintf(o->ip, sizeof o->ip, IPSTR, IP2STR(&(esp_ip4_addr_t){ .addr = s_wire_ip })); }
    else if (o->state == NET_ONLINE) memcpy(o->ip, s_ip, sizeof o->ip);
    o->trouble = b->trouble;
    memcpy(o->trouble_with, b->trouble_with, sizeof o->trouble_with);
    if (b->on) o->n = nb_list(b, o->net);
    unlock();
}

bool net_on(void) { return s_queue && (s_brain->on || s_brain->wire); }

bool net_known(void)
{
    if (!s_queue) return false;
    lock();
    const bool any = s_brain->book.n > 0 || s_brain->wire;
    unlock();
    return any;
}

#define TELL(what) do { if (!s_queue) return; lock(); what; unlock(); wake(); } while (0)
void net_switch(net_mode_t to)
{
#ifdef TD_HEADLESS
    to = NET_ALWAYS;                        /* only the cable turns it off */
#endif
    TELL(s_mode = to; set_mode(); s_brain->save = true);
    keep_up();
}
void net_join(const char *ssid, const char *pass, bool hidden) { TELL(nb_join(s_brain, ssid, pass, hidden)); }
void net_forget(const char *ssid) { TELL(nb_forget(s_brain, ssid)); }
void net_forget_all(void) { TELL(for (int i = 0; i < NET_SAVED && s_brain->book.n; i++) nb_forget(s_brain, s_brain->book.s[0].ssid)); }

void net_group(const char *ssid, const char *pass)
{
    net_saved_t s = { 0 };
    if (ssid) { snprintf(s.ssid, sizeof s.ssid, "%s", ssid); snprintf(s.pass, sizeof s.pass, "%s", pass); }
    TELL(nb_group(s_brain, ssid ? &s : NULL); set_spare());
}
void net_own(bool on, bool by_hand) { TELL(nb_own(s_brain, on); nb_own_stays(s_brain, by_hand && s_mode == NET_ALWAYS)); }
bool net_wired(void) { return s_queue && s_brain->wire; }
bool net_is_on(bool *own)
{
    *own = false;
    if (!s_queue) return false;
    lock();
    const bool on = nb_state(s_brain) == NET_ONLINE;
    *own = !s_brain->wire && s_brain->phase == NP_OWN;
    unlock();
    return on;
}

static char *escaped(char *o, const char *end, const char *s)
{
    for (; *s && o + 2 < end; s++) { if (strchr("\\;,:\"", *s)) *o++ = '\\'; *o++ = *s; }
    *o = 0;
    return o;
}
bool net_qr(char out[NET_QR], char ssid[NET_SSID])
{
    if (!s_queue) return false;
    lock();
    const net_saved_t n = s_brain->now;
    const bool on = nb_state(s_brain) == NET_ONLINE && !s_brain->wire && n.ssid[0];
    unlock();
    if (!on) return false;
    snprintf(ssid, NET_SSID, "%s", n.ssid);
    const char *end = out + NET_QR - 12;
    char *o = out + snprintf(out, NET_QR, "WIFI:T:%s;S:", n.pass[0] ? "WPA" : "nopass");
    o = escaped(o, end, n.ssid);
    if (n.pass[0]) { memcpy(o, ";P:", 4); o = escaped(o + 3, end, n.pass); }
    snprintf(o, (size_t)(out + NET_QR - o), "%s;;", n.hidden ? ";H:true" : "");
    return o < end;
}

void net_holds_changed(void) { if (s_queue) wake(); }
