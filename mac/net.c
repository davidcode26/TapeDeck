/*
 * The Mac's network as the deck's Wi-Fi: one open network called TD_NET, which is there at once. The deck may use the
 * network only while somebody holds it (net_hold.h); whoever tries without stops the app, because on the board that would be a bug.
 */
#define CHIP_NET
#include "chip.h"
#include "net/net_wifi.h"
#ifdef __ANDROID__                       /* there ../android/tls.c does https and watches the network, through Java */
#include "../android/android.h"
#else
#include <Network/Network.h>
#include <Security/SecureTransport.h>
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#undef time
#pragma clang diagnostic ignored "-Wdeprecated-declarations"     /* Secure Transport: the one that works on a socket */

ESP_EVENT_DEFINE_BASE(WIFI_EVENT);
ESP_EVENT_DEFINE_BASE(IP_EVENT);

static _Atomic bool s_radio, s_online;
static char s_want[33];

static void need_wifi(const char *who)
{
    if (s_radio) return;
    fprintf(stderr, "\n*** %s uses the network while the deck's Wi-Fi is off ***\n\n", who);
    assert(!"network used while Wi-Fi is off");
}

/* ---- the deck's own sockets ---- */
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;
static int s_fd[32], s_fds;
static void keep(int fd)
{
    pthread_mutex_lock(&s_m);
    if (s_fds == 32) memmove(s_fd, s_fd + 1, sizeof *s_fd * (size_t)--s_fds);
    s_fd[s_fds++] = fd;
    pthread_mutex_unlock(&s_m);
}
static void cut_all(void)                    /* what was open breaks off, as on the board */
{
    pthread_mutex_lock(&s_m);
    for (int i = 0; i < s_fds; i++) shutdown(s_fd[i], SHUT_RDWR);           /* closed ones aren't there any more, which does no harm */
    s_fds = 0;
    pthread_mutex_unlock(&s_m);
}
int chip_socket(int d, int t, int p)
{
    need_wifi("a socket");
    if (!s_online) { errno = ENETUNREACH; return -1; }
    const int fd = socket(d, t, p);
    if (fd >= 0) {
#ifdef SO_NOSIGPIPE                          /* on Android no thread of the app gets that signal */
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &(int){ 1 }, sizeof(int));
#endif
        keep(fd);
    }
    return fd;
}
static void done_with(int fd)
{
    pthread_mutex_lock(&s_m);
    for (int i = 0; i < s_fds; i++) if (s_fd[i] == fd) { s_fd[i] = s_fd[--s_fds]; break; }
    pthread_mutex_unlock(&s_m);
    close(fd);
}

/* ---- the Wi-Fi chip ---- */
/* The one that others on the Wi-Fi or the cable know it by. An iPhone has more, and the first is the mobile network's; a VPN has one, too */
static int near_by(const struct ifaddrs *i)
{
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || i->ifa_flags & IFF_LOOPBACK || !(i->ifa_flags & IFF_RUNNING)) return 0;
    const uint32_t a = ntohl(((const struct sockaddr_in *)(const void *)i->ifa_addr)->sin_addr.s_addr);
    if (i->ifa_flags & IFF_POINTOPOINT || !(i->ifa_flags & IFF_BROADCAST)) return 1;
    if (a >> 16 == 0xa9fe) return 2;         /* 169.254: made up, as nobody gave it one */
#ifdef __ANDROID__
    return strncmp(i->ifa_name, "wlan", 4) && strncmp(i->ifa_name, "eth", 3) ? 3 : 4;
#else
    return strncmp(i->ifa_name, "en", 2) ? 3 : 4;        /* 3: its own hotspot, bridges */
#endif
}
static uint32_t my_address(int *kind)         /* kind: near_by's, NULL is fine */
{
    struct ifaddrs *all = NULL;
    uint32_t a = htonl(INADDR_LOOPBACK);
    int best = 0;
    if (!getifaddrs(&all))
        for (struct ifaddrs *i = all; i; i = i->ifa_next)
            if (near_by(i) > best) { best = near_by(i); a = ((struct sockaddr_in *)(void *)i->ifa_addr)->sin_addr.s_addr; }
    if (all) freeifaddrs(all);
    if (kind) *kind = best;
    return a;
}
static _Atomic uint32_t s_told;
static void tell_address(void)
{
    const ip_event_got_ip_t e = { .ip_info.ip.addr = s_told = my_address(NULL) };
    chip_event_post(IP_EVENT, IP_EVENT_STA_GOT_IP, &e, sizeof e);
}
/* A phone goes from one Wi-Fi to another while the app is open, or has none for a while: then the deck is told so, and tries again at once when there
 * is one. Its own hotspot is a network too, also without internet */
