/* Music servers: what they are asked and answer (subsonic.c, dlna.c), how they are found (mdns_ask.c), and the client (server.c)
 * with the real fetcher, library and files, against a pretend server on this computer that refuses, breaks off, and lies.
 *   test_server                          all of that
 *   test_server find                     who announces _subsonic._tcp on this network, and which DLNA servers answer
 *   test_server moved                    a DLNA server that is found, and found again at another port: needs multicast
 *   test_server live URL USER PASSWORD   copies everything a real server has into the test's folder */
#include "app/app_events.h"
#include "app/app_state.h"
#include "esp_tls.h"
#include "esp_timer.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include "audiofiles/media_read.h"
#include "play/player.h"
#include "audiofiles/flac_file.h"
#include "rec/rec_files.h"
#include "rec/recorder.h"
#include "minimdns/mdns_ask.h"
#include "server/dlna.h"
#include "server/server.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); _exit(1); } } while (0)

/* ================ the platform ================ */
typedef struct { pthread_mutex_t m; pthread_cond_t c; int n; } note_t;
/* both tasks share one bell: they look for themselves what it was about */
static note_t s_note = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0 };
void xTaskNotifyGive(TaskHandle_t t) { (void)t; pthread_mutex_lock(&s_note.m); s_note.n++; pthread_cond_broadcast(&s_note.c); pthread_mutex_unlock(&s_note.m); }
uint32_t ulTaskNotifyTake(int clear, TickType_t w)
{
    (void)clear;
    static __thread int seen;
    struct timespec t; clock_gettime(CLOCK_REALTIME, &t);
    const TickType_t ms = w > 20 ? 20 : w;                 /* time runs faster than on the deck */
    t.tv_nsec += (long)ms * 1000000; t.tv_sec += t.tv_nsec / 1000000000; t.tv_nsec %= 1000000000;
    pthread_mutex_lock(&s_note.m);
    while (seen == s_note.n) if (pthread_cond_timedwait(&s_note.c, &s_note.m, &t)) break;
    const uint32_t got = (uint32_t)(s_note.n - seen);
    seen = s_note.n;
    pthread_mutex_unlock(&s_note.m);
    return got;
}
int64_t esp_timer_get_time(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
esp_err_t esp_crt_bundle_attach(void *c) { (void)c; return 0; }
static _Atomic deck_state_t s_deck = DECK_STOPPED; deck_state_t app_state_get(void) { return s_deck; }
static _Atomic int32_t s_lead = INT32_MAX; int32_t player_lead_ms(void) { return s_lead; }
uint32_t recorder_radio(void) { return 0; }
static _Atomic uint64_t s_room = 64000000000ull; bool board_sd_space(uint64_t *a, uint64_t *f) { *a = 64000000000ull; *f = s_room; return true; }
static atomic_bool s_wifi = true;
bool net_on(void) { return s_wifi; }
static atomic_int s_news;
void net_holds_changed(void) { s_news++; }
static void *wifi(void *a) { (void)a; for (int seen = -1;; usleep(500)) { const int n = s_news; if (n != seen) { seen = n; const net_wanted_t w = net_wanted(); if (w.need) net_tell(w, s_wifi ? NET_YES : NET_NO); } } return NULL; }
static uint8_t s_nvs[1024]; static _Atomic size_t s_nvs_n;
int nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n) { (void)h; (void)k; if (!s_nvs_n || *n < s_nvs_n) return -1; memcpy(v, s_nvs, *n = s_nvs_n); return 0; }
int nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n) { (void)h; (void)k; CHECK(n <= sizeof s_nvs); memcpy(s_nvs, v, s_nvs_n = n); return 0; }
static atomic_int s_added; static uint32_t s_added_id; static char s_of[96];
static atomic_int s_events, s_library, s_over, s_off, s_cover;
esp_err_t td_post(td_event_id_t id, const void *d, size_t n)
{ if (id == TD_EVT_ADDED) { const td_added_t *a = d; CHECK(n == sizeof *a); s_added++; s_added_id = a->id; memcpy(s_of, a->of, sizeof s_of); return 0; }
  const td_server_ev_t *e = d; CHECK(id == TD_EVT_SERVER && n == sizeof *e); s_events++; if (e->save) sv_save(); if (e->library) s_library++; if (e->off) s_off++; if (e->cover) s_cover++; if (e->over) s_over++; return 0; }

/* ESP-TLS without the TLS, on real sockets */
typedef struct { esp_tls_t t; int fd; } conn_t;
esp_tls_t *esp_tls_init(void) { conn_t *c = calloc(1, sizeof *c); c->fd = -1; return &c->t; }
int esp_tls_conn_destroy(esp_tls_t *t) { conn_t *c = (conn_t *)t; if (c->fd >= 0) close(c->fd); free(c); return 0; }
int esp_tls_conn_new_async(const char *h, int n, int port, const esp_tls_cfg_t *cfg, esp_tls_t *t)
{
    conn_t *c = (conn_t *)t; char host[256], p[8]; struct addrinfo hint = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM }, *a = NULL;
    CHECK(cfg->is_plain_tcp);
    snprintf(host, sizeof host, "%.*s", n, h); snprintf(p, sizeof p, "%d", port);
    if (getaddrinfo(host, p, &hint, &a) || !a) return -1;
    c->fd = socket(AF_INET, SOCK_STREAM, 0);
    const bool ok = connect(c->fd, a->ai_addr, a->ai_addrlen) == 0;
    freeaddrinfo(a);
    fcntl(c->fd, F_SETFL, fcntl(c->fd, F_GETFL) | O_NONBLOCK);
    return ok ? 1 : -1;
}
ssize_t esp_tls_conn_write(esp_tls_t *t, const void *p, size_t n) { return send(((conn_t *)t)->fd, p, n, MSG_NOSIGNAL); }
ssize_t esp_tls_conn_read(esp_tls_t *t, void *p, size_t n) { return recv(((conn_t *)t)->fd, p, n, 0); }
ssize_t esp_tls_get_bytes_avail(esp_tls_t *t) { (void)t; return 0; }
esp_err_t esp_tls_get_conn_sockfd(esp_tls_t *t, int *fd) { *fd = ((conn_t *)t)->fd; return 0; }

/* ================ the pretend server ================ */
#define USER "ann & co"
#define PASS "s\xC3\xA9same#1"
static struct {
    atomic_bool no_download, no_raw, no_range, no_length, forbidden, slow, short_list, few, no_exts, no_search, dl_gone, dl_renamed;
    atomic_int  songs;                                     /* a search for nothing finds so many */
    atomic_int  cut;                                       /* so many answers break off half way */
    atomic_int  downloads, raws, mp3s, ranges, covers, asked, wrong, posts, bad_posts, dl_songs;
} v;
static int s_port;
static uint8_t *s_file[4]; static size_t s_len[4];        /* mp3, flac, "alac", jpeg */
enum { F_MP3, F_FLAC, F_ALAC, F_JPEG };

