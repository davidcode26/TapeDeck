/* Two Tape Decks of a group: one gives out its songs (server/own.c), the other has them in its library and fetches one to play
 * (server/decks.c). Each is a process of its own with a card of its own; the connection breaks off, lies, is slow, and goes away. */
#include <signal.h>
#include <sys/resource.h>
#include "shape.h"
#include "app/app_events.h"
#include "audiofiles/media_read.h"
#include "audiofiles/ogg_opus_writer.h"
#include "app/app_state.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "lib/cover.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "lib/slicebook.h"
#include "songid/song_id.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include "net/near.h"
#include "rec/rec_files.h"
#include "rec/recorder.h"
#include "server/decks.h"
#include "server/own.h"
#include "server/server.h"
#include "server/subsonic.h"
#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <netdb.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); if (v) kill(0, SIGTERM); _exit(1); } } while (0)
#define PASS "abcdefgh23456789"

/* what both processes see */
static struct {
    atomic_int  port, cut, cuts, slow, asked, streams, ranges, rescan, quit, no_file, bend, printed, lends, sliced, paged, more, hide;      /* sliced: how often the list of slices was asked for; paged: from its beginning; hide: its songs can't be had. cut: answers break off after so many bytes, cuts: so many times */
} *v;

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
deck_state_t app_state_get(void) { return DECK_STOPPED; }
static _Atomic uint64_t s_room = 64000000000ull; bool board_sd_space(uint64_t *a, uint64_t *f) { *a = 64000000000ull; *f = s_room; return true; }
static atomic_bool s_wifi = true;
bool net_on(void) { return s_wifi; }
static atomic_int s_news;
void net_holds_changed(void) { s_news++; }
static void *wifi(void *a) { (void)a; for (int seen = -1;; usleep(500)) { const int n = s_news; if (n != seen) { seen = n; const net_wanted_t w = net_wanted(); if (w.need) net_tell(w, s_wifi ? NET_YES : NET_NO); } } return NULL; }
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { (void)id; (void)d; (void)n; return 0; }
int sv_cover(const char *id, char *p, size_t cap) { (void)id; (void)p; (void)cap; return -1; }
static atomic_int s_now;
void group_now(void) { s_now++; }
void group_awake(uint32_t s) { CHECK(s == 600); }
bool group_naps(void) { return false; }
static _Atomic bool s_near; static _Atomic int s_wakes;       /* the other deck is in the air */
bool near_there(const char *name) { return s_near && !strcmp(name, "deck-a"); }
bool near_wake(const char *name, wake_ask_t what, uint8_t minutes, bool (*go_on)(void *), void *arg) { CHECK(!strcmp(name, "deck-a") && what == WAKE_USUAL && minutes == 10 && go_on(arg)); s_wakes++; return true; }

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

/* ================ the deck that has the songs ================ */
typedef struct { int fd; long left; } wire_t;
static int some(void *arg, void *b, size_t n) { const ssize_t k = recv(((wire_t *)arg)->fd, b, n < 7 ? n : 7, 0); return k > 0 ? (int)k : 0; }     /* in small pieces */
static bool out(void *arg, const void *b, size_t n)
{
    wire_t *w = arg;
    if (v->slow) usleep((useconds_t)v->slow);
    const size_t m = w->left >= 0 && (size_t)w->left < n ? (size_t)w->left : n;
    if (w->left >= 0) w->left -= (long)m;
    return (!m || send(w->fd, b, m, 0) == (ssize_t)m) && m == n;
}
static void calm(void *arg) { (void)arg; }
static void *one(void *arg)
{
    wire_t w = { .fd = (int)(intptr_t)arg, .left = -1 };
    char peek[600] = "";
    usleep(1000);
    const ssize_t k = recv(w.fd, peek, sizeof peek - 1, MSG_PEEK);
    if (k > 0) peek[k] = 0;
    v->asked++;
    const bool stream = strstr(peek, "/stream") != NULL;
    if (stream) v->streams++;
    if (strstr(peek, "Range:")) v->ranges++;
    if (strstr(peek, "/tapeDeckSliced")) { v->sliced++; v->paged += strstr(peek, "&from=0&") != NULL; }
    if (v->hide && strstr(peek, "/search3")) { close(w.fd); return NULL; }
    if (stream && v->no_file) { close(w.fd); return NULL; }
    if (v->cuts > 0 && v->cut) { v->cuts--; w.left = v->cut; }
    if (v->bend) { v->bend = 0; const char bad[] = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n<subsonic-response status=\"ok\"><scanStatus count=\"9\" stamp=\"zz\"/><searchResult3><song id=\"../../x\" title=\"&#0;&bad;\" suffix=\"mp3\"/><song id=\"\""; send(w.fd, bad, sizeof bad - 1, 0); shutdown(w.fd, SHUT_WR); while (recv(w.fd, peek, sizeof peek, 0) > 0) { } close(w.fd); return NULL; }
    own_answer(&(own_io_t){ some, out, calm, &w }, PASS, "deck-a");
    v->lends = own_lending();
    shutdown(w.fd, SHUT_WR);
    close(w.fd);
    return NULL;
}

static const char *s_made;                    /* when the next songs say they came out; NULL: they don't */
static void wav(const char *path, const char *title, const char *artist, const char *album, uint32_t secs)
{
    uint8_t h[44], info[400];
    const uint32_t n = secs * 8000 * 2;
    size_t k = 12;
    const char *const id[] = { "INAM", "IART", "IPRD", "ICRD" }, *const text[] = { title, artist, album, s_made };
    memcpy(info, "LIST", 4); memcpy(info + 8, "INFO", 4);
    for (int i = 0; i < 4 && text[i]; i++) { const uint32_t l = (uint32_t)strlen(text[i]) + 1; memcpy(info + k, id[i], 4); memcpy(info + k + 4, &l, 4); memcpy(info + k + 8, text[i], l); k += 8 + l; if (k & 1) info[k++] = 0; }
    const uint32_t l = (uint32_t)k - 8, all = 36 + n + (uint32_t)k, sixteen = 16, rate = 8000, bytes = 16000;
    memcpy(info + 4, &l, 4);
    memcpy(h, "RIFF", 4); memcpy(h + 4, &all, 4); memcpy(h + 8, "WAVEfmt ", 8); memcpy(h + 16, &sixteen, 4);
    memcpy(h + 20, (uint8_t[]){ 1, 0, 1, 0 }, 4); memcpy(h + 24, &rate, 4); memcpy(h + 28, &bytes, 4); memcpy(h + 32, (uint8_t[]){ 2, 0, 16, 0 }, 4);
    memcpy(h + 36, "data", 4); memcpy(h + 40, &n, 4);
    char dir[300]; snprintf(dir, sizeof dir, "%s", path); *strrchr(dir, '/') = 0;
    CHECK(rf_mkdirs(dir) == 0);
    FILE *f = fopen(path, "wb"); CHECK(f);
    fwrite(h, 1, 44, f);
    for (uint32_t i = 0; i < n; i++) fputc((int)((i * 31 + secs + (i >> 9)) & 255), f);
    fwrite(info, 1, k, f);
    CHECK(fclose(f) == 0);
}
static uint8_t made_up(uint64_t file, size_t at) { return (uint8_t)(file >> at % 57); }
static void song_file(const char *artist, const char *album, const char *title, uint32_t secs)
{
    char p[300]; snprintf(p, sizeof p, TD_LIB_DIR "/%s/%s/%s.wav", artist, album, title); wav(p, title, artist, album, secs);
}
/* its karaoke copy, as the workbench names it */
static void sung_file(const char *artist, const char *album, const char *title, uint32_t secs)
{
    char p[300]; snprintf(p, sizeof p, TD_LIB_DIR "/%s/%s/%s.karaoke.opus", artist, album, title);
    char al[100]; snprintf(al, sizeof al, "%s" MEDIA_KARAOKE, album);
    const rec_tags_t g = { .title = title, .artist = artist, .album = al, .encoder = "Tape Deck 0.2", .stems = true, .from = "karaoke" };
    oo_writer_t *w = oo_open(p, 4, 48000, 312, &g, 0); CHECK(w);
    for (uint32_t i = 0; i < secs * 50; i++) { uint8_t b[60], q[20] = { 0xfc, (uint8_t)i }; size_t n = oo_join(b, q, sizeof q, false); n += oo_join(b + n, q, sizeof q, true); CHECK(!oo_write_packet(w, b, n, 960)); }
    CHECK(!oo_close(w, &g, secs * 48000, NULL));
}
static void open_library(void) { CHECK(rf_mkdirs(TD_LIB_DIR) == 0 && rf_mkdirs(TD_TAPE_DIR) == 0 && library_init_at(TD_LIB_DIR, NULL) == 0 && library_scan(NULL) == 0); }