static _Atomic bool s_none;
static void changed(bool internet)
{
    int kind = 0;
    const uint32_t a = my_address(&kind);
    const bool none = !internet && kind < 3, was = s_none;
    s_none = none;
    if (none && s_online) {
        s_online = false;
        cut_all();
        const wifi_event_sta_disconnected_t e = { WIFI_REASON_NO_AP_FOUND };
        chip_event_post(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &e, sizeof e);
    } else if (!none && was && s_radio && !s_online) net_join(TD_NET, "", false);
    else if (s_online && a != s_told) tell_address();
}
#ifdef __ANDROID__
void and_net_changed(bool internet) { changed(internet); }
void and_net_close(int fd) { done_with(fd); }
static void watch(void) { and_net_watch(); }
#else
static void watch(void)
{
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        static nw_path_monitor_t m;
        m = nw_path_monitor_create();
        nw_path_monitor_set_queue(m, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
        nw_path_monitor_set_update_handler(m, ^(nw_path_t p) { changed(nw_path_get_status(p) == nw_path_status_satisfied); });
        nw_path_monitor_start(m);
    });
}
#endif
esp_err_t esp_wifi_init(const wifi_init_config_t *c) { (void)c; return ESP_OK; }
esp_err_t esp_wifi_deinit(void) { return ESP_OK; }
esp_err_t esp_wifi_start(void) { s_radio = true; mac_says(false, true); watch(); return ESP_OK; }
esp_err_t esp_wifi_stop(void) { s_radio = s_online = false; mac_says(false, false); cut_all(); return ESP_OK; }
esp_err_t esp_wifi_set_config(int itf, wifi_config_t *c) { (void)itf; memcpy(s_want, c->sta.ssid, 32); s_want[32] = 0; return ESP_OK; }
static void connect_task(void *arg)
{
    (void)arg;
    vTaskDelay(600);
    if (s_radio && !s_none && !strcmp(s_want, TD_NET)) {
        s_online = true;
        tell_address();
    } else if (s_radio) {
        const wifi_event_sta_disconnected_t e = { WIFI_REASON_NO_AP_FOUND };
        chip_event_post(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &e, sizeof e);
    }
    vTaskDelete(NULL);
}
esp_err_t esp_wifi_connect(void) { return xTaskCreatePinnedToCore(connect_task, "wifi", 0, NULL, 5, NULL, 0) ? ESP_OK : ESP_FAIL; }
esp_err_t esp_wifi_disconnect(void)
{
    if (!s_online) return ESP_OK;
    s_online = false;
    cut_all();
    const wifi_event_sta_disconnected_t e = { WIFI_REASON_ASSOC_LEAVE };
    return chip_event_post(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &e, sizeof e);
}
static void scan_task(void *arg)
{
    (void)arg;
    vTaskDelay(1500);
    const wifi_event_sta_scan_done_t e = { 0 };
    if (s_radio) chip_event_post(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, &e, sizeof e);
    vTaskDelete(NULL);
}
esp_err_t esp_wifi_scan_start(const void *cfg, bool block) { (void)cfg; (void)block; return xTaskCreatePinnedToCore(scan_task, "wifi", 0, NULL, 5, NULL, 0) ? ESP_OK : ESP_FAIL; }
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *n, wifi_ap_record_t *r) { *n = 1; r[0] = (wifi_ap_record_t){ .ssid = TD_NET, .primary = 6, .rssi = -42, .authmode = WIFI_AUTH_OPEN }; return ESP_OK; }

void sntp_sync_time(struct timeval *tv);
static void sntp_task(void *arg)
{
    (void)arg;
    vTaskDelay(300);
    struct timeval tv;
    gettimeofday(&tv, NULL);
    if (s_online) sntp_sync_time(&tv);
    vTaskDelete(NULL);
}
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *c) { (void)c; return xTaskCreatePinnedToCore(sntp_task, "sntp", 0, NULL, 5, NULL, 0) ? ESP_OK : ESP_FAIL; }

#ifndef __ANDROID__
/* ---- https ---- */
struct esp_tls { int fd; bool shaking; SSLContextRef ssl; };
esp_err_t esp_crt_bundle_attach(void *conf) { (void)conf; return ESP_OK; }     /* the Mac's own certificates */
esp_tls_t *esp_tls_init(void) { esp_tls_t *t = calloc(1, sizeof *t); if (t) t->fd = -1; return t; }