static void say(int fd, const char *status, const char *type, const uint8_t *d, size_t n, size_t from, bool cut)
{
    char h[400]; int k = snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Type: %s\r\nConnection: close\r\n", status, type);
    if (!v.no_length) k += snprintf(h + k, sizeof h - (size_t)k, "Content-Length: %zu\r\n", n - from);
    if (from) k += snprintf(h + k, sizeof h - (size_t)k, "Content-Range: bytes %zu-%zu/%zu\r\n", from, n - 1, n);
    k += snprintf(h + k, sizeof h - (size_t)k, "\r\n");
    send(fd, h, (size_t)k, MSG_NOSIGNAL);
    const size_t end = cut ? from + (n - from) / 2 : n;
    for (size_t i = from; i < end;) { const size_t m = end - i < 8192 ? end - i : 8192; const ssize_t w = send(fd, d + i, m, MSG_NOSIGNAL); if (w <= 0) break; i += (size_t)w; if (v.slow) usleep(3000); }
}
#define OPEN  "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<subsonic-response xmlns=\"http://subsonic.org/restapi\" status=\"%s\" version=\"1.16.1\" type=\"pretend\" openSubsonic=\"true\">"
static void xml(int fd, bool ok, const char *body) { static __thread char b[400000]; const int n = snprintf(b, sizeof b, OPEN "%s</subsonic-response>", ok ? "ok" : "failed", body); say(fd, "200 OK", "application/xml", (uint8_t *)b, (size_t)n, 0, false); }
static bool arg(const char *q, const char *k, char *out, size_t cap)
{
    char key[40]; snprintf(key, sizeof key, "&%s=", k); const char *p = strstr(q, key); size_t n = 0; out[0] = 0; if (!p) return false;
    for (p += strlen(key); *p && *p != '&' && *p != ' ' && n < cap - 1; p++) if (*p == '%') { char x[3] = { p[1], p[2], 0 }; out[n++] = (char)strtol(x, NULL, 16); p += 2; } else out[n++] = *p;
    out[n] = 0; return true;
}
#define ALBUMS 1203
/* ---- the same computer as a DLNA server. Song i of album i / 10; what kind of file: i % 10. Every song stands in a second list, under another id ---- */
#define UDN "uuid:4d696e69-444c-164e-9d41-0242ac110002"
static const char *dl_ip = "127.0.0.1"; static atomic_int s_dl_port;
static int put_text(char *o, size_t cap, const char *s) { int n = 0; for (; *s && (size_t)n + 6 < cap; s++) n += snprintf(o + n, cap - (size_t)n, *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '&' ? "&amp;" : *s == '"' ? "&quot;" : "%c", *s); return n; }
static int dl_item(char *b, size_t cap, int i, const char *id)
{
    const int k = i % 10; char u[100], res[900]; int n = 0; snprintf(u, sizeof u, "http://%s:%d/MediaItems", dl_ip, s_dl_port);
    const char *mime = k == 1 ? "audio/x-flac" : k == 2 || k == 3 ? "audio/x-ape" : k == 4 ? "audio/mp4" : "audio/mpeg"; const size_t size = k == 1 ? s_len[F_FLAC] : s_len[F_MP3];
    if (k == 2) n = snprintf(res, sizeof res, "<res protocolInfo=\"http-get:*:audio/mpeg:DLNA.ORG_PN=MP3;DLNA.ORG_CI=1\" duration=\"0:00:26.000\">%s/%d.as.mp3?a=1&amp;b=2</res>", u, i);
    n += snprintf(res + n, sizeof res - (size_t)n, "<res size=\"%zu\" duration=\"0:01:26.500\" bitrate=\"16000\" protocolInfo=\"http-get:*:%s:DLNA.ORG_OP=01;DLNA.ORG_CI=0\">%s/%d.x</res>", size, mime, u, i);
    if (k == 5) snprintf(res + n, sizeof res - (size_t)n, "<upnp:albumArtURI dlna:profileID=\"JPEG_TN\">http://10.1.2.3/elsewhere.jpg</upnp:albumArtURI>"); else if (k != 6) snprintf(res + n, sizeof res - (size_t)n, "<upnp:albumArtURI dlna:profileID=\"JPEG_TN\">/AlbumArt/%d.jpg</upnp:albumArtURI>", i);
    return snprintf(b, cap, "<item id=\"%s\" parentID=\"1$4\" restricted=\"1\" refID=\"64$0$%d\"><dc:title>Song &lt;%d&gt; &amp; more</dc:title><upnp:class>object.item.audioItem.musicTrack</upnp:class><dc:creator>Somebody</dc:creator><upnp:artist role=\"AlbumArtist\">Band %d</upnp:artist><upnp:artist>Band %d%s</upnp:artist><upnp:album>Disc %d</upnp:album><upnp:genre>Pop</upnp:genre><upnp:originalTrackNumber>%d</upnp:originalTrackNumber>%s</item>", id, i, i, i / 50, i / 50, k == 7 ? " feat. X" : "", i / 10, k + 1, res);
}
static bool between(const char *q, const char *tag, char *out, size_t cap)
{ char o[40]; snprintf(o, sizeof o, "<%s>", tag); const char *a = strstr(q, o), *e; if (!a || !(e = strchr(a += strlen(o), '<')) || (size_t)(e - a) >= cap) return false; memcpy(out, a, (size_t)(e - a)); out[e - a] = 0; return true; }
static void dl_ctl(int fd, const char *q)
{
    static __thread char d[400000], w[1000000]; char id[600] = "", from[16] = "", count[16] = "", flag[30] = ""; const bool search = strstr(q, "SOAPACTION: \"urn:schemas-upnp-org:service:ContentDirectory:1#Search\"") != NULL;
    if (!strstr(q, "</s:Envelope>")) return;                                             /* it has hung up in the middle: it may */
    v.posts++;
    if (!strstr(q, "Content-Type: text/xml") || !between(q, search ? "SearchCriteria" : "ObjectID", id, sizeof id) || !between(q, "StartingIndex", from, sizeof from) || !between(q, "RequestedCount", count, sizeof count) || (!search && (!strstr(q, "ContentDirectory:1#Browse\"") || !between(q, "BrowseFlag", flag, sizeof flag)))) { v.bad_posts++; say(fd, "400 Bad Request", "text/plain", (const uint8_t *)"?", 1, 0, false); return; }
    int at = atoi(from), many = atoi(count), n = 0, total = 0, k = snprintf(d, sizeof d, "<DIDL-Lite xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\">"); char x[80];
    bool no = false; if (many > 60) many = 60;                                          /* fewer than one asks for */
    #define SAY(...) k += snprintf(d + k, sizeof d - (size_t)k, __VA_ARGS__)
    if (search && v.no_search) no = true;
    else if ((search && strstr(id, "audioItem")) || !strcmp(id, "1$4") || !strcmp(id, "1$5")) { total = v.dl_songs; for (int i = at; i < total && n < many; i++, n++) { if (search) snprintf(x, sizeof x, v.dl_renamed ? "65$1$%d" : "64$0$%d", i); else snprintf(x, sizeof x, "%s$a/b%%%d", id, i); k += dl_item(d + k, sizeof d - (size_t)k, i, x); } }
    else if (search || !strcmp(id, "1$F")) { total = 2; n = 2; SAY("<container id=\"1$F$0\" childCount=\"3\"><dc:title>Party &amp; so</dc:title><upnp:class>object.container.playlistContainer</upnp:class></container><container id=\"1$F$1\"><dc:title>None</dc:title><upnp:class>object.container.playlistContainer</upnp:class></container>"); }
    else if (!strcmp(id, "1$F$0")) { static const int l[] = { 21, 3, 20 }; total = n = 3; for (int i = 0; i < 3; i++) { snprintf(x, sizeof x, "1$F$0$%d", l[i]); k += dl_item(d + k, sizeof d - (size_t)k, l[i], x); } }
    else if (!strcmp(id, "1$F$1")) { }
    else if (!strcmp(id, "0")) { total = 3; n = 3; SAY("<container id=\"1\" childCount=\"3\"><dc:title>Music</dc:title><upnp:class>object.container.storageFolder</upnp:class></container><container id=\"3\"><dc:title>Pictures</dc:title><upnp:class>object.container.storageFolder</upnp:class></container><container id=\"0\"><dc:title>Itself</dc:title><upnp:class>object.container</upnp:class></container>"); }
    else if (!strcmp(id, "1")) { total = 3; n = 3; SAY("<container id=\"1$F\"/><container id=\"1$F\"><dc:title>Playlists</dc:title><upnp:class>object.container.storageFolder</upnp:class></container><container id=\"1$4\"><dc:title>All</dc:title><upnp:class>object.container.storageFolder</upnp:class></container><container id=\"1$5\"><dc:title>All again</dc:title><upnp:class>object.container.storageFolder</upnp:class></container>"); }
    else if (!strcmp(id, "3")) { total = n = 1; SAY("<item id=\"3$1\"><dc:title>P</dc:title><upnp:class>object.item.imageItem.photo</upnp:class><res protocolInfo=\"http-get:*:image/jpeg:*\">http://127.0.0.1/p.jpg</res></item>"); }
    else if (!strcmp(flag, "BrowseMetadata") && strrchr(id, '$')) { const char *c = strrchr(id, '$') + 1; if (!strncmp(c, "a/b%", 4)) c += 4; const int i = atoi(c); if (v.dl_gone || i >= v.dl_songs) no = true; else { total = n = 1; k += dl_item(d + k, sizeof d - (size_t)k, i, id); } }
    else no = true;
    SAY("</DIDL-Lite>");
    if (no) { const char *f = "<s:Envelope><s:Body><s:Fault><faultstring>UPnPError</faultstring><detail><UPnPError><errorCode>701</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>"; say(fd, "500 Internal Server Error", "text/xml", (const uint8_t *)f, strlen(f), 0, false); return; }
    const char *verb = search ? "Search" : "Browse"; int m = snprintf(w, sizeof w, "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body><u:%sResponse xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\"><Result>", verb);
    m += put_text(w + m, sizeof w - 400 - (size_t)m, d); m += snprintf(w + m, sizeof w - (size_t)m, "</Result>\n<NumberReturned>%d</NumberReturned>\n<TotalMatches>%d</TotalMatches>\n<UpdateID>7</UpdateID></u:%sResponse></s:Body></s:Envelope>", n, total, verb);
    say(fd, "200 OK", "text/xml; charset=\"utf-8\"", (uint8_t *)w, (size_t)m, 0, false);
}
#define DESC "<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device><deviceType>" DL_SERVER "</deviceType><friendlyName>NAS: &amp;Music</friendlyName><UDN>" UDN "</UDN><iconList><icon><url>/i.png</url></icon></iconList><serviceList>" \
    "<service><serviceType>urn:schemas-upnp-org:service:ConnectionManager:1</serviceType><controlURL>/no</controlURL></service><service><serviceType>urn:schemas-upnp-org:service:ContentDirectory:1</serviceType><serviceId>urn:upnp-org:serviceId:ContentDirectory</serviceId><controlURL>/ctl/ContentDir</controlURL><eventSubURL>/evt</eventSubURL></service></serviceList></device></root>"