#define MANY 420
static const char *const k_left[6] = { TD_ROOT "/Tables/wide.tbl", TD_ROOT "/Tables/wide.list", TD_ROOT "/Tables/wide.tmp", TD_ROOT "/Tables/sliced-deck-z-1.tbl", TD_ROOT "/Tables/sliced-deck-1-0.tbl", TD_ROOT "/Tables/twins.tbl" };
static uint8_t s_made_of[SLICES_LONGEST * SLICE_NARROW];
static void slices_for(uint64_t file, uint32_t ms, uint32_t k)
{
    for (size_t b = 0; b < k * SLICE_NARROW; b++) s_made_of[b] = made_up(file, b);
    CHECK(slicebook_add(file, ms, s_made_of, k));
    v->printed++;
}
static void deck_a(const char *dir, bool backwards)
{
    const bool is = access(dir, F_OK) == 0;      /* it is there from before: only its slices are made anew */
    CHECK((is || mkdir(dir, 0775) == 0) && chdir(dir) == 0);
    v->printed = 0;
    if (!is) {
    song_file("Ann & \"Bob\"", "Tea < Time", "Kettle > Cup", 20);
    song_file("Both", "Shared", "On both", 11);
    song_file("Zed", "Long", "Big one", 200);
    { FILE *f = fopen(TD_LIB_DIR "/Zed/Long/Big one.lrc", "wb"); CHECK(f && fputs("[00:01.00]One\n[00:05.00]Two\n", f) >= 0 && !fclose(f)); }
    { FILE *f = fopen(TD_LIB_DIR "/Both/Shared/On both.lrc", "wb"); CHECK(f && fputs("One\nTwo\n", f) >= 0 && !fclose(f)); }
    sung_file("Zed", "Long", "Big one", 200);
    for (int i = 0; i < MANY; i++) { char t[20], al[20]; snprintf(t, sizeof t, "Song %03d", i); snprintf(al, sizeof al, "Set %d", i / 20); song_file("Many", al, t, 1); }
    FILE *c = fopen(TD_LIB_DIR "/Zed/Long/cover.jpg", "wb"); fwrite("\xFF\xD8picture", 1, 9, c); fclose(c);
    }
    open_library();
    uint32_t *ids; const uint32_t n = library_card_songs(&ids);
    CHECK(n == MANY + 3 || is);
    playlist_t made; CHECK(playlist_save_mix(TD_TAPE_DIR, ids, 2, &made) == 0);
    /* slices of all but every tenth; made up, each its own. What an earlier version left is deleted, and nothing else */
    if (!is) { CHECK(rf_mkdirs(TD_ROOT "/Tables") == 0); for (int i = 0; i < 6; i++) { FILE *f = fopen(k_left[i], "wb"); CHECK(f && !fclose(f)); } }
    CHECK(slicebook_open(TD_ROOT));
    if (!is) for (int i = 0; i < 6; i++) { CHECK((access(k_left[i], F_OK) == 0) == (i > 3)); if (i > 3) remove(k_left[i]); }
    for (uint32_t j = 0; j < n; j++) {
        const uint32_t i = backwards ? n - 1 - j : j;
        uint64_t file; uint32_t ms;
        CHECK(library_next_file(ids[i], &file, &ms) == ids[i]);
        if (i % 10) slices_for(file, ms, ids[i] == 5 ? SLICES_LONGEST : 1 + (uint32_t)(file % 60));
    }
    CHECK(slicebook_keep());
    free(ids);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) }; socklen_t len = sizeof a;
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(bind(fd, (struct sockaddr *)&a, sizeof a) == 0 && listen(fd, 8) == 0 && getsockname(fd, (struct sockaddr *)&a, &len) == 0);
    fcntl(fd, F_SETFL, O_NONBLOCK);
    v->port = ntohs(a.sin_port);
    while (!v->quit) {
        const int s = accept(fd, NULL, NULL);
        if (v->rescan == 1) { song_file("New", "Later", "Came later", 3); CHECK(library_scan(NULL) == 0); v->rescan = 0; }
        if (v->more) {                       /* 1: slices of one that had none. 2: a new song, and its slices */
            uint64_t file; uint32_t ms;
            if (v->more == 2) { song_file("New", "Later", "Newcomer", 4); CHECK(library_scan(NULL) == 0); }
            for (uint32_t i = 0; i < 131072; i++) if (library_has(i) && library_next_file(i, &file, &ms) == i && !slicebook_has(file, ms) && !strncmp(library_title(i, LIB_ROOM), v->more == 1 ? "Song " : "Newcomer", 5)) { slices_for(file, ms, 7); break; }
            CHECK(slicebook_keep());
            v->more = 0;
        }
        if (s < 0) { usleep(2000); continue; }
        fcntl(s, F_SETFL, 0);
#ifdef SO_NOSIGPIPE
        setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &(int){ 1 }, sizeof(int));
#endif
        pthread_t t; pthread_create(&t, NULL, one, (void *)(intptr_t)s); pthread_detach(t);
    }
    usleep(200000);
    _exit(0);
}