static OSStatus tls_in(SSLConnectionRef c, void *p, size_t *n)
{
    const int fd = ((const esp_tls_t *)c)->fd;
    size_t got = 0;
    while (got < *n) {
        const ssize_t k = read(fd, (uint8_t *)p + got, *n - got);
        if (k > 0) { got += (size_t)k; continue; }
        if (k < 0 && errno == EINTR) continue;
        *n = got;
        return !k ? errSSLClosedGraceful : errno == EAGAIN ? errSSLWouldBlock : errSSLClosedAbort;
    }
    return noErr;
}
static OSStatus tls_out(SSLConnectionRef c, const void *p, size_t *n)
{
    const int fd = ((const esp_tls_t *)c)->fd;
    size_t sent = 0;
    while (sent < *n) {
        const ssize_t k = write(fd, (const uint8_t *)p + sent, *n - sent);
        if (k > 0) { sent += (size_t)k; continue; }
        if (k < 0 && errno == EINTR) continue;
        *n = sent;
        return errno == EAGAIN ? errSSLWouldBlock : errSSLClosedAbort;
    }
    return noErr;
}

int esp_tls_conn_new_async(const char *host, int len, int port, const esp_tls_cfg_t *c, esp_tls_t *t)
{
    char name[256], num[8];
    need_wifi(host);
    if (!s_online) return -1;
    if (t->fd < 0) {
        snprintf(name, sizeof name, "%.*s", len, host);
        snprintf(num, sizeof num, "%d", port);
        const struct addrinfo want = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };      /* the board has IPv4 only */
        struct addrinfo *a = NULL;
        if (getaddrinfo(name, num, &want, &a) || !a) return -1;
        t->fd = chip_socket(AF_INET, SOCK_STREAM, 0);
        if (t->fd >= 0) fcntl(t->fd, F_SETFL, fcntl(t->fd, F_GETFL) | O_NONBLOCK);
        const bool ok = t->fd >= 0 && (!connect(t->fd, a->ai_addr, a->ai_addrlen) || errno == EINPROGRESS);
        freeaddrinfo(a);
        if (!ok) return -1;
        if (c->is_plain_tcp) return 1;
        t->ssl = SSLCreateContext(NULL, kSSLClientSide, kSSLStreamType);
        if (!t->ssl || SSLSetIOFuncs(t->ssl, tls_in, tls_out) || SSLSetConnection(t->ssl, t) || SSLSetPeerDomainName(t->ssl, name, strlen(name)) || SSLSetProtocolVersionMin(t->ssl, kTLSProtocol12)) return -1;
    }
    if (!t->shaking) {
        struct pollfd p = { t->fd, POLLOUT, 0 };
        if (poll(&p, 1, c->timeout_ms) <= 0) return -1;
        int e = 0;
        if (getsockopt(t->fd, SOL_SOCKET, SO_ERROR, &e, &(socklen_t){ sizeof e }) || e) return -1;
        t->shaking = true;
    }
    const OSStatus e = SSLHandshake(t->ssl);
    if (e && e != errSSLWouldBlock) chip_log('W', "tls", "%.*s: %d", len, host, (int)e);
    return !e ? 1 : e == errSSLWouldBlock ? 0 : -1;
}
ssize_t esp_tls_conn_write(esp_tls_t *t, const void *p, size_t n)
{
    if (!t->ssl) return write(t->fd, p, n);
    size_t done = 0;
    OSStatus e = SSLWrite(t->ssl, p, n, &done);
    for (int i = 0; e == errSSLWouldBlock && i < 50; i++) {              /* it has taken the bytes and only has to get rid of them */
        struct pollfd f = { t->fd, POLLOUT, 0 };
        poll(&f, 1, 100);
        size_t none;
        e = SSLWrite(t->ssl, NULL, 0, &none);
        done = n;
    }
    return e ? -1 : (ssize_t)done;
}
ssize_t esp_tls_conn_read(esp_tls_t *t, void *p, size_t n)
{
    if (!t->ssl) return read(t->fd, p, n);
    size_t got = 0;
    const OSStatus e = SSLRead(t->ssl, p, n, &got);
    if (got) return (ssize_t)got;
    return e == errSSLWouldBlock ? ESP_TLS_ERR_SSL_WANT_READ : e == errSSLClosedGraceful || e == errSSLClosedNoNotify ? 0 : -1;
}
ssize_t esp_tls_get_bytes_avail(esp_tls_t *t) { size_t n = 0; if (t->ssl) SSLGetBufferedReadSize(t->ssl, &n); return (ssize_t)n; }
esp_err_t esp_tls_get_conn_sockfd(esp_tls_t *t, int *fd) { *fd = t->fd; return ESP_OK; }
int esp_tls_conn_destroy(esp_tls_t *t)
{
    if (t->ssl) CFRelease(t->ssl);
    if (t->fd >= 0) done_with(t->fd);
    free(t);
    return 0;
}
#endif