static bool dl_serve_it(int fd, const char *q, size_t from)
{
    int i;
    if (!strncmp(q, "GET /rootDesc.xml ", 18)) say(fd, "200 OK", "text/xml", (const uint8_t *)DESC, sizeof DESC - 1, 0, false);
    else if (!strncmp(q, "POST /ctl/ContentDir ", 21)) dl_ctl(fd, q);
    else if (sscanf(q, "GET /AlbumArt/%d.jpg", &i) == 1) { v.covers++; say(fd, "200 OK", "image/jpeg", s_file[F_JPEG], s_len[F_JPEG], 0, false); }
    else if (sscanf(q, "GET /MediaItems/%d.", &i) == 1) {
        const bool as = strstr(q, ".as.mp3&a=1&b=2 ") != NULL; if (as) v.mp3s++; else v.downloads++;
        const int f = as ? F_MP3 : i % 10 == 1 ? F_FLAC : i % 10 == 4 ? F_ALAC : F_MP3; const bool cut = v.cut > 0; if (cut) v.cut--;
        say(fd, from ? "206 Partial Content" : "200 OK", "audio/mpeg", s_file[f], s_len[f], from, cut);
    } else return false;
    return true;
}
static void *serve(void *x)
{
    const int fd = (int)(intptr_t)x; char q[2048]; size_t n = 0;
    while (n < sizeof q - 1) { const ssize_t k = recv(fd, q + n, sizeof q - 1 - n, 0); if (k <= 0) break; n += (size_t)k; q[n] = 0; const char *e = strstr(q, "\r\n\r\n"), *l = strstr(q, "Content-Length: "); if (e && (q[0] != 'P' || !l || strlen(e + 4) >= strtoul(l + 16, NULL, 10))) break; }
    q[n] = 0; v.asked++;
    char u[80], t[40], s[40], id[80], both[160], want[33], f[16], m[32] = "";
    sscanf(q, "GET /music/rest/%31[^.]", m);
    char *amp = strchr(q, '?'); if (amp) *amp = '&';
    arg(q, "u", u, sizeof u); arg(q, "t", t, sizeof t); arg(q, "s", s, sizeof s); arg(q, "id", id, sizeof id); arg(q, "format", f, sizeof f);
    snprintf(both, sizeof both, "%s%s", PASS, s); sub_md5(both, strlen(both), want);
    unsigned long long from = 0; const char *r = strstr(q, "Range: bytes="); if (r) { from = strtoull(r + 13, NULL, 10); v.ranges++; } if (v.no_range) from = 0;
    const char *st = from ? "206 Partial Content" : "200 OK";
    if (dl_serve_it(fd, q, (size_t)from)) { }
    else if (!m[0]) say(fd, "404 Not Found", "text/html", (const uint8_t *)"<html>", 6, 0, false);
    else if (strcmp(u, USER) || strcmp(t, want) || strlen(s) < 6) { v.wrong++; xml(fd, false, "<error code=\"40\" message=\"Wrong username or password\"/>"); }
    else if (!strcmp(m, "getAlbumList2")) {
        char z[16], o[16]; arg(q, "size", z, sizeof z); arg(q, "offset", o, sizeof o); static __thread char b[300000]; int k = snprintf(b, sizeof b, "<albumList2>");
        for (int i = atoi(o); i < (v.few ? 7 : ALBUMS) && i < atoi(o) + atoi(z); i++) k += snprintf(b + k, sizeof b - (size_t)k, "<album id=\"al-%d\" name=\"Album %d &amp; more\" artist=\"Bj&#xF6;rk\" songCount=\"5\" year=\"1997\"><genres name=\"Pop\"></genres></album>", i, i);
        snprintf(b + k, sizeof b - (size_t)k, "</albumList2>"); xml(fd, true, b);
    }
    else if (!strcmp(m, "getOpenSubsonicExtensions")) { if (v.no_exts) say(fd, "404 Not Found", "text/plain", (const uint8_t *)"?", 1, 0, false); else xml(fd, true, "<openSubsonicExtensions name=\"transcodeOffset\"><versions>1</versions></openSubsonicExtensions><openSubsonicExtensions name=\"formPost\"/>"); }
    else if (!strcmp(m, "search3") && arg(q, "query", id, sizeof id) && !id[0]) {
        char z[16], o[16]; arg(q, "songCount", z, sizeof z); arg(q, "songOffset", o, sizeof o); static __thread char b[300000]; int k = snprintf(b, sizeof b, "<searchResult3>");
        for (int i = atoi(o); i < v.songs && i < atoi(o) + atoi(z); i++) k += snprintf(b + k, sizeof b - (size_t)k, "<song id=\"x%d\" title=\"Song %d\" album=\"Al %d\" albumId=\"al-%d\" artist=\"Ar %d\" track=\"%d\" coverArt=\"c%d\" genre=\"Pop\" suffix=\"%s\" size=\"4000000\" duration=\"100\"><genres name=\"Pop\"/></song>", i, i, i / 10, i / 10, i / 50, i % 10 + 1, i, i % 3 ? "mp3" : "flac");
        snprintf(b + k, sizeof b - (size_t)k, "</searchResult3>"); xml(fd, true, b);
    }
    else if (!strcmp(m, "search3")) xml(fd, true, "<searchResult3><album id=\"al-1\" name=\"One\" artist=\"X\" songCount=\"5\"/><song id=\"s1\" title=\"Hit\" album=\"One\" albumId=\"al-1\" artist=\"X\"/><song id=\"s9\" title=\"Another &quot;hit&quot;\" album=\"Nine\" albumId=\"al-9\" artist=\"Y\"/></searchResult3>");
    else if (!strcmp(m, "getAlbum")) {
        char b[4000]; const char *no = strrchr(id, '-'); no = no ? no + 1 : "x";
        snprintf(b, sizeof b, "<album id=\"%s\" name=\"Album: %s?\" artist=\"AC/DC\" songCount=\"5\" coverArt=\"c\"><song id=\"mp3-%s\" title=\"First\" track=\"1\" artist=\"AC/DC\" suffix=\"mp3\" coverArt=\"c-%s\" duration=\"26\" size=\"%zu\" isDir=\"false\"/>"
                 "<song id=\"flac-%s\" title=\"Second\" track=\"2\" discNumber=\"2\" artist=\"AC/DC\" suffix=\"flac\" coverArt=\"c-%s\" duration=\"3\" size=\"%zu\"/><song id=\"alac-%s\" title=\"Third\" track=\"3\" suffix=\"m4a\" duration=\"26\" size=\"999\"/>"
                 "<song id=\"ape-%s\" title=\"Fourth\" track=\"4\" suffix=\"ape\" duration=\"26\"/><song id=\"gone-%s\" title=\"Fifth\" track=\"5\" suffix=\"mp3\"/></album>", id, no, no, no, s_len[F_MP3], no, no, s_len[F_FLAC], no, no, no);
        xml(fd, true, b);
    }
    else if (!strcmp(m, "getSong") && !strncmp(id, "gone", 4)) xml(fd, false, "<error code=\"70\" message=\"Song not found\"/>");
    else if (!strcmp(m, "getSong")) { char b[500]; const char *no = strrchr(id, '-'); no = no ? no + 1 : "x"; snprintf(b, sizeof b, "<song id=\"%s\" title=\"%s\" album=\"Album: %s?\" albumId=\"al-%s\" artist=\"AC/DC\" displayAlbumArtist=\"AC/DC\" track=\"1\" suffix=\"%s\"/>", id, id[0] == 'f' ? "Second" : "First", no, no, id[0] == 'f' ? "flac" : "mp3"); xml(fd, true, b); }
    else if (!strcmp(m, "getPlaylists")) xml(fd, true, "<playlists><playlist id=\"al-1\" name=\"Road / trip\" owner=\"ann\" songCount=\"3\"><allowedUser>x</allowedUser></playlist><playlist id=\"2\" name=\"Empty\" owner=\"ann\" songCount=\"0\"/></playlists>");
    else if (!strcmp(m, "getPlaylist") && !strcmp(id, "2")) xml(fd, true, "<playlist id=\"2\" name=\"Empty\"/>");
    else if (!strcmp(m, "getPlaylist")) xml(fd, true, v.short_list ? "<playlist id=\"al-1\" name=\"Road / trip\" owner=\"ann\"><entry id=\"mp3-7\" title=\"First\" track=\"1\" album=\"Album: 7?\" artist=\"AC/DC\" suffix=\"mp3\"/></playlist>" :
        "<playlist id=\"al-1\" name=\"Road / trip\" owner=\"ann\"><entry id=\"flac-70\" title=\"Guest\" track=\"9\" album=\"Sampler\" artist=\"Somebody\" displayAlbumArtist=\"Various\" suffix=\"flac\"/><entry id=\"mp3-7\" title=\"First\" track=\"1\" album=\"Album: 7?\" artist=\"AC/DC\" suffix=\"mp3\"/><entry id=\"gone-1\" title=\"Gone\" album=\"X\" artist=\"Y\" suffix=\"mp3\"/></playlist>");
    else if (!strcmp(m, "getCoverArt")) { v.covers++; if (!strcmp(id, "c10")) say(fd, "404 Not Found", "text/plain", (const uint8_t *)"?", 1, 0, false); else if (!strcmp(id, "c20")) xml(fd, false, "<error code=\"70\"/>"); else say(fd, st, "image/jpeg", s_file[F_JPEG], s_len[F_JPEG], 0, false); }
    else if (!strcmp(m, "download") || !strcmp(m, "stream")) {
        const bool down = m[0] == 'd', raw = !strcmp(f, "raw"), gone = !strncmp(id, "gone", 4);
        if (down) v.downloads++; else if (raw) v.raws++; else { v.mp3s++; CHECK(!strcmp(f, "mp3")); }
        const int k = !strncmp(id, "flac", 4) ? F_FLAC : !strncmp(id, "alac", 4) ? F_ALAC : F_MP3, as = down || raw ? k : F_MP3;
        CHECK(strncmp(id, "ape", 3) || (!down && !raw));
        if (gone) xml(fd, false, "<error code=\"70\" message=\"Song not found\"/>");
        else if (down && v.no_download) say(fd, "404 Not Found", "text/plain", (const uint8_t *)"no", 2, 0, false);
        else if (down && v.forbidden) xml(fd, false, "<error code=\"50\" message=\"User is not authorized\"/>");
        else if (raw && v.no_raw) xml(fd, false, "<error code=\"0\" message=\"what?\"/>");
        else { bool cut = false; if (v.cut > 0) { v.cut--; cut = true; } if (from >= s_len[as]) say(fd, "416 Range Not Satisfiable", "text/plain", (const uint8_t *)"", 0, 0, false); else say(fd, st, "audio/x", s_file[as], s_len[as], (size_t)from, cut); }
    } else say(fd, "404 Not Found", "text/plain", (const uint8_t *)"?", 1, 0, false);
    shutdown(fd, SHUT_WR); while (recv(fd, q, sizeof q, 0) > 0) { }
    close(fd); return NULL;
}
static void *listen_on(void *x) { const int l = (int)(intptr_t)x; for (;;) { const int fd = accept(l, NULL, NULL); pthread_t t; if (fd >= 0 && !pthread_create(&t, NULL, serve, (void *)(intptr_t)fd)) pthread_detach(t); } return NULL; }
static uint8_t *read_all(const char *p, size_t *n) { FILE *f = fopen(p, "rb"); if (!f) return NULL; fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); rewind(f); uint8_t *b = malloc(*n + 1); CHECK(fread(b, 1, *n, f) == *n); fclose(f); return b; }
static bool same(const char *p, int k) { size_t n = 0; uint8_t *b = read_all(p, &n); const bool ok = b && n == s_len[k] && !memcmp(b, s_file[k], n); free(b); return ok; }
static void make_files(void)
{
    const size_t frames = 6000, fl = 417; uint8_t *m = s_file[F_MP3] = calloc(frames, fl); s_len[F_MP3] = frames * fl;     /* 128 kbit/s, 2.5 MB */
    for (size_t i = 0; i < frames; i++) { memcpy(m + i * fl, "\xFF\xFB\x90\x00", 4); m[i * fl + 100] = (uint8_t)i; m[i * fl + 101] = (uint8_t)(i >> 8 & 0x7F); }
    const wav_fmt_t w = { .rate = 44100, .channels = 2, .bits = 16 }; const rec_tags_t g = { .title = "Second", .artist = "AC/DC", .album = "Album: 7?" }; flac_writer_t *f = flac_open(TD_ROOT "/x.flac", &w, &g); CHECK(f);
    int16_t *pcm = malloc(44100 * 3 * 4); for (int i = 0; i < 44100 * 6; i++) pcm[i] = (int16_t)(rand() % 20000 - 10000); CHECK(flac_write(f, (uint8_t *)pcm, 44100 * 3 * 4) == 0); free(pcm);
    CHECK(flac_close(f, &g) == 0); s_file[F_FLAC] = read_all(TD_ROOT "/x.flac", &s_len[F_FLAC]); CHECK(s_file[F_FLAC]);
    s_file[F_ALAC] = calloc(1, s_len[F_ALAC] = 50000); memcpy(s_file[F_ALAC], "\0\0\0\x18" "ftypM4A ", 12);
    s_file[F_JPEG] = calloc(1, s_len[F_JPEG] = 30000); memcpy(s_file[F_JPEG], "\xFF\xD8\xFF\xE0", 4);
}