/* ================ the one that plays them ================ */
static char s_got[300000];
static size_t ask(const char *head)           /* the whole answer, as text */
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)v->port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(connect(fd, (struct sockaddr *)&a, sizeof a) == 0);
#ifdef SO_NOSIGPIPE
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &(int){ 1 }, sizeof(int));
#endif
    send(fd, head, strlen(head), 0);
    size_t n = 0; ssize_t k;
    while (n < sizeof s_got - 1 && (k = recv(fd, s_got + n, sizeof s_got - 1 - n, 0)) > 0) n += (size_t)k;
    s_got[n] = 0; close(fd);
    return n;
}
static size_t get(const char *method, const char *more, const char *extra)
{
    char b[900]; snprintf(b, sizeof b, "GET /rest/%s?u=tapedeck&p=enc:61626364656667683233343536373839&v=1.16.1&c=x%s HTTP/1.1\r\nHost: x\r\n%s\r\n", method, more, extra);
    return ask(b);
}
static bool said(const char *s) { return strstr(s_got, s) != NULL; }
static char *between(const char *a, char *o, size_t cap) { const char *p = strstr(s_got, a); CHECK(p); p += strlen(a); snprintf(o, cap, "%.*s", (int)strcspn(p, "\""), p); return o; }
static bool on(void) { return true; }
static group_peer_t peer(void) { return (group_peer_t){ .name = "deck-a", .ip = { 127, 0, 0, 1 }, .port = 1, .music = (uint16_t)v->port }; }
static bool look(void) { const group_peer_t p = peer(); return decks_look(&p, 1, PASS, false, on); }
#define EACH(i) for (uint32_t i = 0; i < 131072 + 5000; i += i == 5000 ? 131072 - 5000 : 1)
static uint32_t by_title(const char *t) { EACH(i) if (library_has(i) && !strcmp(library_title(i, LIB_ROOM), t)) return i; return LIB_NONE; }
static uint32_t lent(void) { return library_lent_count(); }
static uint32_t reach(void) { uint32_t n = 0; for (uint32_t i = 0; (i = library_lent_after(i)) != LIB_NONE; i++) n += decks_reach(i); return n; }
/* its list as it was, but for the stamp: it is asked for again */
static void stale(void) { FILE *f = fopen(TD_ROOT "/Tables/lent-deck-a.tsv", "r+b"); CHECK(f); CHECK(fseek(f, 32, SEEK_SET) == 0); fputc('x', f); fclose(f); }
static _Atomic int s_told;
static void told(void) { s_told++; }
static decks_song_t wait_for(uint32_t id, char *path)
{
    decks_song_t s;
    for (int i = 0; (s = decks_song(id, path)) == DECKS_COMING; i++) { CHECK(i < 8000); usleep(2000); if (s_now) { s_now = 0; look(); } }
    return s;
}
static bool same(const char *a, const char *b)
{
    FILE *f = fopen(a, "rb"), *g = fopen(b, "rb"); CHECK(f && g);
    int c, d; do { c = fgetc(f); d = fgetc(g); } while (c == d && c != EOF);
    fclose(f); fclose(g); return c == d;
}
static int files(void) { DIR *d = opendir(TD_ROOT "/.lent"); int n = 0; for (struct dirent *e; d && (e = readdir(d));) n += e->d_name[0] != '.'; if (d) closedir(d); return n; }

/* ================ lists that come by way of others ================ */
#define HAVE_C TD_ROOT "/Sync/deck-c/have.tsv"
#define HAVE_E TD_ROOT "/Sync/deck-e/have.tsv"
static void who(const char *name) { CHECK(rf_mkdirs(TD_ROOT "/Sync") == 0); FILE *f = fopen(TD_ROOT "/device.txt", "wb"); CHECK(f && fprintf(f, "%s\n", name) > 0 && !fclose(f)); }
static int lines(const char *p, const char *with) { FILE *f = fopen(p, "rb"); CHECK(f); char l[1000]; int n = 0; while (fgets(l, sizeof l, f)) n += strstr(l, with) != NULL; fclose(f); return n; }
static void add_to(const char *p, const char *text) { FILE *f = fopen(p, "ab"); CHECK(f && fputs(text, f) >= 0 && !fclose(f)); }
static bool alone(void) { return decks_look(NULL, 0, "", true, on); }
static void write_c(void)                     /* writes down what it has */
{
    CHECK(mkdir("c", 0775) == 0 && chdir("c") == 0);
    who("deck-c");
    song_file("Both", "Shared", "On both", 11);
    song_file("Cee", "First", "Goes away", 5);
    for (int i = 0; i < 30; i++) { char t[20]; snprintf(t, sizeof t, "See %02d", i); s_made = i == 7 ? "1984-05-01" : NULL; song_file("Cee", "First", t, 2 + i % 3); }
    s_made = NULL;
    open_library();
    CHECK(!decks_written()); decks_write();
    CHECK(decks_written() && decks_own() == 1 && lines(HAVE_C, "\t") == 33 && lines(HAVE_C, "#y\t1984\n") == 1);      /* the year of the one that says one, a line of its own */
    CHECK(SHAPE(HAVE_C, SHAPE_UUID "\t" SHAPE_ID "\t[0-9]+\t[0-9]+\twav\t[0-9]+\t(On both|Goes away|See [0-9]+)\t(Both|Cee)\t(Shared|First)\t" SHAPE_TEXT, "#y\t1984"));
    decks_write(); CHECK(decks_own() == 1 && lines(HAVE_C, "\t") == 33);        /* nothing new */
    CHECK(remove(TD_LIB_DIR "/Cee/First/Goes away.wav") == 0); song_file("Cee", "Second", "Came later", 4);
    add_to(HAVE_C, "torn off");
    CHECK(library_scan(NULL) == 0); decks_write();
    CHECK(decks_own() == 2 && lines(HAVE_C, "\t") == 35 && lines(HAVE_C, "-\t") == 1 && SHAPE(HAVE_C, SHAPE_UUID "(\t" SHAPE_TEXT "){9}", "-\t" SHAPE_UUID, "torn off", "#y\t1984") && lines(HAVE_C, "Came later") == 1 && lines(HAVE_C, "torn off\n") == 1);
    decks_write(); CHECK(decks_own() == 2);
}
static uint32_t on_deck(const char *name) { char is[LIB_DECK_NAME]; for (uint32_t i = 0; i <= LIB_DECKS; i++) if (library_deck(i, is) && !strcmp(is, name)) return 1u << i; return 0; }
/* a song is on each deck that has it, though it stands in the library once */
static void who_has(void)
{
    const uint32_t c = on_deck("deck-c"), both = by_title("On both"), x = by_title("See 07");
    CHECK(on_deck("deck-d") == 1 && c > 1 && !on_deck("deck-e") && !library_lent(both) && library_on(both) == (1 | c) && library_on(x) == c && !library_on(LIB_NONE) && !library_on(99999));
    const uint64_t mark = library_mark();
    CHECK(!alone() && library_mark() == mark);
    CHECK(rf_mkdirs(TD_ROOT "/Sync/deck-e") == 0 && system("cp " HAVE_C " " HAVE_E) == 0 && alone() && lent() == 31);
    const uint32_t e = on_deck("deck-e");
    CHECK(e > 1 && e != c && library_on(both) == (1 | c | e) && library_on(x) == (c | e) && library_mark() == mark);      /* the songs are the same ones: who else has them is nothing to what is made of them */
    char tr[SONG_ID_TEXT], l[100]; CHECK(library_track(x, tr)); snprintf(l, sizeof l, "-\t%s\n", tr); add_to(HAVE_E, l);
    CHECK(alone() && library_on(x) == c && library_on(both) == (1 | c | e));
    CHECK(decks_reach_name("deck-d") && !decks_reach_name("deck-c") && !decks_reach_name("deck-x"));
    CHECK(!remove(HAVE_E)); alone(); CHECK(library_on(both) == (1 | c | e));      /* a new edition of it is being fetched: not a moment without the songs */
    CHECK(!rmdir(TD_ROOT "/Sync/deck-e")); alone(); CHECK(library_on(both) == (1 | c) && library_on(x) == c);      /* it is gone */
}
static void read_d(void)                      /* has never met it: the file came from a third one */
{
    CHECK(mkdir("d", 0775) == 0 && chdir("d") == 0);
    who("deck-d"); CHECK(rf_mkdirs(TD_ROOT "/Sync/deck-c") == 0);
    song_file("Both", "Shared", "On both", 11); open_library();
    decks_expect(); alone(); CHECK(decks_ready() && !lent());
    CHECK(system("cp ../c/" HAVE_C " " HAVE_C) == 0);
    CHECK(alone() && lent() == 31 && !reach() && by_title("Goes away") == LIB_NONE && by_title("Came later") != LIB_NONE && !alone());
    const uint32_t x = by_title("See 07"); lib_track_t t; char tr[SONG_ID_TEXT], l[400];
    CHECK(library_get(x, &t) && !strcmp(t.artist, "Cee") && !strcmp(t.album, "First") && t.duration_ms == 3000 && t.format == MF_WAV && library_track(x, tr));
    CHECK(library_year(x) == 1984 && !library_year(by_title("See 06")));       /* the year came along */
    who_has();
    /* half a line is waited for; a song labelled anew; one that is gone */
    snprintf(l, sizeof l, "%s\t0000000000000001\t3000\t9\twav\t3\tNew na", tr); add_to(HAVE_C, l); alone(); CHECK(lent() == 31 && by_title("See 07") != LIB_NONE && by_title("New na") == LIB_NONE);
    add_to(HAVE_C, "me\tCee\tFirst\tPop\n"); CHECK(alone() && lent() == 31 && by_title("See 07") == LIB_NONE && by_title("New name") != LIB_NONE);
    CHECK(!library_year(by_title("New name")));                                 /* the last line about it says none; then one does, and one that follows no song is nobody's */
    add_to(HAVE_C, "#y\t1991\n#y\t1955\n"); CHECK(alone() && lent() == 31 && library_year(by_title("New name")) == 1991 && !library_year(by_title("See 06")));
    CHECK(library_track(by_title("See 08"), tr)); snprintf(l, sizeof l, "-\t%s\n", tr); add_to(HAVE_C, l); CHECK(alone() && lent() == 30 && by_title("See 08") == LIB_NONE);
    decks_write(); CHECK(lines(TD_ROOT "/Sync/deck-d/have.tsv", "\t") == 1);     /* only its own */
}
static void again_d(void)                     /* started again, without a network */
{
    CHECK(chdir("d") == 0); open_library();
    decks_expect(); CHECK(!lent() && alone() && lent() == 30 && by_title("New name") != LIB_NONE && !reach());
    CHECK(library_on(by_title("On both")) > 1);
    /* nothing has changed: its own list is only read, not even opened to be written */
    { uint64_t f = 0; uint32_t ms; char sh[300]; CHECK(library_next_file(by_title("On both"), &f, &ms) == by_title("On both"));      /* without a table in Tables it has another file ID after each start */
      snprintf(sh, sizeof sh, "sed -E 's/^([^\t]+\t)[0-9a-f]{16}/\\1%016llx/' " TD_ROOT "/Sync/deck-d/have.tsv > x && mv x " TD_ROOT "/Sync/deck-d/have.tsv", (unsigned long long)f); CHECK(system(sh) == 0); }
    CHECK(chmod(TD_ROOT "/Sync/deck-d/have.tsv", 0444) == 0); decks_write(); CHECK(decks_written() && lines(TD_ROOT "/Sync/deck-d/have.tsv", "\t") == 1); CHECK(chmod(TD_ROOT "/Sync/deck-d/have.tsv", 0644) == 0);
    CHECK(decks_forget() && library_on(by_title("On both")) == 1 && !on_deck("deck-c") && !on_deck("deck-d") && !lent() && access(HAVE_C, F_OK) && !access(TD_ROOT "/Sync/deck-d/have.tsv", F_OK));
}
static void on_its_own(void (*fn)(void)) { const pid_t p = fork(); int st; if (!p) { fn(); _exit(0); } waitpid(p, &st, 0); CHECK(WIFEXITED(st) && !WEXITSTATUS(st)); }