/* ================ the language ================ */
static sub_answer_t s_ans; static sub_album_t s_al[SUB_ALBUMS]; static sub_song_t s_so[SUB_SONGS];
static void read_in(const char *x, size_t n, size_t step, bool albums, bool songs)
{
    memset(&s_ans, 0, sizeof s_ans); s_ans.error = SUB_E_NONE; s_ans.albums = s_al; s_ans.max_albums = albums ? SUB_ALBUMS : 0; s_ans.songs = s_so; s_ans.max_songs = songs ? SUB_SONGS : 0;
    sub_xml_t r; sub_xml_begin(&r, sub_tag, &s_ans);
    for (size_t i = 0; i < n; i += step) { const size_t k = n - i < step ? n - i : step; char *c = malloc(k); memcpy(c, x + i, k); sub_xml_feed(&r, c, k); free(c); }
}
static void language(void)
{
    char h[33], u[400], d[256], t[128];
    sub_md5("", 0, h); CHECK(!strcmp(h, "d41d8cd98f00b204e9800998ecf8427e")); sub_md5("sesamec19b2d", 12, h); CHECK(!strcmp(h, "26719a1196d2a940705a59634eb18eab"));
    char a[80]; memset(a, 'a', 80); sub_md5(a, 55, h); CHECK(!strcmp(h, "ef1772b6dff9a122358552954ad0df65")); sub_md5(a, 56, h); CHECK(!strcmp(h, "3b0c8ac703f828b04c6c197006d17218")); sub_md5(a, 64, h); CHECK(!strcmp(h, "014842d480b571495a4a0363793f7367"));
    static const char *const ad[][2] = { { "192.168.1.5:4533", "http://192.168.1.5:4533" }, { " macbook.local:4533/ ", "http://macbook.local:4533" }, { "music.example.com", "https://music.example.com" }, { "music.example.com/navi/rest/", "https://music.example.com/navi" },
        { "http://music.example.com", "http://music.example.com" }, { "HTTPS://a.b/x?y=1", "https://a.b/x" }, { "nas", "http://nas" }, { "mac.local", "http://mac.local" }, { "ftp://a.b", NULL }, { "", NULL }, { "http://", NULL }, { "a:b@c.d", NULL }, { "a.b:99999", NULL }, { "https://u:p@h.x", NULL } };
    for (size_t i = 0; i < sizeof ad / sizeof *ad; i++) { const bool ok = sub_address(u, 128, ad[i][0]); if (ok != !!ad[i][1] || (ok && strcmp(u, ad[i][1]))) { fprintf(stderr, "\"%s\" -> %d %s\n", ad[i][0], ok, u); CHECK(0); } }
    const sub_server_t s = { .url = "http://h:1/m", .user = "ann & co", .pass = "sesame" };
    CHECK(sub_request(u, sizeof u, &s, "c19b2d", "getAlbum", "id", "a/b c", NULL) && !strcmp(u, "http://h:1/m/rest/getAlbum.view?v=1.16.1&c=TapeDeck&u=ann%20%26%20co&t=26719a1196d2a940705a59634eb18eab&s=c19b2d&id=a%2Fb%20c"));
    CHECK(!strstr(u, "sesame") && !sub_request(u, 100, &s, "c19b2d", "getAlbum", "id", "a", NULL));
    static const char x[] = "\xEF\xBB\xBF<?xml version='1.0'?><!DOCTYPE x><!-- <album id=\"no\"/> -> -- --><subsonic-response status='ok' type=\"navidrome\"><album id=\"1\" name=\"A &lt;b&gt; &#233;&#x1F600; &bogus;\" artist=\"It's\" year=\"1999\">\n"
        "<song id=\"s\" title=\"T > t\" track=\"4\" discNumber=\"2\" suffix=\"flac\" size=\"5000000000\" duration=\"61\"/><song id=\"d\" title=\"folder\" isDir=\"true\"/><song title=\"no id\"/></album></subsonic-response>";
    for (size_t step = 1; step < 40; step++) {
        read_in(x, sizeof x - 1, step, false, true);
        CHECK(s_ans.ok && !strcmp(s_ans.kind, "navidrome") && !strcmp(s_ans.a.name, "A <b> \xC3\xA9\xF0\x9F\x98\x80") && !strcmp(s_ans.a.artist, "It's") && s_ans.n_songs == 1);
        CHECK(!strcmp(s_so[0].title, "T > t") && s_so[0].track == 4 && s_so[0].disc == 2 && s_so[0].size == 5000000000ull && s_so[0].seconds == 61 && !strcmp(s_so[0].suffix, "flac"));
    }
    read_in("<html><body>ok</body></html>", 28, 5, true, false); CHECK(!s_ans.ok && !s_ans.n_albums);
    read_in("{\"subsonic-response\":{\"status\":\"ok\"}}", 37, 5, true, false); CHECK(!s_ans.ok);
    for (int i = 0; i < 60000; i++) { char b[sizeof x]; size_t n = sizeof x - 1; memcpy(b, x, n); for (int k = rand() % 6; k >= 0; k--) b[(size_t)rand() % n] = (char)rand(); read_in(b, (size_t)rand() % n, 1 + (size_t)rand() % 50, i & 1, i & 2); }

    const uint8_t ogg[64] = "OggS"; uint8_t op[64] = "OggS"; memcpy(op + 28, "OpusHead", 8);
    uint8_t vo[64] = "OggS"; memcpy(vo + 28, "\1vorbis", 7);
    CHECK(sub_file_kind(vo, 64) == SUB_FILE_VORBIS && !strcmp(sub_file_ext(SUB_FILE_VORBIS), "ogg"));
    CHECK(sub_file_kind(ogg, 64) == SUB_FILE_ODD && sub_file_kind(op, 64) == SUB_FILE_OPUS && sub_file_kind((const uint8_t *)"\xEF\xBB\xBF <?xml version", 17) == SUB_FILE_ANSWER && sub_file_kind((const uint8_t *)"{\"subsonic-r", 12) == SUB_FILE_ANSWER);
    CHECK(sub_file_kind((const uint8_t *)"RIFF\x5A\x15\x83\0WAVEfmt \x1E\0\0\0\x55\0\2\0", 24) == SUB_FILE_MP3 && sub_file_kind((const uint8_t *)"RIFF\x5A\x15\x83\0WAVEfmt \x10\0\0\0\1\0\2\0", 24) == SUB_FILE_WAV);
    CHECK(sub_file_kind((const uint8_t *)"\xFF\xF1\x50\x80 adts...", 12) == SUB_FILE_ODD && sub_playable("FLAC") && sub_playable("wma") && !sub_playable("ape"));
    sub_album_t al = { .name = "../..", .artist = "a/../b" }; sub_song_t so = { .title = "..\\x:y", .track = 3 };
    CHECK(sub_place("/L", &al, &so, d, sizeof d, t, sizeof t)); CHECK(!strstr(d + 2, "/..") && !strchr(t, '\\') && !strcmp(t, "03 _x_y"));
    memset(al.name, 'n', 95); memset(al.artist, 'r', 63); memset(so.title, 't', 95); so.disc = so.track = 65535; CHECK(sub_place("/sdcard/TapeDeck/Library", &al, &so, d, 200, t, 96) && strlen(d) + strlen(t) < 250);
}

/* ================ finding them ================ */
static size_t nm(uint8_t *p, const char *first, const char *rest) { size_t n = 0; if (first) { p[n++] = (uint8_t)strlen(first); memcpy(p + n, first, strlen(first)); n += strlen(first); } while (*rest) { const size_t k = strcspn(rest, "."); p[n++] = (uint8_t)k; memcpy(p + n, rest, k); n += k; rest += k + (rest[k] == '.'); } p[n++] = 0; return n; }
static size_t rr(uint8_t *p, const char *first, const char *rest, uint16_t type, const uint8_t *d, size_t len)
{ size_t n = nm(p, first, rest); const uint8_t h[10] = { (uint8_t)(type >> 8), (uint8_t)type, 0x80, 1, 0, 0, 0, 120, (uint8_t)(len >> 8), (uint8_t)len }; memcpy(p + n, h, 10); memcpy(p + n + 10, d, len); return n + 10 + len; }
static void finding(void)
{
    uint8_t p[1500] = { 0, 0, 0x84, 0, 0, 0, 0, 1, 0, 0, 0, 3 }, d[300]; size_t n = 12, k;
    const char *const svc = SV_SERVICE, *const who = "David's Mac v2.0";
    const uint8_t ip[4] = { 192, 168, 1, 7 };
    n += rr(p + n, NULL, "MacBook.local", MD_A, ip, 4);                              /* in the wrong order, as it may be */
    memcpy(d, "\0\0\0\0\x11\xB5", 6); k = 6 + nm(d + 6, NULL, "macbook.local"); n += rr(p + n, who, svc, MD_SRV, d, k);
    n += rr(p + n, who, svc, MD_TXT, (const uint8_t *)"\x03" "a=b" "\x0Bpath=music/", 16);
    k = nm(d, who, svc); n += rr(p + n, NULL, svc, MD_PTR, d, k);
    md_found_t f = { .service = svc };
    CHECK(md_answer(&f, p, n) && f.n == 1 && !strcmp(f.s[0].name, who) && f.s[0].port == 4533 && !strcmp(f.s[0].host, "macbook.local") && !memcmp(f.s[0].ip, ip, 4) && !strcmp(f.s[0].path, "/music"));
    CHECK(!md_answer(&f, p, n) && f.n == 1);                                           /* nothing new */
    uint8_t got[4]; CHECK(md_address(p, n, "MACBOOK.local", got) && !memcmp(got, ip, 4) && !md_address(p, n, "other.local", got));
    for (int i = 0; i < 300000; i++) { uint8_t *b = malloc(n); memcpy(b, p, n); for (int c = rand() % 8; c >= 0; c--) b[(size_t)rand() % n] = (uint8_t)rand(); const size_t m = (size_t)rand() % (n + 1); uint8_t *e = malloc(m ? m : 1); memcpy(e, b, m); md_found_t g = { .service = svc }; md_answer(&g, e, m); md_address(e, m, "x", got); CHECK(g.n <= MD_FOUND); free(b); free(e); }
    const uint8_t loop[] = { 0, 0, 0x84, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0xC0, 12, 0, 12, 0, 1, 0, 0, 0, 0, 0, 2, 0xC0, 12 }; CHECK(!md_answer(&f, loop, sizeof loop));
    k = md_question(d, sizeof d, svc, who, MD_SRV); CHECK(k == 12 + nm(p, who, svc) + 4 && !memcmp(d + 12, p, k - 16) && !md_question(d, 20, svc, NULL, MD_PTR));
    CHECK(md_is_local("a.LOCAL") && !md_is_local(".local") && !md_is_local("local") && !md_is_local("a.local.com"));
}

/* ================ the client ================ */
#define UNTIL(c) do { for (int i_ = 0; !(c); i_++) { if (i_ > 30000) { fprintf(stderr, "never: %s (line %d)\n", #c, __LINE__); _exit(1); } usleep(500); } } while (0)
static void settle(sv_ask_t w) { UNTIL(sv_state(w) != SV_BUSY); }
#define copied(o) UNTIL(s_over > (o))
static get_info_t info(void) { get_info_t g; sv_get_info(&g); return g; }
static const char *in(int no, const char *f) { static char p[4][300]; static int i; char *o = p[i++ & 3]; snprintf(o, 300, TD_LIB_DIR "/AC_DC/Album_ %d_/%s", no, f); return o; }
static sub_album_t album(int i) { sub_album_t a = { 0 }; snprintf(a.id, sizeof a.id, "al-%d", i); return a; }
static void reset(void) { v.no_download = v.no_raw = v.no_range = v.no_length = v.forbidden = v.slow = v.short_list = v.few = v.no_exts = v.no_search = v.dl_gone = v.dl_renamed = false; v.cut = v.downloads = v.raws = v.mp3s = v.ranges = v.covers = v.asked = v.wrong = 0; }
static void login(void) { sub_server_t s = { .user = USER, .pass = PASS }; snprintf(s.url, sizeof s.url, "http://127.0.0.1:%d/music", s_port); sv_login("Pretend", &s); settle(SV_LOGIN); CHECK(sv_state(SV_LOGIN) == SV_FINE && sv_connected()); sv_disconnect(); CHECK(!sv_connected() && !library_served_count()); }
static get_info_t get_all(int no) { const int o = s_over; const sub_album_t a = album(no); CHECK(sv_get(&a, NULL)); for (int i = 0; s_over <= o; i++) { if (i > 30000) { const get_info_t g = info(); fprintf(stderr, "never: album %d: busy %d hold %d got %u had %u failed %u trouble %d, %s\n", no, g.busy, g.hold, g.got, g.had, g.failed, g.trouble, g.title); _exit(1); } usleep(500); } return info(); }
static atomic_bool s_look = true;
static void *look(void *x) { (void)x; sub_album_t a; sub_song_t s; bool h; char n[64]; while (s_look) { sv_album(rand() % 1300, &a); sv_song(rand() % 6, &s, &h); info(); sv_get_state(&(sub_album_t){ .id = "al-1" }, NULL); sv_server(n, sizeof n, NULL); sv_album_count(); sv_tape(rand() % 3, n, sizeof n); uint32_t *ids; sv_tape_songs(rand() % 3, &ids); free(ids); usleep(100); } return NULL; }

static bool yes(void *a) { (void)a; return true; }
static void connected(void)
{
    char p[300], u[400]; uint32_t *ids; lib_track_t t; sub_album_t a;
    const uint32_t mine = library_count();
    reset(); v.songs = 1234; UNTIL(!net_wanted().need);
    int off = s_off, lib = s_library;
    sv_connect(); CHECK(sv_connected());
    while (sv_state(SV_LIBRARY) == SV_BUSY) { sv_ask_albums(SV_NEWEST, NULL); settle(SV_ALBUMS); CHECK(sv_state(SV_ALBUMS) == SV_FINE && sv_album_count() == 200); }      /* the screen needn't wait for all of it */
    CHECK(sv_state(SV_LIBRARY) == SV_FINE && s_library >= lib + 2 && sv_can_start_at());
    /* its songs; and those of a playlist that the search didn't have */
    CHECK(library_served_count() == 1234 + 3 && library_count() == mine + 1237 && sv_tape_count() == 1 && sv_tape(0, p, sizeof p) && !strcmp(p, "Road / trip") && !sv_tape(1, p, sizeof p));
    CHECK(sv_tape_songs(0, &ids) == 3 && !strcmp(library_title(ids[0], LIB_ROOM), "Guest") && !strcmp(library_title(ids[2], LIB_ROOM), "Gone")); free(ids);
    const uint32_t id = library_find(LIB_SERVED "al-3/x33"); CHECK(library_served(id) && library_get(id, &t) && t.format == MF_FLAC && t.duration_ms == 100000 && t.size == 4000000 && t.track_no == 4 && !strcmp(t.genre, "Pop") && !strcmp(t.artist, "Ar 0"));
    CHECK(!strcmp(library_text(id, LIB_COVER), "c30"));                                /* one for the album */
    /* the Wi-Fi stays until it is let go */
    usleep(50000); CHECK(net_wanted().need);
    /* covers: later, then there, and asked for once; those that aren't there as well */
    static const char *const c[] = { "c30", "c10", "c20" };
    for (int k = 0; k < 3; k++) { const int n = s_cover; CHECK(!sv_cover(c[k], p, sizeof p)); UNTIL(s_cover > n); CHECK(sv_cover(c[k], p, sizeof p) == (k ? -1 : 1) && (k || same(p, F_JPEG))); }
    CHECK(v.covers == 3 && sv_cover("", p, sizeof p) == -1);
    for (int i = 100; i < 200; i++) { snprintf(u, sizeof u, "c%d", i); sv_cover(u, p, sizeof p); } settle(SV_COVER); UNTIL(sv_cover("c199", p, sizeof p) == 1);
    CHECK(v.covers < 60);                                                              /* who has scrolled on doesn't get them all */
    /* what the tuner asks for */
    CHECK(sv_song_url(u, sizeof u, "x33", false, 61, yes, NULL) == FETCH_OK && strstr(u, "/music/rest/stream.view?") && strstr(u, "&id=x33&format=mp3&maxBitRate=320&timeOffset=61") && sv_song_url(u, sizeof u, "x34", true, 0, yes, NULL) == FETCH_OK && strstr(u, "&id=x34&format=raw") && !strstr(u, "timeOffset"));
    /* disconnected: all gone, and the Wi-Fi may go */
    sv_disconnect(); CHECK(s_off == off + 1 && !sv_connected() && !library_served_count() && library_count() == mine && !sv_tape_count() && !library_has(id) && sv_song_url(u, sizeof u, "x33", true, 0, yes, NULL) == FETCH_NO_ANSWER); UNTIL(!net_wanted().need);
    CHECK(sv_cover("c30", p, sizeof p) == 1 && sv_cover("c31", p, sizeof p) == -1);
    sv_disconnect(); CHECK(s_off == off + 1);
    /* again: the same songs under the same ids; fewer now */
    v.songs = 100; sv_connect(); settle(SV_LIBRARY); CHECK(library_served_count() == 103 && library_find(LIB_SERVED "al-3/x33") == id);
    v.songs = 50; sv_connect(); settle(SV_LIBRARY); CHECK(library_served_count() == 53 && sv_tape_count() == 1);
    /* no Wi-Fi for a while, then there is */
    sv_disconnect(); s_wifi = false; sv_connect(); settle(SV_LIBRARY); CHECK(sv_state(SV_LIBRARY) == SV_NO_WIFI && sv_connected() && !library_served_count()); s_wifi = true; s_news++; UNTIL(sv_state(SV_LIBRARY) == SV_FINE); CHECK(library_served_count() == 53);
    /* one that only finds what it is asked for: album by album */
    sv_disconnect(); reset(); v.songs = 0; v.few = v.no_exts = true; sv_connect(); settle(SV_LIBRARY); CHECK(sv_state(SV_LIBRARY) == SV_FINE && !sv_can_start_at() && library_served_count() == 7 * 5 + 3 && library_find(LIB_SERVED "al-6/mp3-6") != LIB_NONE);
    /* on and off as fast as it goes */
    v.songs = 700; v.few = false;
    for (int i = 0; i < 300; i++) { switch (rand() % 6) { case 0: case 1: sv_connect(); break; case 2: sv_disconnect(); CHECK(!sv_tape_count()); break; case 3: a = album(3); sv_open(&a); break; case 4: sv_ask_albums(SV_SEARCH, "hit"); break; default: snprintf(u, sizeof u, "c%d", 300 + i); sv_cover(u, p, sizeof p); } usleep((useconds_t)(rand() % 4000)); }
    sv_connect(); settle(SV_LIBRARY); CHECK(library_served_count() == 703 && sv_tape_count() == 1);
    login(); UNTIL(!net_wanted().need); usleep(50000); CHECK(!library_served_count() && library_count() == mine);
    sv_connect(); UNTIL(library_served_count()); sv_forget(); UNTIL(!net_wanted().need); usleep(50000); CHECK(!library_served_count() && !sv_connected()); sv_connect(); CHECK(!sv_connected());
    v.songs = 0; login();
}

/* ---- a tape with songs of the server: they stay on it, and can be copied ---- */
static uint32_t lines(const char *name, char *all, size_t cap) { char p[300]; snprintf(p, sizeof p, TD_TAPE_DIR "/%s.m3u8", name); size_t n = 0; uint8_t *b = read_all(p, &n); CHECK(b); b[n] = 0; snprintf(all, cap, "%s", (char *)b); free(b); uint32_t k = 0; for (const char *c = all; (c = strchr(c, '\n')); c++) k++; return k; }
static void tapes(void)
{
    char all[3000], **p; uint32_t *ids, mix[5]; playlist_t made, made2;
    reset(); v.songs = 0; v.few = true; sv_connect(); settle(SV_LIBRARY); CHECK(sv_state(SV_LIBRARY) == SV_FINE);
    mix[0] = library_find(LIB_SERVED "al-3/mp3-3"); mix[1] = library_find(in(8, "01 First.mp3")); mix[2] = library_find(LIB_SERVED "al-3/flac-3"); mix[3] = library_find(LIB_SERVED "al-4/gone-4"); mix[4] = mix[0];
    for (int i = 0; i < 5; i++) CHECK(mix[i] != LIB_NONE);
    CHECK(playlist_save_mix(TD_TAPE_DIR, mix, 5, &made) == 0 && playlist_load(TD_TAPE_DIR, made.name, &ids) == 5 && !memcmp(ids, mix, sizeof mix)); free(ids);
    const uint32_t before = lines(made.name, all, sizeof all);
    /* not connected: the tape has its card's song, the others stay in the file. A mix can be saved all the same */
    sv_disconnect(); CHECK(playlist_load(TD_TAPE_DIR, made.name, &ids) == 1 && ids[0] == mix[1]); free(ids);
    CHECK(playlist_served(TD_TAPE_DIR, made.name, &p) == 3 && !strcmp(p[0], LIB_SERVED "al-3/flac-3")); playlist_paths_free(p, 3);
    CHECK(playlist_save_mix(TD_TAPE_DIR, mix, 5, &made2) == 0 && lines(made2.name, all, sizeof all) == before && strstr(all, "AC/DC - First\n" LIB_SERVED "al-3/mp3-3#"));
    uint32_t q[5]; memcpy(q, mix, sizeof q); CHECK(library_arrange(q, 5, false, 1, LIB_NONE) == 1 && q[0] == mix[1]);      /* and a queue goes over them */
    /* connected again: all there */
    sv_connect(); settle(SV_LIBRARY); CHECK(playlist_load(TD_TAPE_DIR, made2.name, &ids) == 5 && !memcmp(ids, mix, sizeof mix)); free(ids);
    /* copied: both tapes have the files now, in the same order; what can't be had stays the server's */
    sub_album_t a = { .list = true }; snprintf(a.name, sizeof a.name, "%s", made.name);
    int o = s_over; CHECK(sv_get(&a, NULL)); copied(o); get_info_t g = info(); CHECK(g.got == 2 && g.failed == 1 && sv_get_state(&a, NULL) == GET_FAILED);
    CHECK(same(in(3, "01 First.mp3"), F_MP3) && same(in(3, "01 Second.flac"), F_FLAC));
    /* one that was played and is to be kept: only its id is known here. A second time nothing is fetched */
    const uint32_t kept = library_find(LIB_SERVED "al-5/mp3-5"); CHECK(kept != LIB_NONE && !rf_exists(in(5, "01 First.mp3")));
    for (int i = 0; i < 2; i++) { o = s_over; const int d0 = v.downloads; CHECK(sv_keep(kept)); copied(o); g = info(); CHECK(!g.failed && g.got == !i && g.had == i && same(in(5, "01 First.mp3"), F_MP3) && v.downloads == d0 + !i); }
    CHECK(!sv_keep(library_find(in(5, "01 First.mp3"))) && !sv_keep(LIB_NONE));
    sv_disconnect();
    for (int i = 0; i < 2; i++) { CHECK(playlist_load(TD_TAPE_DIR, i ? made2.name : made.name, &ids) == 4 && ids[0] == library_find(in(3, "01 First.mp3")) && ids[1] == mix[1] && ids[2] == library_find(in(3, "01 Second.flac")) && ids[3] == ids[0]); free(ids);
        CHECK(lines(i ? made2.name : made.name, all, sizeof all) == before && strstr(all, LIB_SERVED "al-4/gone-4#") && strstr(all, "\n../Library/AC_DC/Album_ 3_/01 First.mp3\n")); }
    /* again: nothing but that one to do */
    reset(); sv_connect(); settle(SV_LIBRARY); o = s_over; CHECK(sv_get(&a, NULL)); copied(o); g = info(); CHECK(!g.got && !g.had && g.failed == 1); 
    CHECK(playlist_delete(TD_TAPE_DIR, made.name) == 0 && playlist_delete(TD_TAPE_DIR, made2.name) == 0); sv_disconnect();
}