/* ---- its list of slices: once, and then only what is new. Each of these is a start of the same deck ---- */
#define FAR_E(k) TD_ROOT "/Tables/sliced-deck-a-" #k ".tbl"
static uint32_t slices_e(void) { return book_count(slicebook()); }
static void start_e(void)
{
    CHECK((access("e", F_OK) == 0 || mkdir("e", 0775) == 0) && chdir("e") == 0);
    open_library();
    CHECK(slicebook_open(TD_ROOT));
    pthread_t t; pthread_create(&t, NULL, wifi, NULL);
    v->sliced = v->paged = 0;
}
/* so often it was asked for, and so often from the beginning, in one look */
static void look_e(int asks, int all) { v->sliced = v->paged = 0; look(); if (v->sliced != asks || v->paged != all) fprintf(stderr, "asked %d times, %d of them for all\n", (int)v->sliced, (int)v->paged); CHECK(v->sliced == asks && v->paged == all); }
static void right_e(void)                    /* each song has its own, and all have some that should */
{
    int n = 0;
    static uint8_t st[SLICES_LONGEST * SLICE_NARROW];
    for (uint32_t i = 0; i < slices_e(); i++) {
        book_song_t p;
        CHECK(book_get(slicebook(), i, &p));
        if (library_of_file(p.file) == LIB_NONE) continue;       /* from when it had another file ID */
        n++;
        CHECK(library_lent(library_of_file(p.file)) && book_read(slicebook(), i, 0, p.n, st, true) == p.n);
        for (size_t b = 0; b < p.n * SLICE_NARROW; b++) CHECK(st[b] == made_up(p.file, b));
    }
    CHECK(n == v->printed);
}
static void first_e(void)
{
    start_e(); look();
    CHECK(slices_e() == (uint32_t)v->printed && v->sliced > 2 && v->paged == 1 && !access(FAR_E(0), F_OK) && access(FAR_E(1), F_OK));
    right_e(); look_e(0, 0);
}
static void more_e(void)
{
    start_e(); look_e(1, 0);                 /* the page that was last: is it the same list? */
    look_e(0, 0);
    const uint32_t n = slices_e();
    v->more = 1; while (v->more) usleep(2000);
    look_e(1, 0); CHECK(slices_e() == n + 1);
    const group_peer_t none = { 0 }; decks_look(&none, 0, PASS, true, on); look_e(0, 0);      /* it leaves, and is back */
    v->hide = 1; v->more = 2; while (v->more) usleep(2000);
    look_e(1, 0); CHECK(slices_e() == n + 1 && by_title("Newcomer") == LIB_NONE);              /* whose slices are these? */
    look_e(0, 0);
}
static void waits_e(void)
{
    start_e(); const uint32_t n = slices_e();
    v->hide = 0; look_e(1, 0); CHECK(by_title("Newcomer") != LIB_NONE && slices_e() == n + 1 && n + 1 == (uint32_t)v->printed);
    right_e(); look_e(0, 0);
}
static void other_e(void)                    /* its songs have other numbers now */
{
    start_e(); const uint32_t n = slices_e();
    look(); CHECK(v->paged == 1 && v->sliced > 3 && slices_e() >= n); right_e(); look_e(0, 0);
}
static void damaged_e(void)
{
    start_e(); const uint32_t n = slices_e();
    FILE *f = fopen(FAR_E(0), "r+b"); CHECK(f && !fseek(f, 5, SEEK_SET) && fputc(0x5a, f) == 0x5a && !fclose(f));
    look(); CHECK(v->paged == 1 && slices_e() == n); right_e(); look_e(0, 0);
    CHECK(decks_forget() && access(FAR_E(0), F_OK) && access(FAR_E(1), F_OK));
}

static int s_yes = -1; static bool on_yes(void *arg) { (void)arg; return s_yes < 0 || s_yes-- > 0; }
static uint32_t s_lent_id[2]; static char s_lent_path[2][DECKS_PATH]; static bool s_lent_ok[2];
static bool on_always(void *arg) { (void)arg; return true; }
static void *borrower(void *arg)
{
    const int i = *(int *)arg; char to[40]; snprintf(to, sizeof to, "deck/.heard/%d", i);
    s_lent_ok[i] = decks_borrow(s_lent_id[i], to, s_lent_path[i], on_always, NULL);
    return NULL;
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);                                /* Linux has no SO_NOSIGPIPE */
    CHECK(argc == 2 && chdir(argv[1]) == 0);
    on_its_own(write_c); on_its_own(read_d); on_its_own(again_d);
    puts("lists by way of others, and after a restart: ok");
    setpgid(0, 0);
    v = mmap(NULL, sizeof *v, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    for (int again = 0; again < 2; again++) {
        const pid_t one = fork();
        if (!one) deck_a("s", again);
        while (!v->port) { CHECK(waitpid(one, NULL, WNOHANG) == 0); usleep(5000); }
        if (!again) { on_its_own(first_e); on_its_own(more_e); on_its_own(waits_e); } else { on_its_own(other_e); on_its_own(damaged_e); }
        v->quit = 1;
        int st; waitpid(one, &st, 0); CHECK(WIFEXITED(st) && !WEXITSTATUS(st));
        memset((void *)v, 0, sizeof *v);
    }
    puts("only what is new in the list of slices: ok");
    const pid_t child = fork();
    if (!child) deck_a("a", false);
    while (!v->port) { CHECK(waitpid(child, NULL, WNOHANG) == 0); usleep(5000); }
    CHECK(mkdir("b", 0775) == 0 && chdir("b") == 0);
    song_file("Both", "Shared", "On both", 11);
    CHECK(rf_mkdirs(TD_ROOT "/.lent") == 0);
    fclose(fopen(TD_ROOT "/.lent/old.mp3", "wb"));
    open_library();
    pthread_t t; pthread_create(&t, NULL, wifi, NULL);

    /* what it says, to any player */
    ask("GET / HTTP/1.1\r\n\r\n"); CHECK(said("404"));
    ask("GET /rest/ping HTTP/1.1\r\n\r\n"); CHECK(said("code=\"40\""));
    ask("GET /rest/ping.view?u=tapedeck&p=wrong HTTP/1.1\r\n\r\n"); CHECK(said("code=\"40\""));
    ask("GET /rest/stream?u=admin&p=" PASS " HTTP/1.1\r\n\r\n"); CHECK(said("code=\"40\""));
    ask("GET /rest/ping.view?p=" PASS "&u=tapedeck HTTP/1.1\r\n\r\n"); CHECK(said("status=\"ok\"") && said("deck-a"));
    { char h[33], b[300]; sub_md5(PASS "salt", 20, h); snprintf(b, sizeof b, "GET /rest/ping?u=tapedeck&t=%s&s=salt HTTP/1.1\r\n\r\n", h); ask(b); CHECK(said("status=\"ok\"")); }
    { char *b = malloc(5000); memset(b, 'a', 4999); b[4999] = 0; memcpy(b, "GET /", 5); ask(b); free(b); CHECK(!said("200 OK")); }       /* a request without an end */
    { char b[200]; strcpy(b, "GET /rest/ping?%"); ask(strcat(b, " HTTP/1.1\r\n\r\n")); CHECK(said("code=\"40\"")); }
    get("nonsense", "", ""); CHECK(said("status=\"failed\""));
    char id[80], al[80], ar[80];
    get("search3", "&query=big+ONE", ""); CHECK(said("title=\"Big one\"") && !said("Kettle")); between("<song id=\"", id, sizeof id);
    /* whether songs have lyrics: timed, just text, none; and a file nobody has is passed over */
    { char q[200] = "", f[24], want[80]; static const char *const s[] = { "&query=big+ONE", "&query=on+both", "&query=kettle" };
      for (int i = 0; i < 3; i++) { get("search3", s[i], ""); between(" file=\"", f, sizeof f); snprintf(q + strlen(q), sizeof q - strlen(q), "&f=%s", f); }
      strcat(q, "&f=0000000000000001"); get("tapeDeckLyrics", q, ""); CHECK(said("text/plain") && said("\r\n\r\nTDlyrics1\n") && !said("0000000000000001 "));
      for (int i = 0; i < 3; i++) { snprintf(want, sizeof want, "%.16s %d\n", q + 3 + i * 19, 2 - i); CHECK(said(want)); }
      get("tapeDeckLyrics", "", ""); CHECK(said("Content-Length: 10\r\n")); }
    get("search3", "&query=kettle", ""); CHECK(said("Kettle &gt; Cup") && said("Ann &amp; &quot;Bob&quot;") && said("Tea &lt; Time") && said("suffix=\"wav\"") && said("duration=\"20\""));
    get("search3", "&query=&songCount=5&songOffset=422&albumCount=0", ""); CHECK(said("<song ") && !said("<album"));
    get("getScanStatus", "", ""); CHECK(said("count=\"424\""));
    get("getAlbumList2", "&type=alphabeticalByName&size=500", ""); CHECK(said("Set 20") && said("name=\"Long\""));
    get("search3", "&query=Long&songCount=0", ""); between("id=\"al-", al, sizeof al);
    { char m[120]; snprintf(m, sizeof m, "&id=al-%s", al); get("getAlbum", m, ""); CHECK(said("Big one") && !said("Song 0")); get("getCoverArt", m, ""); CHECK(said("image/jpeg")); }
    get("getAlbum", "&id=al-0000000000000001", ""); CHECK(said("code=\"70\""));
    get("getArtists", "", ""); CHECK(said("<index name=\"A\">") && said("name=\"Zed\"") && said("</artists>"));
    get("getArtists", "", ""); { const char *p = strstr(s_got, "name=\"Zed\""); CHECK(p); while (strncmp(p, "ar-", 3)) p--; snprintf(ar, sizeof ar, "&id=%.19s", p); }
    get("getArtist", ar, ""); CHECK(said("name=\"Long\"") && !said("Set 1"));
    get("getPlaylists", "", ""); CHECK(said("songCount=\"2\"")); between("id=\"pl-", al, sizeof al);
    { char m[120]; snprintf(m, sizeof m, "&id=pl-%s", al); get("getPlaylist", m, ""); CHECK(said("<entry id=")); }
    { char m[120]; snprintf(m, sizeof m, "&id=%s", id);
      get("getSong", m, ""); CHECK(said("Big one"));
      get("getCoverArt", m, ""); CHECK(said("image/jpeg") && said("Content-Length: 9"));
      get("stream", m, "Range: bytes=99999999-\r\n"); CHECK(said("416") && !v->lends);                /* nobody has got a song yet */
      size_t n = get("stream", m, "Range: bytes=10-19\r\n"); CHECK(said("206 Partial") && said("Content-Range: bytes 10-19/") && n > 14 && !memcmp(s_got + n - 14, "\r\n\r\nVEfmt ", 10));
      get("stream", m, "Range: bytes=99999999-\r\n"); CHECK(said("416"));
      get("stream", m, "Range: bytes=19-10\r\n"); CHECK(!said("200 OK") || said("Content-Length: "));
      char h[700]; snprintf(h, sizeof h, "HEAD /rest/stream?u=tapedeck&p=" PASS "%s HTTP/1.1\r\n\r\n", m); n = ask(h); CHECK(said("200 OK") && n < 400); }
    /* the karaoke copy: an album of its own, and the song asked for from there is that file; asked for by its own ID the song is the original */
    get("search3", "&query=Karaoke&songCount=0", ""); CHECK(said("Long (Karaoke)")); between("id=\"al-", al, sizeof al);
    { char m[120], ka[80]; snprintf(m, sizeof m, "&id=al-%s", al); get("getAlbum", m, ""); CHECK(said("Big one") && said("suffix=\"opus\"") && !said("suffix=\"wav\"")); between("<song id=\"", ka, sizeof ka);
      CHECK(!strncmp(ka, "ka-", 3)); snprintf(m, sizeof m, "&id=%s", ka); get("getSong", m, ""); CHECK(said("suffix=\"opus\"") && said("Long (Karaoke)"));
      get("getCoverArt", m, ""); CHECK(said("image/jpeg")); get("stream", m, ""); CHECK(said("audio/ogg") && said("OggS"));
      snprintf(m, sizeof m, "&id=%s", id); get("getSong", m, ""); CHECK(said("suffix=\"wav\"")); get("stream", "&id=ka-0000000000000001", ""); CHECK(said("404")); }
    get("stream", "&id=..%2f..%2fetc%2fpasswd", ""); CHECK(said("404"));
    static const struct { uint8_t ip[4]; bool near; } k_ip[] = { { { 192, 168, 1, 23 }, true }, { { 10, 0, 0, 1 }, true }, { { 172, 16, 0, 1 }, true }, { { 172, 31, 255, 1 }, true }, { { 172, 32, 0, 1 }, false }, { { 172, 15, 0, 1 }, false }, { { 169, 254, 3, 4 }, true },
        { { 127, 0, 0, 1 }, true }, { { 100, 64, 0, 1 }, true }, { { 100, 127, 9, 9 }, true }, { { 100, 128, 0, 1 }, false }, { { 100, 63, 0, 1 }, false }, { { 8, 8, 8, 8 }, false }, { { 192, 169, 1, 1 }, false }, { { 0, 0, 0, 0 }, false } };
    for (size_t i = 0; i < sizeof k_ip / sizeof *k_ip; i++) CHECK(own_local(k_ip[i].ip) == k_ip[i].near);
    CHECK(v->lends);
    /* an older version is told that there are no prints, and may ask for some all the same */
    get("getScanStatus", "", ""); CHECK(said(" prints=\"0\"") && !said(" age=") && said(" makes=\"")); get("tapeDeckPrinted", "&from=0", ""); CHECK(!said(OWN_LIST) && !said("TDhave"));
    /* and that there are no wide slices: none of the others come in their place */
    get("getScanStatus", "", ""); CHECK(said(" wide=\"0\"") && said(" wideAge=\"0\"") && !said(" slices=\"0\""));
    for (int kind = 0; kind < 2; kind++) { /* which slices there are: all of them, in pieces, each under its song */
      own_list_t h; uint32_t from = 0, rows = 0, pieces = 0; const size_t m = sizeof OWN_LIST - 1;
      do { char q[40]; snprintf(q, sizeof q, "&w=%d&from=%u", kind, (unsigned)from); const size_t got = get("tapeDeckSliced", q, ""); const char *b = strstr(s_got, "\r\n\r\n"); CHECK(b && got); b += 4;
           CHECK(!memcmp(b, OWN_LIST, m)); memcpy(&h, b + m, sizeof h); CHECK(h.rows <= OWN_ROWS && got == (size_t)(b - s_got) + m + sizeof h + h.rows * sizeof(own_row_t));
           for (uint32_t i = 0; i < h.rows; i++) { own_row_t r; memcpy(&r, b + m + sizeof h + i * sizeof r, sizeof r); CHECK(r.file && r.song && r.ms); }
           rows += h.rows; pieces++; CHECK(!h.next || h.next > from); from = h.next; } while (from);
      CHECK(kind ? pieces == 1 && !rows : pieces > 1 && rows == (uint32_t)v->printed); }
    puts("what it says: ok");

    /* its songs in the other's library */
    char path[DECKS_PATH];
    decks_want(3, 4);                         /* before there is a group */
    CHECK(slicebook_open(TD_ROOT) && !decks_ready()); decks_none(); CHECK(decks_ready()); decks_expect(); CHECK(!decks_ready());
    CHECK(library_count() == 1 && look() && decks_ready());
    const uint32_t n = library_count();
    printf("lent: %u of %u\n", (unsigned)lent(), (unsigned)n);
    CHECK(n == MANY + 3 && lent() == MANY + 2 && library_served_count() == 0);
    uint32_t *ids; CHECK(library_served_ids(&ids) == 0); free(ids);
    CHECK(library_card_songs(&ids) == 1); free(ids);
    CHECK(!look() && library_count() == n && reach() == MANY + 2);
    /* and their slices */
    int slices = 0, own = 0;
    for (uint32_t i = 0; i < book_count(slicebook()); i++) {
        book_song_t p; static uint8_t st[SLICES_LONGEST * SLICE_NARROW];
        CHECK(book_get(slicebook(), i, &p) && book_read(slicebook(), i, 0, p.n, st, true) == p.n && p.n);
        if (!library_served(library_of_file(p.file))) { CHECK(library_of_file(p.file) == by_title("On both") && !own++); continue; }
        CHECK(library_lent(library_of_file(p.file)));
        for (size_t b = 0; b < p.n * SLICE_NARROW; b++) CHECK(st[b] == made_up(p.file, b));
        slices++;
    }
    /* a board also has those of its own song, which the other has made of its copy */
    printf("slices: %d of %d\n", slices, (int)v->printed); CHECK(slices + own >= v->printed - 1 && slices > 370);
#ifdef TD_NO_PRINTS
    CHECK(own == 1);
#else
    CHECK(!own);
#endif
    const uint32_t big = by_title("Big one"), kettle = by_title("Kettle > Cup"), both = by_title("On both");
    CHECK(library_lent(big) && library_lent(kettle) && both != LIB_NONE && !library_served(both));
    { char tr[SONG_ID_TEXT]; CHECK(library_track(big, tr) && !strcmp(tr, id) && library_find_track(id) == big); }
    CHECK(!strcmp(library_text(kettle, LIB_ARTIST), "Ann & \"Bob\""));
    /* they are among the files of their kind, if those of other decks are asked for */
    for (int theirs = 0; theirs < 2; theirs++) {
        lib_track_t *t = malloc(sizeof *t); uint32_t *of, had = 0; CHECK(t && library_get(big, t));
        const uint32_t m = library_of_format(t->format, theirs, &of);
        for (uint32_t i = 0; i < m; i++) had += of[i] == big;
        CHECK(had == (uint32_t)theirs); free(of); free(t);
    }
    /* a music server that comes and goes leaves them alone, and the other way round */
    lib_track_t *l = calloc(1, sizeof *l);
    snprintf(l->path, sizeof l->path, "sub:/x/1"); strcpy(l->title, "Served"); strcpy(l->artist, "S"); l->mtime = 77; l->format = 3;
    library_serve_begin(); library_serve(l, 1); library_serve_end();
    CHECK(library_count() == n + 1 && library_served_count() == 1 && lent() == MANY + 2);
    v->rescan = 1; while (v->rescan) usleep(2000);
    CHECK(look() && lent() == MANY + 3 && library_served_count() == 1 && by_title("Came later") != LIB_NONE);
    library_unserve(); CHECK(lent() == MANY + 3 && library_served_count() == 0);
    /* a mix of them names the songs, no files */
    const uint32_t mix[2] = { both, big };
    playlist_t made; CHECK(playlist_save_mix(TD_TAPE_DIR, mix, 2, &made) == 0 && playlist_load(TD_TAPE_DIR, made.name, &ids) == 2 && ids[1] == big); free(ids);
    { char m[200]; snprintf(m, sizeof m, TD_TAPE_DIR "/%s.m3u8", made.name); FILE *f = fopen(m, "rb"); CHECK(f); char b[2000]; b[fread(b, 1, sizeof b - 1, f)] = 0; fclose(f); CHECK(strstr(b, id) && !strstr(b, "sub:")); }
    puts("in the library: ok");

    /* one to play, and the next */
    decks_want(big, kettle);
    CHECK(wait_for(big, path) == DECKS_HERE && same(path, "../a/" TD_LIB_DIR "/Zed/Long/Big one.wav") && strstr(path, ".wav"));
    CHECK(wait_for(kettle, path) == DECKS_HERE && files() == 2);          /* and what was left from the last time is gone */
    const int before = v->streams;
    decks_want(big, kettle); usleep(50000); CHECK(v->streams == before && decks_song(big, path) == DECKS_HERE);
    for (int i = 0; i < 6; i++) { char s[20]; snprintf(s, sizeof s, "Song %03d", i); const uint32_t x = by_title(s); decks_want(x, LIB_NONE); CHECK(wait_for(x, path) == DECKS_HERE); }
    CHECK(files() == 3);
    /* the connection breaks three times: it goes on from there */
    v->cut = 700000; v->cuts = 3; v->ranges = 0;
    decks_want(big, LIB_NONE); CHECK(wait_for(big, path) == DECKS_HERE && v->ranges == 3 && same(path, "../a/" TD_LIB_DIR "/Zed/Long/Big one.wav"));
    v->cuts = 0;
    /* another one is wanted meanwhile */
    for (int i = 0; i < 4; i++) { char s[20]; snprintf(s, sizeof s, "Song %03d", 20 + i); const uint32_t x = by_title(s); decks_want(x, LIB_NONE); CHECK(wait_for(x, path) == DECKS_HERE); }
    v->slow = 20000; decks_want(big, LIB_NONE); usleep(100000); v->slow = 0;
    const uint32_t other = by_title("Song 099"); decks_want(other, big); CHECK(wait_for(other, path) == DECKS_HERE && wait_for(big, path) == DECKS_HERE);
    /* read while it comes: nothing but what is in it, over a break, and on when it has its name */
    { FILE *is = fopen("../a/" TD_LIB_DIR "/Zed/Long/Big one.wav", "rb"); CHECK(is); static uint8_t a[20000], b[20000]; media_fmt_t fmt = MF_UNKNOWN; decks_early_t *e;
      for (int i = 0; i < 4; i++) { char t[20]; snprintf(t, sizeof t, "Song %03d", 30 + i); const uint32_t x = by_title(t); decks_want(x, LIB_NONE); CHECK(wait_for(x, path) == DECKS_HERE && !decks_early_ready(x, 0)); }
      CHECK(!decks_early(big, &fmt)); v->slow = 3000; v->cut = 900000; v->cuts = 1; v->ranges = 0; decks_early_tell(told); s_told = 0;
      decks_want(big, LIB_NONE); for (int i = 0; !(e = decks_early(big, &fmt)); i++) { CHECK(i < 8000); usleep(500); }
      const uint64_t size = decks_early_file.size(e); const bool before_all = decks_early_have(e) < size; CHECK(before_all && fmt == MF_WAV && decks_song(big, path) == DECKS_COMING && decks_early_have(e) >= 192 * 1024);
      fseek(is, 0, SEEK_END); CHECK((uint64_t)ftell(is) == size && !decks_early_ready(big, 3600000));
      uint64_t at = 0; int held = 0;
      while (at < size) { const uint64_t have = decks_early_have(e); CHECK(have != DECKS_LOST); size_t n = sizeof b; if (n > size - at) n = (size_t)(size - at); if (have < at + n) { held++; usleep(1000); continue; }
        CHECK(decks_early_file.read(e, at, b, n) == n && !fseek(is, (long)at, SEEK_SET) && fread(a, 1, n, is) == n && !memcmp(a, b, n)); at += n; if (held > 20) v->slow = 0; }
      CHECK(held && v->ranges == 1 && wait_for(big, path) == DECKS_HERE && same(path, "../a/" TD_LIB_DIR "/Zed/Long/Big one.wav") && s_told > 10 && !decks_early_ready(big, 0));
      CHECK(decks_early_file.read(e, size - 100, b, 1000) == 100 && decks_early_file.read(e, 0, b, 100) == 100 && !fseek(is, 0, SEEK_SET) && fread(a, 1, 100, is) == 100 && !memcmp(a, b, 100));
      decks_early_file.close(e); v->cuts = 0;
      /* another one is wanted while it is read: that is said, and nothing more comes of it */
      for (int i = 0; i < 4; i++) { char t[20]; snprintf(t, sizeof t, "Song %03d", 30 + i); const uint32_t x = by_title(t); decks_want(x, LIB_NONE); CHECK(wait_for(x, path) == DECKS_HERE); }
      v->slow = 3000; decks_want(big, LIB_NONE); for (int i = 0; !(e = decks_early(big, &fmt)); i++) { CHECK(i < 8000); usleep(500); }
      const uint32_t x = by_title("Song 040"); decks_want(x, LIB_NONE); CHECK(wait_for(x, path) == DECKS_HERE); v->slow = 0;
      CHECK(decks_early_have(e) == DECKS_LOST && !decks_early_file.read(e, 0, b, 100) && !decks_early_ready(big, 0)); decks_early_file.close(e); decks_early_tell(NULL);
      fclose(is); puts("read while it comes: ok"); }
    /* no room, nobody gives it out, and then again */
    s_room = 1000; const uint32_t s1 = by_title("Song 101"); decks_want(s1, LIB_NONE); CHECK(wait_for(s1, path) == DECKS_GONE); s_room = 64000000000ull;
    decks_want(s1, LIB_NONE); CHECK(wait_for(s1, path) == DECKS_HERE);
    v->no_file = 1; const uint32_t s2 = by_title("Song 102"); decks_want(s2, LIB_NONE); CHECK(wait_for(s2, path) == DECKS_GONE);
    v->no_file = 0; decks_want(s2, LIB_NONE); CHECK(wait_for(s2, path) == DECKS_HERE);
    /* it can't be written: then it can't be had, and isn't fetched over and over */
    { struct rlimit was; getrlimit(RLIMIT_FSIZE, &was); signal(SIGXFSZ, SIG_IGN); const uint32_t s5 = by_title("Song 103");
      setrlimit(RLIMIT_FSIZE, &(struct rlimit){ 1000, was.rlim_max }); decks_want(s5, LIB_NONE); const decks_song_t is = wait_for(s5, path); setrlimit(RLIMIT_FSIZE, &was); CHECK(is == DECKS_GONE);
      decks_want(s5, LIB_NONE); CHECK(wait_for(s5, path) == DECKS_HERE); }
    /* the workbench's, two at a time, beside one to play: whole, apart from the player's, and nothing is left of one that doesn't come */
    { char b[DECKS_PATH]; const int had = files(); const uint32_t s3 = by_title("Song 050"); CHECK(decks_here(big) && !decks_here(both) && decks_there()); mkdir("deck/.heard", 0775);
      s_lent_id[0] = big; s_lent_id[1] = kettle; pthread_t th[2]; static int k[2] = { 0, 1 };
      for (int i = 0; i < 2; i++) pthread_create(&th[i], NULL, borrower, &k[i]);
      decks_want(s3, LIB_NONE); CHECK(wait_for(s3, path) == DECKS_HERE);
      for (int i = 0; i < 2; i++) pthread_join(th[i], NULL);
      CHECK(s_lent_ok[0] && s_lent_ok[1] && same(s_lent_path[0], "../a/" TD_LIB_DIR "/Zed/Long/Big one.wav") && decks_song(s3, path) == DECKS_HERE); remove(s_lent_path[0]); remove(s_lent_path[1]);
      v->cut = 700000; v->cuts = 2; CHECK(decks_borrow(big, "deck/.heard/9", b, on_yes, NULL) && same(b, "../a/" TD_LIB_DIR "/Zed/Long/Big one.wav")); v->cuts = 0; remove(b);
      v->no_file = 1; CHECK(!decks_borrow(big, "deck/.heard/9", b, on_yes, NULL)); v->no_file = 0;
      s_room = 1000; CHECK(!decks_borrow(big, "deck/.heard/9", b, on_yes, NULL)); s_room = 64000000000ull;
      s_yes = 3; CHECK(!decks_borrow(big, "deck/.heard/9", b, on_yes, NULL)); s_yes = -1;
      CHECK(!decks_borrow(both, "deck/.heard/9", b, on_yes, NULL) && rmdir("deck/.heard") == 0 && files() <= 3 && had); }
    puts("songs to play: ok");

    /* answers that break off anywhere, or are nonsense, take nothing away */
    const uint32_t all = lent();
    { const group_peer_t p = peer();
      for (int c = 1; c < 60000; c += 1 + c / 3) {
          stale(); v->cut = c; v->cuts = 1; decks_look(&p, 1, PASS, false, on); v->cuts = 0; CHECK(lent() == all && reach() == all);
          stale(); v->bend = 1; decks_look(&p, 1, PASS, false, on); v->bend = 0; CHECK(lent() == all); }
      decks_look(&p, 1, PASS, false, on);
      decks_look(&p, 1, "wrong password", false, on); CHECK(lent() == all);
      const group_peer_t bad = { .name = "../../x", .ip = { 127, 0, 0, 1 }, .music = p.music }; const group_peer_t two[2] = { p, bad }; decks_look(two, 2, PASS, false, on); CHECK(lent() == all); }
    /* a goodbye counts at once, also against a look that began before it; who comes is looked for, and whoever isn't known is nobody */
    look(); CHECK(reach() == all && !decks_heard("deck-a", true) && !decks_heard("deck-z", true) && !decks_heard("deck-z", false) && !decks_heard("", false));
    CHECK(decks_heard("deck-a", false) && !reach() && !decks_heard("deck-a", false) && look() && !reach() && lent() == all);
    /* it is back: it counts at once, also while a look goes on that began before; then it has to be found */
    CHECK(decks_heard("deck-a", true) && reach() == all && !decks_heard("deck-a", true)); decks_look(NULL, 0, PASS, false, on); CHECK(reach() == all && !decks_there());
    decks_asking(); CHECK(look() && reach() == all && decks_there() && !decks_doubt());
    decks_heard("deck-a", false); decks_heard("deck-a", true); CHECK(reach() == all); decks_asking(); decks_look(NULL, 0, PASS, false, on); CHECK(!reach());
    decks_heard("deck-a", true); CHECK(decks_heard("deck-a", false) && !reach()); decks_asking(); look(); CHECK(reach() == all);
    /* missed once is still there; missed twice is away: its songs stay, but can't be had. sure is away at once */
    CHECK(!decks_look(NULL, 0, PASS, false, on) && reach() == all);
    look(); CHECK(!decks_look(NULL, 0, PASS, false, on) && decks_doubt() && reach() == all && decks_look(NULL, 0, PASS, false, on) && !reach() && lent() == all);
    CHECK(!decks_look(NULL, 0, "", true, on));
    { const int64_t t0 = esp_timer_get_time(); const uint32_t s3 = by_title("Song 200"); decks_want(s3, LIB_NONE); CHECK(wait_for(s3, path) == DECKS_GONE && esp_timer_get_time() - t0 < 1000000); }
    CHECK(look() && reach() == all && by_title("Big one") == big);
    { const uint32_t s3 = by_title("Song 200"); decks_want(s3, LIB_NONE); CHECK(wait_for(s3, path) == DECKS_HERE); }
    CHECK(decks_look(NULL, 0, "", true, on) && !reach() && lent() == all);
    /* a board whose Wi-Fi is off is woken; look() is its coming */
    s_near = true; CHECK(reach() == all && !s_wakes);
    { const uint32_t s4 = by_title("Song 203"); decks_want(s4, LIB_NONE); CHECK(wait_for(s4, path) == DECKS_HERE && s_wakes == 1); }
    s_near = false; decks_look(NULL, 0, "", true, on);
    /* its list damaged, in any way: what can be read is there, and once the other is back all of it */
    for (int k = 0; k < 40; k++) {
        FILE *f = fopen(TD_ROOT "/Tables/lent-deck-a.tsv", "r+b"); CHECK(f); fseek(f, 0, SEEK_END); const long n1 = ftell(f);
        for (int i = 0; i < 1 + k * 5; i++) { fseek(f, rand() % n1, SEEK_SET); fputc(rand() & 255, f); }
        fclose(f);
        if (k % 8 == 0) CHECK(truncate(TD_ROOT "/Tables/lent-deck-a.tsv", rand() % n1) == 0);
        CHECK(look()); CHECK(decks_look(NULL, 0, "", true, on));
        stale(); look(); CHECK(lent() == all); CHECK(decks_look(NULL, 0, "", true, on));
    }
    /* it leaves the group */
    CHECK(decks_forget() && !lent() && library_count() == 1 && access(TD_ROOT "/Tables/lent-deck-a.tsv", F_OK) && !decks_forget());
    decks_want(big, LIB_NONE); CHECK(decks_song(big, path) == DECKS_GONE || !library_has(big));
    free(l);
    v->quit = 1;
    int st; waitpid(child, &st, 0); CHECK(WIFEXITED(st) && !WEXITSTATUS(st));
    puts("damage and going away: ok");
    _exit(0);
}