/* ================ DLNA ================ */
static dl_answer_t s_dl; static uint64_t s_same[SUB_SONGS];
static void dl_read(const char *x, size_t n, size_t step, int max)
{
    s_dl.songs = s_so; s_dl.max_songs = max; s_dl.same = s_same; s_dl.boxes = s_al; s_dl.max_boxes = max; dl_answer_begin(&s_dl);
    for (size_t i = 0; i < n; i += step) { const size_t k = n - i < step ? n - i : step; char *c = malloc(k); memcpy(c, x + i, k); sub_xml_feed(&s_dl.out, c, k); free(c); }
}
static void dl_language(void)
{
    char u[300], act[96], q[1800], id[SUB_ID], back[SUB_ID]; const uint8_t ip[4] = { 192, 168, 1, 9 };
    CHECK(dl_search(q, sizeof q, DL_SERVER) && strstr(q, "\r\nMAN: \"ssdp:discover\"\r\n") && !dl_search(q, 60, DL_SERVER));
    #define REPLY "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1810\r\nST: x\r\nLocation:http://192.168.1.9:8200/rootDesc.xml\r\nEXT:\r\n\r\n"
    CHECK(dl_reply(REPLY, sizeof REPLY - 1, ip, u, sizeof u) && !strcmp(u, "http://192.168.1.9:8200/rootDesc.xml") && !dl_reply(REPLY, sizeof REPLY - 1, (const uint8_t[4]){ 192, 168, 1, 8 }, u, sizeof u) && !dl_reply(REPLY, sizeof REPLY - 1, ip, u, 20) && !dl_reply("NOTIFY * HTTP/1.1\r\n", 19, ip, u, sizeof u));
    static dl_about_t ab; for (size_t step = 1; step < 30; step++) { dl_about_begin(&ab); for (size_t i = 0; i < sizeof DESC - 1; i += step) sub_xml_feed(&ab.xml, &DESC[i], sizeof DESC - 1 - i < step ? sizeof DESC - 1 - i : step); CHECK(!strcmp(ab.name, "NAS: &Music") && !strcmp(ab.udn, UDN) && !strcmp(ab.control, "/ctl/ContentDir") && !strcmp(ab.type, "urn:schemas-upnp-org:service:ContentDirectory:1")); }
    static const char *const j[][3] = { { "http://a:1/x/d.xml", "/c", "http://a:1/c" }, { "http://a:1/x/d.xml", "c?d", "http://a:1/x/c?d" }, { "http://a:1", "c", "http://a:1/c" }, { "http://a:1/", "http://a:2/c", "http://a:2/c" }, { "http://a:1/", "http://b:1/c", NULL }, { "http://a:1/", "//b/c", NULL }, { "http://a:1/", "", NULL }, { "http://a:1/", "/a b", NULL }, { "http://a:1/", "/x?u=http://b", "http://a:1/x?u=http://b" } };
    for (size_t i = 0; i < sizeof j / sizeof *j; i++) { const bool ok = dl_join(u, sizeof u, j[i][0], j[i][1]); if (ok != !!j[i][2] || (ok && strcmp(u, j[i][2]))) { fprintf(stderr, "%s + %s: %d %s\n", j[i][0], j[i][1], ok, u); CHECK(0); } }
    CHECK(dl_id_in(id, "a/b%c$1") && !strchr(id, '/') && (dl_id_out(back, id), !strcmp(back, "a/b%c$1"))); memset(q, '/', 40); q[40] = 0; CHECK(!dl_id_in(id, q) && !dl_id_in(id, ""));
    CHECK(dl_question(q, sizeof q, act, "urn:x:1", DL_ITSELF, "a%2F<b", 5, 6) && !strcmp(act, "urn:x:1#Browse") && strstr(q, "<ObjectID>a/&lt;b</ObjectID><BrowseFlag>BrowseMetadata</BrowseFlag>") && strstr(q, "<StartingIndex>5</StartingIndex><RequestedCount>6<") && !dl_question(q, 300, act, "urn:x:1", DL_ITSELF, "a", 0, 0));
    CHECK(dl_question(q, sizeof q, act, "urn:x:1", DL_SEARCH, DL_SONGS, 0, 9) && strstr(q, "<SearchCriteria>upnp:class derivedfrom &quot;object.item.audioItem&quot;</SearchCriteria>"));
    static char d[9000], x[30000]; int k = snprintf(d, sizeof d, "<DIDL-Lite><container id=\"7\" childCount=\"2\"><dc:title>L</dc:title><dc:creator>Me</dc:creator><upnp:class>object.container.playlistContainer</upnp:class></container>"); strcpy(u, "127.0.0.1"); s_dl_port = 80;
    for (int i = 0; i < 5; i++) k += dl_item(d + k, sizeof d - (size_t)k, i, "9$/1");
    snprintf(d + k, sizeof d - (size_t)k, "<item id=\"r\"><dc:title>Station</dc:title><upnp:class>object.item.audioItem.audioBroadcast</upnp:class><res protocolInfo=\"http-get:*:audio/mpeg:*\">http://s/</res></item></DIDL-Lite>");
    for (int c = 0; c < 2; c++) {                                                       /* as text, or in CDATA */
        int m = snprintf(x, sizeof x, "<s:Envelope><s:Body><u:BrowseResponse><Result>%s", c ? "<![CDATA[" : ""); m += c ? snprintf(x + m, sizeof x - (size_t)m, "%s]]>", d) : put_text(x + m, sizeof x - 200 - (size_t)m, d); m += snprintf(x + m, sizeof x - (size_t)m, "</Result><TotalMatches>7</TotalMatches></u:BrowseResponse></s:Body></s:Envelope>");
        for (size_t step = 1; step < 500; step = step * 2 + 1) {
            dl_read(x, (size_t)m, step, 100);
            CHECK(s_dl.ok && s_dl.seen == 7 && s_dl.total == 7 && s_dl.n_boxes == 1 && s_al[0].list && !strcmp(s_al[0].artist, "Me") && s_al[0].songs == 2 && s_dl.n_songs == 5);
            CHECK(!strcmp(s_so[1].title, "Song <1> & more") && !strcmp(s_so[1].id, "9$%2F1") && !strcmp(s_so[1].artist, "Band 0") && !strcmp(s_so[1].album_artist, "Band 0") && !strcmp(s_so[1].album, "Disc 0") && s_so[1].track == 2 && s_so[1].seconds == 86 && s_so[1].size == s_len[F_FLAC] && !strcmp(s_so[1].suffix, "flac") && !strcmp(s_so[1].cover, s_so[1].id));
            CHECK(!strcmp(s_so[4].suffix, "m4a") && !strcmp(s_so[2].suffix, "?") && s_same[0] != s_same[1] && !strcmp(s_so[0].album_id, s_so[4].album_id));
        }
        dl_read(x, (size_t)m, 50, 2); CHECK(s_dl.n_songs == 2 && s_dl.seen == 7);
        for (int i = 0; i < 4000; i++) { char *b = malloc((size_t)m); memcpy(b, x, (size_t)m); for (int h = rand() % 8; h >= 0; h--) b[rand() % m] = (char)rand(); dl_read(b, (size_t)(rand() % m), 1 + (size_t)rand() % 900, rand() % 6); free(b); }
    }
}

static void dlna(void)
{
    char p[300], u[400]; uint32_t *ids; sub_album_t a; sub_song_t so; bool here; lib_track_t t; sv_found_t un; (void)un;
    sub_server_t s = { .udn = UDN }; snprintf(s.url, sizeof s.url, "http://127.0.0.1:%d/rootDesc.xml", s_port); s_dl_port = s_port;
    const uint32_t mine = library_count();
    reset(); v.dl_songs = 250; sv_disconnect();
    sv_login("NAS", &s); settle(SV_LOGIN); CHECK(sv_state(SV_LOGIN) == SV_FINE && sv_connected() && sv_server(p, sizeof p, &s) && !strcmp(s.udn, UDN) && !strcmp(p, "NAS"));
    for (int way = 0; way < 2; way++) {                                                  /* it can search; it can't */
        settle(SV_LIBRARY); if (sv_state(SV_LIBRARY) != SV_FINE || library_served_count() != 250) { fprintf(stderr, "way %d: %d, %u songs\n", way, sv_state(SV_LIBRARY), (unsigned)library_served_count()); CHECK(0); }
        CHECK(library_count() == mine + 250 && !v.bad_posts && !sv_can_start_at() && sv_tape_count() == 1 && sv_tape(0, p, sizeof p) && !strcmp(p, "Party & so") && sv_tape_songs(0, &ids) == 3 && !strcmp(library_title(ids[0], LIB_ROOM), "Song <21> & more") && !strcmp(library_title(ids[1], LIB_ROOM), "Song <3> & more")); free(ids);
        CHECK(v.posts < 40);
        if (!way) { v.no_search = true; v.posts = 0; sv_connect(); }
    }
    reset(); sv_disconnect(); CHECK(!library_served_count()); sv_connect(); settle(SV_LIBRARY); CHECK(library_served_count() == 250);
    /* its albums, sorted and searched here */
    sv_ask_albums(SV_BY_ARTIST, NULL); settle(SV_ALBUMS); CHECK(sv_album_count() == 25 && sv_album(0, &a) && !strcmp(a.name, "Disc 0") && a.songs == 10 && sv_has(SV_BY_NAME) && !sv_has(SV_NEWEST));
    sv_ask_albums(SV_BY_NAME, NULL); settle(SV_ALBUMS); CHECK(sv_album_count() == 25 && sv_album(2, &a) && !strcmp(a.name, "Disc 10"));
    sv_ask_albums(SV_SEARCH, "song <21>"); settle(SV_ALBUMS); CHECK(sv_album_count() == 1 && sv_album(0, &a) && !strcmp(a.name, "Disc 2") && !strcmp(a.song, "Song <21> & more"));
    sv_ask_albums(SV_PLAYLISTS, NULL); settle(SV_ALBUMS); CHECK(sv_album_count() == 1 && sv_album(0, &a) && a.list && a.songs == 3); sv_open(&a); settle(SV_SONGS); CHECK(sv_state(SV_SONGS) == SV_FINE && sv_song_count() == 3);
    /* streaming: an MP3, what it makes one of, and what it doesn't */
    const uint32_t *w; (void)w; uint32_t n = library_served_ids(&ids), seen = 0; CHECK(n == 250);
    for (uint32_t i = 0; i < n; i++) { int k; CHECK(library_get(ids[i], &t) && sscanf(t.title, "Song <%d>", &k) == 1); if (k >= 5) continue; seen++; const char *id = strrchr(t.path, '/') + 1; const fetch_t f = sv_song_url(u, sizeof u, id, t.format == MF_MP3, 0, yes, NULL);
        CHECK(t.duration_ms == (k == 2 ? 26000 : 86000)); if (k == 0) { CHECK(f == FETCH_OK && strstr(u, "/MediaItems/0.x") && t.format == MF_MP3); } else if (k == 2) CHECK(f == FETCH_OK && strstr(u, "/2.as.mp3?a=1&b=2")); else if (k == 3) CHECK(f == FETCH_OK && strstr(u, "/3.x")); else CHECK(f == FETCH_CANT_PLAY); }
    CHECK(seen == 5); free(ids); CHECK(sv_song_url(u, sizeof u, "64$0$999", true, 0, yes, NULL) == FETCH_REFUSED);
    /* covers: there, none, and one it says is on another computer */
    static const char *const c[] = { "64$0$10", "64$0$16", "64$0$15" }; for (int k = 0; k < 3; k++) { const int o = s_cover; CHECK(!sv_cover(c[k], p, sizeof p)); UNTIL(s_cover > o); CHECK(sv_cover(c[k], p, sizeof p) == (k ? -1 : 1) && (k || same(p, F_JPEG))); }
    /* an album: files as they are, what it converts, and two that can't be played */
    sv_ask_albums(SV_SEARCH, "disc 7"); settle(SV_ALBUMS); CHECK(sv_album_count() == 1 && sv_album(0, &a)); v.cut = 2; int o = s_over; CHECK(sv_get(&a, NULL)); copied(o); get_info_t g = info();
    if (g.got != 8 || g.failed != 2) { fprintf(stderr, "got %u failed %u\n", g.got, g.failed); CHECK(0); }
    CHECK(v.ranges >= 2 && same(TD_LIB_DIR "/Band 1/Disc 7/01 Song _70_ & more.mp3", F_MP3) && same(TD_LIB_DIR "/Band 1/Disc 7/02 Song _71_ & more.flac", F_FLAC) && v.mp3s == 1 && same(TD_LIB_DIR "/Band 1/Disc 7/03 Song _72_ & more.mp3", F_MP3) && rf_exists(TD_LIB_DIR "/Band 1/Disc 7/08 Song _77_ & more.mp3") && same(TD_LIB_DIR "/Band 1/Disc 7/cover.jpg", F_JPEG));
    sv_open(&a); settle(SV_SONGS); CHECK(sv_song_count() == 10 && sv_song(1, &so, &here) && here && sv_song(7, &so, &here) && here && sv_song(3, &so, &here) && !here);
    /* its playlist: from the server, then as a tape of its own */
    CHECK(sv_tape_get(0, &a) && a.list && a.id[0]); o = s_over; CHECK(sv_get(&a, NULL)); copied(o); g = info(); CHECK(g.got == 2 && g.failed == 1);
    playlist_t *l; const uint32_t nl = playlist_list(TD_TAPE_DIR, &l); int at = -1; for (uint32_t i = 0; i < nl; i++) if (!strcmp(l[i].name, "Party & so")) at = (int)i; CHECK(at >= 0); free(l);
    CHECK(playlist_load(TD_TAPE_DIR, "Party & so", &ids) == 3 && !library_served(ids[0]) && library_served(ids[1]) && !library_served(ids[2])); free(ids);
    sv_disconnect(); CHECK(playlist_load(TD_TAPE_DIR, "Party & so", &ids) == 2); free(ids);
    /* gone meanwhile; and the server itself */
    sv_connect(); settle(SV_LIBRARY); v.dl_gone = true; a = (sub_album_t){ .list = true, .name = "Party & so" }; o = s_over; CHECK(sv_get(&a, NULL)); copied(o); CHECK(info().failed == 1 && !info().got); v.dl_gone = false;
    CHECK(playlist_load(TD_TAPE_DIR, "Party & so", &ids) == 3); free(ids);
    /* what it no longer has, taken off the tapes: only what came from it; what has another id now is found by its name */
    CHECK(playlist_delete(TD_TAPE_DIR, "Party & so") == 0); playlist_t m1, m2; char all[3000]; int moved;
    sv_login("NAS", &s); settle(SV_LOGIN); settle(SV_LIBRARY); const uint32_t mix[] = { library_find(LIB_SERVED "00000000/x"), library_find_song("Band 0", "Song <10> & more"), library_find_song("Band 4", "Song <240> & more"), library_find_song("Band 4", "Song <241> & more"), library_find(in(8, "01 First.mp3")) };
    CHECK(mix[1] != LIB_NONE && mix[2] != LIB_NONE && mix[3] != LIB_NONE && playlist_save_mix(TD_TAPE_DIR, mix + 1, 4, &m1) == 0 && playlist_save_mix(TD_TAPE_DIR, mix + 2, 1, &m2) == 0);
    { char f[300]; snprintf(f, sizeof f, TD_TAPE_DIR "/%s.m3u8", m1.name); FILE *o2 = fopen(f, "ab"); CHECK(o2 && fprintf(o2, "#EXTINF:5,Another - Server's\n" LIB_SERVED "a/b#00000001\n" LIB_SERVED "a/untold\n") > 0 && fclose(o2) == 0); }
    const uint32_t had = lines(m1.name, all, sizeof all);
    CHECK(sv_tidy_count(&moved) == 0 && !sv_tidy()); sv_tidy_look(); settle(SV_TIDY); CHECK(sv_state(SV_TIDY) == SV_FINE && sv_tidy_count(&moved) == 0 && !moved && !sv_tidy());
    v.dl_songs = 240; v.dl_renamed = true; sv_tidy_look(); CHECK(sv_state(SV_TIDY) == SV_BUSY); settle(SV_TIDY); int on; CHECK(sv_tidy_count(&moved) == 2 && moved == 1 && sv_tidy_gone(0, p, sizeof p, &on) && !strcmp(p, "Band 4 - Song <240> & more") && on == 2 && sv_tidy_gone(1, p, sizeof p, &on) && on == 1 && !sv_tidy_gone(2, p, sizeof p, &on));
    CHECK(lines(m1.name, all, sizeof all) == had);                                       /* looking changes nothing */
    sv_connect(); settle(SV_LIBRARY); CHECK(!sv_tidy() && !sv_tidy_count(NULL)); sv_tidy_look(); settle(SV_TIDY);
    CHECK(sv_tidy()); settle(SV_TIDY); CHECK(sv_state(SV_TIDY) == SV_FINE && !sv_tidy_count(&moved) && !moved && lines(m1.name, all, sizeof all) == had - 4 && strstr(all, "/65$1$10#") && !strstr(all, "240") && strstr(all, "Another - Server's\n" LIB_SERVED "a/b#00000001\n" LIB_SERVED "a/untold\n") && lines(m2.name, all, sizeof all) == 1);
    CHECK(playlist_load(TD_TAPE_DIR, m1.name, &ids) == 2 && ids[1] == mix[4]); free(ids);
    /* it doesn't answer: then nothing is gone */
    v.dl_songs = 5; sv_connect(); settle(SV_LIBRARY); s_wifi = false; s_news++; sv_tidy_look(); settle(SV_TIDY); CHECK(sv_state(SV_TIDY) == SV_NO_WIFI && !sv_tidy_count(NULL) && !sv_tidy()); s_wifi = true; s_news++; UNTIL(sv_state(SV_LIBRARY) == SV_FINE);
    CHECK(playlist_delete(TD_TAPE_DIR, m1.name) == 0 && playlist_delete(TD_TAPE_DIR, m2.name) == 0); v.dl_renamed = false; a = (sub_album_t){ .list = true, .name = "None" };
    /* on and off as fast as it goes */
    v.dl_songs = 900;
    for (int i = 0; i < 200; i++) { switch (rand() % 8) { case 0: case 1: sv_connect(); break; case 2: sv_disconnect(); break; case 6: sv_tidy_look(); break; case 7: sv_tidy(); sv_tidy_gone(0, p, sizeof p, &on); break; case 3: sv_open(&a); break; case 4: sv_ask_albums(SV_SEARCH, "song"); break; default: snprintf(u, sizeof u, "64$0$%d", 300 + i); sv_cover(u, p, sizeof p); } usleep((useconds_t)(rand() % 4000)); }
    sv_connect(); settle(SV_LIBRARY); if (library_served_count() != 900 || v.bad_posts || sv_tape_count() != 1) fprintf(stderr, "%u songs, %d tapes, %d bad questions, state %d\n", (unsigned)library_served_count(), sv_tape_count(), v.bad_posts, sv_state(SV_LIBRARY));
    CHECK(library_served_count() == 900 && sv_tape_count() == 1 && !v.bad_posts);
    sv_forget(); CHECK(!library_served_count()); login();
}

static void client(void)
{
    sub_server_t s = { .user = USER, .pass = "wrong" }; sub_album_t a; sub_song_t so; bool here; char name[64];
    pthread_t lt; pthread_create(&lt, NULL, look, NULL);
    CHECK(!sv_server(NULL, 0, NULL));
    /* not there; not a music server; the wrong password; then the right one */
    snprintf(s.url, sizeof s.url, "http://127.0.0.1:1"); sv_login("x", &s); settle(SV_LOGIN); CHECK(sv_state(SV_LOGIN) == SV_NO_ANSWER);
    snprintf(s.url, sizeof s.url, "http://127.0.0.1:%d/other", s_port); sv_login("x", &s); settle(SV_LOGIN); CHECK(sv_state(SV_LOGIN) == SV_NO_SERVER);
    snprintf(s.url, sizeof s.url, "http://127.0.0.1:%d/music", s_port); sv_login("x", &s); settle(SV_LOGIN); CHECK(sv_state(SV_LOGIN) == SV_WRONG_LOGIN && !s_nvs_n && !sv_server(NULL, 0, NULL));
    login(); CHECK(sv_server(name, sizeof name, NULL) && !strcmp(name, "Pretend")); UNTIL(s_nvs_n);
    s_wifi = false; s_news++; UNTIL(1); sv_ask_albums(SV_BY_ARTIST, NULL); settle(SV_ALBUMS); CHECK(sv_state(SV_ALBUMS) == SV_NO_WIFI); s_wifi = true;
    /* lists, over several pages; the newer question wins */
    sv_ask_albums(SV_BY_ARTIST, NULL); settle(SV_ALBUMS); CHECK(sv_state(SV_ALBUMS) == SV_FINE && sv_album_count() == ALBUMS && sv_album(1202, &a) && !strcmp(a.name, "Album 1202 & more") && !strcmp(a.artist, "Bj\xC3\xB6rk") && !sv_album(ALBUMS, &a));
    for (int i = 0; i < 40; i++) sv_ask_albums(i & 1 ? SV_BY_ARTIST : SV_SEARCH, "hit");
    sv_ask_albums(SV_SEARCH, "hit"); settle(SV_ALBUMS); CHECK(sv_album_count() == 2 && sv_album(1, &a) && !strcmp(a.id, "al-9") && !strcmp(a.song, "Another \"hit\""));

    /* the files as they are, each once; what can't be played as MP3; what is gone is said to be */
    reset(); int ad = s_added; get_info_t g = get_all(7);
    { lib_track_t t; if (s_added != ad + 4 || strcmp(s_of, "Album: 7?")) fprintf(stderr, "%d added, of \"%s\"; got %d, had %d, failed %d, trouble %d\n", s_added - ad, s_of, g.got, g.had, g.failed, g.trouble); CHECK(s_added == ad + 4 && !strcmp(s_of, "Album: 7?") && library_get(s_added_id, &t) && !t.served); ad = s_added; }
    CHECK(g.got == 4 && g.failed == 1 && !g.had && g.trouble == GET_NOT_GIVEN && !g.busy && sv_get_state(&(sub_album_t){ .id = "al-7" }, NULL) == GET_FAILED);
    CHECK(same(in(7, "01 First.mp3"), F_MP3) && same(in(7, "2-02 Second.flac"), F_FLAC) && same(in(7, "03 Third.mp3"), F_MP3) && same(in(7, "04 Fourth.mp3"), F_MP3) && same(in(7, "cover.jpg"), F_JPEG));
    CHECK(v.downloads == 4 && !v.raws && v.mp3s == 2 && v.covers == 1 && library_count() == 4 && s_library >= 4);
    CHECK(!rf_exists(TD_ROOT "/.get/part") && !rf_exists(TD_ROOT "/.get/cover"));
    /* again: nothing is asked for that is there, also when the workbench has made something else of it */
    CHECK(rename(in(7, "2-02 Second.flac"), in(7, "2-02 Second.opus")) == 0); reset(); g = get_all(7); CHECK(g.had == 4 && !g.got && v.downloads == 1 && s_added == ad);
    a = album(7); sv_open(&a); settle(SV_SONGS); CHECK(sv_song_count() == 5 && sv_song(0, &so, &here) && here && sv_song(4, &so, &here) && !here);
    /* files aren't given out: it streams them as they are, and stops asking */
    login(); reset(); v.no_download = true; g = get_all(8); CHECK(g.got == 4 && v.downloads == 1 && v.raws >= 3 && same(in(8, "2-02 Second.flac"), F_FLAC));
    login(); reset(); v.forbidden = true; g = get_all(9); CHECK(g.got == 4 && v.downloads == 1 && same(in(9, "2-02 Second.flac"), F_FLAC));
    login(); reset(); v.forbidden = v.no_raw = true; g = get_all(10); CHECK(g.got == 4 && same(in(10, "2-02 Second.mp3"), F_MP3));
    /* it breaks off: on from there, or from the beginning */
    login(); reset(); v.cut = 3; g = get_all(11); CHECK(g.got == 4 && v.ranges >= 3 && same(in(11, "01 First.mp3"), F_MP3) && same(in(11, "2-02 Second.flac"), F_FLAC));
    reset(); v.cut = 3; v.no_range = true; g = get_all(12); CHECK(g.got == 4 && same(in(12, "01 First.mp3"), F_MP3));
    reset(); v.cut = 1000; v.no_range = true; g = get_all(13); CHECK(!g.got && g.trouble == GET_NO_ANSWER && !rf_exists(in(13, "01 First.mp3")));
    reset(); v.no_length = true; g = get_all(14); CHECK(g.got == 4 && same(in(14, "2-02 Second.flac"), F_FLAC));
    /* the card is full; a recording begins in the middle; so does stopping */
    reset(); s_room = 33ull << 20; g = get_all(15); CHECK(!g.got && g.trouble == GET_FULL); s_room = 64000000000ull;
    reset(); v.slow = true; int o = s_over; a = album(16); CHECK(sv_get(&a, NULL)); UNTIL(info().busy && v.downloads == 1); usleep(100000);
    s_deck = DECK_RECORDING; UNTIL(info().hold == GET_HOLD_REC); const int before = v.asked; usleep(100000); CHECK(v.asked == before); s_deck = DECK_STOPPED; copied(o); CHECK(info().got == 4 && v.ranges >= 1 && same(in(16, "01 First.mp3"), F_MP3));
    s_lead = 20; o = s_over; a = album(17); CHECK(sv_get(&a, NULL)); UNTIL(info().hold == GET_HOLD_PLAY); CHECK(s_over == o); s_lead = 120; copied(o); CHECK(info().got == 4);
    reset(); v.slow = true; o = s_over; for (int i = 20; i < 30; i++) { a = album(i); CHECK(sv_get(&a, NULL)); } UNTIL(info().busy && v.downloads > 0); CHECK(sv_get_state(&(sub_album_t){ .id = "al-29" }, NULL) == GET_WAITING); sv_get_stop(); copied(o); CHECK(sv_get_state(&(sub_album_t){ .id = "al-29" }, NULL) == GET_NO && !rf_exists(in(29, "01 First.mp3")));
    /* one song; and the list can be full */
    reset(); a = album(31); sv_open(&a); settle(SV_SONGS); CHECK(sv_song(1, &so, &here) && !here); sub_album_t al = { .id = "al-31", .name = "Album: 31?", .artist = "AC/DC" }; o = s_over; CHECK(sv_get(&al, &so)); copied(o); CHECK(info().got == 1 && same(in(31, "2-02 Second.flac"), F_FLAC) && sv_song(1, &so, &here) && here && sv_get_state(&(sub_album_t){ .id = "al-31" }, so.id) == GET_DONE && sv_get_state(&(sub_album_t){ .id = "al-31" }, NULL) == GET_NO);
    s_deck = DECK_RECORDING; int n = 0; for (int i = 100; i < 300; i++) { a = album(i); n += sv_get(&a, NULL); } CHECK(n == SV_QUEUE); UNTIL(info().busy); o = s_over; sv_get_stop(); s_deck = DECK_STOPPED; copied(o);
    /* on and off as fast as it goes */
    for (int i = 0; i < 300; i++) { a = album(40 + i % 5); sv_get(&a, NULL); if (i % 3 == 0) sv_get_stop(); if (i % 7 == 0) sv_open(&a); usleep((useconds_t)(rand() % 3000)); } sv_get_stop(); UNTIL(!info().busy);
    /* every order is one the server knows; playlists: their songs go to their albums, once, and the list becomes a tape in its order */
    for (int i = 0; i < SV_SORTS; i++) { sv_ask_albums((sv_list_t)i, NULL); settle(SV_ALBUMS); CHECK(sv_state(SV_ALBUMS) == SV_FINE && sv_album_count() >= 200 && sv_album(0, &a) && !a.list); }
    login(); reset(); sv_ask_albums(SV_PLAYLISTS, NULL); settle(SV_ALBUMS); CHECK(sv_album_count() == 2 && sv_album(0, &a) && a.list && a.songs == 3 && !strcmp(a.name, "Road / trip") && !strcmp(a.artist, "ann"));
    CHECK(sv_get_state(&a, NULL) == GET_NO);                                          /* though an album has the same id */
    sv_open(&a); settle(SV_SONGS); CHECK(sv_song_count() == 3 && sv_song(1, &so, &here) && here && sv_song(0, &so, &here) && !here);
    for (int i = 0; i < 2; i++) {
        /* s_over is read while this one is held up: then that of the hurry above, or of the one before, has come and isn't taken for this one's */
        s_deck = DECK_RECORDING; CHECK(sv_get(&a, NULL)); UNTIL(info().hold == GET_HOLD_REC); o = s_over; s_deck = DECK_STOPPED; copied(o); g = info(); CHECK(g.got == (i ? 0 : 1) && g.had == (i ? 2 : 1) && g.failed == 1);
        playlist_t *l; uint32_t *ids; CHECK(playlist_list(TD_TAPE_DIR, &l) == 1 && !strcmp(l[0].name, "Road _ trip") && playlist_load(TD_TAPE_DIR, l[0].name, &ids) == 2);
        CHECK(ids[0] == library_find(TD_LIB_DIR "/Various/Sampler/09 Guest.flac") && ids[1] == library_find(in(7, "01 First.mp3"))); free(l); free(ids);
    }
    v.short_list = true; o = s_over; CHECK(sv_get(&a, NULL)); copied(o); { playlist_t *l; CHECK(playlist_list(TD_TAPE_DIR, &l) == 2 && !strcmp(l[1].name, "Road _ trip (2)")); free(l); }
    connected();
    tapes();
    dlna();
    /* another password now; forgotten */
    sv_forget(); CHECK(!sv_server(NULL, 0, NULL)); sv_ask_albums(SV_BY_ARTIST, NULL); settle(SV_ALBUMS); CHECK(sv_state(SV_ALBUMS) == SV_NO_SERVER);
    static const uint8_t none[sizeof s_nvs]; CHECK(!memcmp(s_nvs, none, s_nvs_n));
    s_look = false; pthread_join(lt, NULL);
}

static void on_found(void *a) { (void)a; }
static int find(void)
{
    static md_found_t f = { .service = SV_SERVICE }; md_browse(&f, 3000, on_found, yes, NULL);
    for (int i = 0; i < f.n; i++) { uint8_t ip[4] = { 0 }; const bool r = md_is_local(f.s[i].host) && md_find_host(f.s[i].host, ip, yes, NULL); printf("%s: %s:%u%s  %u.%u.%u.%u  (asked by name: %s)\n", f.s[i].name, f.s[i].host, f.s[i].port, f.s[i].path, f.s[i].ip[0], f.s[i].ip[1], f.s[i].ip[2], f.s[i].ip[3], r && !memcmp(ip, f.s[i].ip, 4) ? "the same" : "no"); }
    if (!f.n) printf("nobody announces %s here\n", SV_SERVICE);
    static char d[DL_FOUND][128]; const int k = dl_browse(DL_SERVER, d, DL_FOUND, 3000, yes, NULL); for (int i = 0; i < k; i++) printf("DLNA: %s\n", d[i]); if (!k) printf("no DLNA server answers here\n");
    return f.n || k ? 0 : 1;
}
static int live(char **a)
{
    sub_server_t s = { 0 }; CHECK(sub_address(s.url, sizeof s.url, a[0])); snprintf(s.user, sizeof s.user, "%s", a[1]); snprintf(s.pass, sizeof s.pass, "%s", a[2]);
    sv_login("live", &s); settle(SV_LOGIN); printf("login: %d\n", sv_state(SV_LOGIN)); if (sv_state(SV_LOGIN) != SV_FINE) return 1;
    settle(SV_LIBRARY); printf("%u songs and %d playlists in its library: %d\n", (unsigned)library_served_count(), sv_tape_count(), sv_state(SV_LIBRARY)); sv_disconnect();
    sv_ask_albums(SV_BY_ARTIST, NULL); settle(SV_ALBUMS); const int n = sv_album_count(); printf("%d albums\n", n);
    s_deck = DECK_RECORDING; const int o = s_over; sub_album_t al; for (int i = 0; i < n && i < SV_QUEUE; i++) if (sv_album(i, &al)) { printf("  %s: %s (%u)\n", al.artist, al.name, al.songs); CHECK(sv_get(&al, NULL)); }
    s_deck = DECK_STOPPED; if (n) copied(o); const get_info_t g = info(); printf("copied %u, there already %u, failed %u (%d)\n", g.got, g.had, g.failed, g.trouble);
    lib_track_t t; for (uint32_t i = 0; library_at(i, &t); i++) printf("  %s | %s | %s | %u | %.1f s\n", t.path + sizeof TD_LIB_DIR, t.title, t.artist, t.track_no, t.duration_ms / 1000.0);
    return g.failed != 0;
}

/* ---- somebody who answers to "is there a DLNA server" ---- */
static atomic_int s_ssdp;
static void *answer_all(void *x)
{
    const int fd = (int)(intptr_t)x; char q[1000];
    for (;;) {
        struct sockaddr_in from; socklen_t n = sizeof from; const ssize_t k = recvfrom(fd, q, sizeof q - 1, 0, (struct sockaddr *)&from, &n); if (k <= 0) break; q[k] = 0;
        if (strncmp(q, "M-SEARCH * HTTP/1.1\r\n", 21) || (!strstr(q, "ST: " DL_SERVER "\r\n") && !strstr(q, "ST: " UDN "\r\n"))) continue;
        s_ssdp++; static char r[400]; const int m = snprintf(r, sizeof r, "HTTP/1.1 200 OK\r\nST: x\r\nUSN: " UDN "::x\r\nLOCATION: http://%s:%d/rootDesc.xml\r\n\r\n", inet_ntoa(from.sin_addr), s_dl_port); sendto(fd, r, (size_t)m, 0, (struct sockaddr *)&from, n);
    }
    return NULL;
}
static int open_to_all(void)
{
    const int l = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in me = { .sin_family = AF_INET }; socklen_t n = sizeof me; pthread_t t;
    CHECK(bind(l, (struct sockaddr *)&me, sizeof me) == 0 && listen(l, 50) == 0 && getsockname(l, (struct sockaddr *)&me, &n) == 0 && !pthread_create(&t, NULL, listen_on, (void *)(intptr_t)l)); return ntohs(me.sin_port);
}
static int moved(void)
{
    const int fd = socket(AF_INET, SOCK_DGRAM, 0), on = 1; struct sockaddr_in me = { .sin_family = AF_INET, .sin_port = htons(1900) }; struct ip_mreq g = { 0 }; g.imr_multiaddr.s_addr = inet_addr("239.255.255.250"); pthread_t t;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on); if (bind(fd, (struct sockaddr *)&me, sizeof me) || setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &g, sizeof g)) { perror("no multicast here"); return 1; }
    make_files(); v.dl_songs = 30; s_dl_port = open_to_all(); pthread_create(&t, NULL, answer_all, (void *)(intptr_t)fd);
    sv_find(); settle(SV_FIND); sv_found_t f; int at = -1; for (int i = 0; i < sv_found_count(); i++) if (sv_found(i, &f) && !strcmp(f.s.udn, UDN)) { at = i; break; }
    if (at < 0) { printf("not found (%d questions came)\n", s_ssdp); return 1; }
    printf("%s at %s: %s\n", f.name, f.where, f.s.url); CHECK(!strcmp(f.name, "NAS: &Music"));
    static char ip[20]; snprintf(ip, sizeof ip, "%.*s", (int)strcspn(f.s.url + 7, ":"), f.s.url + 7); dl_ip = ip;
    f.s.url[strlen(f.s.url) - 1] = 'x';                                                  /* where it was says 404 now */
    sv_login(f.name, &f.s); settle(SV_LOGIN); CHECK(sv_state(SV_LOGIN) == SV_FINE); settle(SV_LIBRARY); sub_server_t s; CHECK(sv_state(SV_LIBRARY) == SV_FINE && library_served_count() == 30 && sv_server(NULL, 0, &s) && strstr(s.url, "/rootDesc.xml") && !strstr(s.url, ".xmx"));
    printf("found again at %s\n", s.url); fflush(NULL); _exit(0);
}

int main(int c, char **a)
{
    signal(SIGPIPE, SIG_IGN);
    if (c > 1 && !strcmp(a[1], "find")) return find();
    CHECK(rf_mkdirs(TD_LIB_DIR) == 0 && library_init_at(TD_LIB_DIR, NULL) == 0);
    pthread_t t; pthread_create(&t, NULL, wifi, NULL);
    sv_init();
    if (c > 1 && !strcmp(a[1], "moved")) return moved();
    if (c > 4) return live(a + 2);
    language(); finding(); make_files(); dl_language();
    const int l = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in me = { .sin_family = AF_INET }; me.sin_addr.s_addr = htonl(INADDR_LOOPBACK); socklen_t n = sizeof me;
    CHECK(bind(l, (struct sockaddr *)&me, sizeof me) == 0 && listen(l, 50) == 0 && getsockname(l, (struct sockaddr *)&me, &n) == 0); s_port = ntohs(me.sin_port);
    pthread_create(&t, NULL, listen_on, (void *)(intptr_t)l);
    client();
    fprintf(stderr, "test_server OK\n");
    fflush(NULL); _exit(0);
}
