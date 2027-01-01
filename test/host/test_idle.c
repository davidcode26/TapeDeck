/* Several Tape Decks of a group, each a process of its own with a card of its own: they sync, songs come and go, and then nobody does anything.
 * Do they leave each other, and their cards, alone? What runs is net/group.c and all it calls; the network's names and the clock are made up here.
 *
 *     test_idle <folder> <this, as an app> <this, as a board> [minutes idle]
 *
 * The workbench (work/) isn't in it: that a phone fetches a board's songs to listen to them is not seen here. */
#undef fopen
#undef send
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/awake.h"
#include "app/clock.h"
#include "app/power.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "lib/artwork.h"
#include "lib/extras.h"
#include "lib/filters.h"
#include "lib/history.h"
#include "lib/jpeg_write.h"
#include "lib/library.h"
#include "lib/names.h"
#include "lib/playlist.h"
#include "lib/slicebook.h"
#include "lib/sounds.h"
#include "lib/tapes.h"
#include "net/group.h"
#include "net/near.h"
#include "net/net_wifi.h"
#include "nvs.h"
#include "play/player.h"
#include "rec/rec_files.h"
#include "rec/recorder.h"
#include "server/decks.h"
#include "server/own.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); _exit(1); } } while (0)
#define DECKS 3
#define SONGS 12
#define KINDS 64
enum { SYNC, IDLE, OVER };

/* what all of them see */
typedef struct { char what[96]; atomic_int n; atomic_uint bytes; } count_t;
typedef struct {
    char        name[40], tag[SHARE_TAG];
    atomic_int  port, music, shown;          /* shown: goes up with each change */
    atomic_int  songs, lent, files, filters; /* of them all: what it has */
    atomic_int  looks, todo, did;
    atomic_uint sent;
    atomic_int  kinds;
    count_t     c[KINDS];
} deck_t;
static struct { atomic_int phase; deck_t d[DECKS]; } *v;
static deck_t *me;
static int     s_i;
static FILE   *s_log;
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;

static int64_t real_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
int64_t esp_timer_get_time(void) { return real_us() * SPEED; }
TickType_t many_ticks(void) { return (TickType_t)(esp_timer_get_time() / 1000); }
/* only what is done while nobody does anything */
static void counted(unsigned bytes, const char *fmt, ...)
{
    char w[96];
    va_list a;
    if (v->phase != IDLE) return;
    va_start(a, fmt); vsnprintf(w, sizeof w, fmt, a); va_end(a);
    pthread_mutex_lock(&s_m);
    int i = 0;
    while (i < me->kinds && strcmp(me->c[i].what, w)) i++;
    if (i < KINDS) {
        if (i == me->kinds) { snprintf(me->c[i].what, sizeof w, "%s", w); me->kinds++; }
        me->c[i].n++;
        me->c[i].bytes += bytes;
    }
    pthread_mutex_unlock(&s_m);
}
void many_log(const char *tag, const char *fmt, ...)
{
    va_list a;
    pthread_mutex_lock(&s_m);
    if (s_log) {
        fprintf(s_log, "%9.1f %s %s: ", (double)(esp_timer_get_time() % 100000000000ll) / 1e6, v->phase == IDLE ? "idle" : "    ", tag);
        va_start(a, fmt); vfprintf(s_log, fmt, a); va_end(a);
        fputc('\n', s_log); fflush(s_log);
    }
    pthread_mutex_unlock(&s_m);
}
FILE *many_fopen(const char *path, const char *how)
{
    const char *p = strstr(path, "/Sync/") ? strstr(path, "/Sync/") + 1 : strstr(path, "/Tables/") ? strstr(path, "/Tables/") + 1 : path;
    char full[300];
    snprintf(full, sizeof full, "%s", p);
    for (char *c = full; *c; c++) if (*c >= '0' && *c <= '9' && strstr(path, "Library")) *c = '#';       /* the songs as one */
    counted(0, "%s %s", *how == 'r' && !strchr(how, '+') ? "reads" : "WRITES", full);
    return fopen(path, how);
}
ssize_t many_send(int fd, const void *p, size_t n, int flags) { const ssize_t k = send(fd, p, n, flags); if (k > 0 && v->phase == IDLE) me->sent += (unsigned)k; return k; }

/* ---- tasks, each with its bell ---- */
typedef struct { pthread_mutex_t m; pthread_cond_t c; unsigned n; void (*fn)(void *); void *arg; } bell_t;
static __thread bell_t *s_bell;
static bell_t *bell_new(void) { bell_t *b = calloc(1, sizeof *b); pthread_mutex_init(&b->m, NULL); pthread_cond_init(&b->c, NULL); return b; }
static void *task(void *p) { s_bell = p; s_bell->fn(s_bell->arg); return NULL; }
int many_task(void (*fn)(void *), void *arg, TaskHandle_t *h)
{
    bell_t *b = bell_new();
    pthread_t id;
    b->fn = fn; b->arg = arg;
    if (h) *h = b;
    return !pthread_create(&id, NULL, task, b) && !pthread_detach(id);
}
void xTaskNotifyGive(TaskHandle_t t) { bell_t *b = t; pthread_mutex_lock(&b->m); b->n++; pthread_cond_signal(&b->c); pthread_mutex_unlock(&b->m); }
uint32_t ulTaskNotifyTake(int clear, TickType_t w)
{
    if (!s_bell) s_bell = bell_new();
    bell_t *b = s_bell;
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    const uint64_t ns = w == portMAX_DELAY ? 3600ull * 1000000000 : w * 1000000ull / SPEED + (uint64_t)t.tv_nsec;
    t.tv_sec += (time_t)(ns / 1000000000); t.tv_nsec = (long)(ns % 1000000000);
    pthread_mutex_lock(&b->m);
    while (!b->n) if (pthread_cond_timedwait(&b->c, &b->m, &t)) break;
    const uint32_t got = b->n;
    if (got) b->n = clear ? 0 : got - 1;
    pthread_mutex_unlock(&b->m);
    return got;
}

/* ---- finding each other: what is shown is said once, and heard by the others ---- */
void group_show(const char *name, const char *tag, uint16_t port, uint16_t music)
{
    if (port) { snprintf(me->name, sizeof me->name, "%s", name); snprintf(me->tag, sizeof me->tag, "%s", tag); }
    me->music = music; me->port = port; me->shown++;
}
int group_look(const char *name, const char *tag, group_peer_t out[GROUP_MOST], bool (*go_on)(void))
{
    int n = 0;
    counted(0, "looks who is there");
    for (int i = 0; i < 30 && go_on(); i++) vTaskDelay(100);
    for (int i = 0; i < DECKS; i++) {
        const deck_t *d = &v->d[i];
        if (!d->port || !strcmp(d->name, name) || strcmp(d->tag, tag)) continue;
        out[n] = (group_peer_t){ .ip = { 127, 0, 0, 1 }, .port = (uint16_t)d->port, .music = (uint16_t)d->music };
        snprintf(out[n].name, sizeof out[n].name, "%s", d->name);
        snprintf(out[n++].host, sizeof out[0].host, "deck-%d.local", i);
    }
    return n;
}
static void *ears(void *a)
{
    (void)a;
    int had[DECKS] = { 0 };
    for (;; usleep(20000)) for (int i = 0; i < DECKS; i++) if (i != s_i && v->d[i].shown != had[i]) { had[i] = v->d[i].shown; group_heard(v->d[i].name, v->d[i].port != 0); }
    return NULL;
}

/* ESP-TLS without the TLS, on real sockets */
typedef struct { esp_tls_t t; int fd, to; } conn_t;
esp_tls_t *esp_tls_init(void) { conn_t *c = calloc(1, sizeof *c); c->fd = -1; return &c->t; }
int esp_tls_conn_destroy(esp_tls_t *t) { conn_t *c = (conn_t *)t; if (c->fd >= 0) close(c->fd); free(c); return 0; }
int esp_tls_conn_new_async(const char *h, int n, int port, const esp_tls_cfg_t *cfg, esp_tls_t *t)
{
    conn_t *c = (conn_t *)t;
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
    (void)h; (void)n; (void)cfg;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    c->fd = socket(AF_INET, SOCK_STREAM, 0);
    c->to = port;
    const bool ok = connect(c->fd, (struct sockaddr *)&a, sizeof a) == 0;
    fcntl(c->fd, F_SETFL, fcntl(c->fd, F_GETFL) | O_NONBLOCK);
    return ok ? 1 : -1;
}
ssize_t esp_tls_conn_write(esp_tls_t *t, const void *p, size_t n)
{
    const conn_t *c = (const conn_t *)t;
    const char *rest = n > 12 ? memmem(p, n, "/rest/", 6) : NULL;
    if (rest) {
        int to = -1;
        for (int i = 0; i < DECKS; i++) if (v->d[i].music == c->to) to = i;
        counted((unsigned)n, "asks deck %d for %.*s", to, (int)strspn(rest + 6, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"), rest + 6);
    }
    return many_send(c->fd, p, n, 0);
}
ssize_t esp_tls_conn_read(esp_tls_t *t, void *p, size_t n) { return recv(((conn_t *)t)->fd, p, n, 0); }
ssize_t esp_tls_get_bytes_avail(esp_tls_t *t) { (void)t; return 0; }
esp_err_t esp_tls_get_conn_sockfd(esp_tls_t *t, int *fd) { *fd = ((conn_t *)t)->fd; return 0; }
esp_err_t esp_crt_bundle_attach(void *c) { (void)c; return 0; }

/* ---- the rest of the deck: it lies there, plugged in, with its Wi-Fi on ---- */
#define CODE "ABCD-EFGH-IJKL-MNOP"
int nvs_get_str(nvs_handle_t h, const char *k, char *o, size_t *n) { (void)h; if (strcmp(k, "code")) return ESP_ERR_NVS_NOT_FOUND; snprintf(o, *n, CODE); return 0; }
int nvs_set_str(nvs_handle_t h, const char *k, const char *s) { (void)h; (void)k; (void)s; return 0; }
deck_state_t app_state_get(void) { return DECK_STOPPED; }
deck_settings_t *app_settings(void) { static deck_settings_t s; return &s; }
bool board_sd_space(uint64_t *a, uint64_t *f) { *a = *f = 64000000000ull; return true; }
bool net_on(void) { return true; }
bool net_is_on(bool *own) { *own = false; return true; }
void net_group(const char *s, const char *p) { (void)s; (void)p; }
static atomic_int s_holds;
void net_holds_changed(void) { s_holds++; }
static void *wifi(void *a) { (void)a; for (int had = -1;; usleep(2000)) { const int n = s_holds; if (n != had) { had = n; const net_wanted_t w = net_wanted(); if (w.need) net_tell(w, NET_YES); } } return NULL; }
bool power_plugged(void) { return true; }
bool power_rest(void) { return false; }
void power_work(bool on) { (void)on; }
void awake_keep(awake_t **h, const char *n, bool on) { (void)h; (void)n; (void)on; }
int32_t player_lead_ms(void) { return 1000; }
int  near_boards(void) { return 0; }
bool near_there(const char *n) { (void)n; return false; }
bool near_wake(const char *n, wake_ask_t w, uint8_t m, bool (*g)(void *), void *a) { (void)n; (void)w; (void)m; (void)g; (void)a; return false; }
void near_ask(wake_ask_t w, uint8_t m, bool o, void (*t)(bool)) { (void)w; (void)m; (void)o; (void)t; }
int sv_cover(const char *id, char *p, size_t cap) { (void)id; (void)p; (void)cap; return -1; }
artwork_t *artwork_make(const uint8_t *j, size_t n) { (void)j; (void)n; return NULL; }       /* there are no covers here */
void artwork_free(artwork_t *a) { (void)a; }
uint8_t *jpeg_write(const uint16_t *r, uint32_t w, uint32_t h, int q, size_t *n) { (void)r; (void)w; (void)h; (void)q; (void)n; return NULL; }
bool clock_greenwich(int64_t *u) { *u = time(NULL); return true; }
bool clock_sure(int64_t *u) { return clock_greenwich(u); }
const zone_t *clock_picked(void) { return NULL; }
/* as app/app_controller.c does */
esp_err_t td_post(td_event_id_t id, const void *d, size_t n)
{
    (void)n;
    if (id != TD_EVT_GROUP || !d) return 0;
    const uint8_t news = *(const uint8_t *)d;
    counted(0, "tells the screen%s", news & 4 ? ": other songs" : news & 1 ? ": something has come" : news & 2 ? ": covers have come" : "");
    if (news & 1) { names_came(); history_came(); }
    return 0;
}

/* ---- one of them ---- */
static void song(const char *title, uint32_t secs)
{
    char p[300], artist[20];
    uint8_t h[44], info[200];
    const uint32_t n = secs * 16000, sixteen = 16, rate = 8000, bytes = 16000;
    size_t k = 12;
    snprintf(artist, sizeof artist, "Deck %d", s_i);
    const char *const id[] = { "INAM", "IART", "IPRD" }, *const text[] = { title, artist, "All of them" };
    memcpy(info, "LIST", 4); memcpy(info + 8, "INFO", 4);
    for (int i = 0; i < 3; i++) { const uint32_t m = (uint32_t)strlen(text[i]) + 1; memcpy(info + k, id[i], 4); memcpy(info + k + 4, &m, 4); memcpy(info + k + 8, text[i], m); k += 8 + m; if (k & 1) info[k++] = 0; }
    const uint32_t in = (uint32_t)k - 8, all = 36 + n + (uint32_t)k;
    memcpy(info + 4, &in, 4);
    memcpy(h, "RIFF", 4); memcpy(h + 4, &all, 4); memcpy(h + 8, "WAVEfmt ", 8); memcpy(h + 16, &sixteen, 4);
    memcpy(h + 20, (uint8_t[]){ 1, 0, 1, 0 }, 4); memcpy(h + 24, &rate, 4); memcpy(h + 28, &bytes, 4); memcpy(h + 32, (uint8_t[]){ 2, 0, 16, 0 }, 4);
    memcpy(h + 36, "data", 4); memcpy(h + 40, &n, 4);
    snprintf(p, sizeof p, TD_LIB_DIR "/%s/All of them", artist); CHECK(rf_mkdirs(p) == 0);
    snprintf(p, sizeof p, TD_LIB_DIR "/%s/All of them/%s.wav", artist, title);
    FILE *f = fopen(p, "wb"); CHECK(f);
    fwrite(h, 1, 44, f);
    for (uint32_t i = 0; i < n; i++) fputc((int)((i * 31 + secs + (uint32_t)s_i + (i >> 9)) & 255), f);
    fwrite(info, 1, k, f);
    CHECK(fclose(f) == 0);
}
static int filters(void) { int n = 0; free(filters_all(&n)); return n; }
static void one(const char *root, int i)
{
    char p[300], t[40];
    s_i = i; me = &v->d[i];
    CHECK(chdir(root) == 0);
    snprintf(p, sizeof p, "deck%d.log", i); s_log = fopen(p, "wb");
    snprintf(p, sizeof p, "deck%d", i); CHECK(mkdir(p, 0775) == 0 && chdir(p) == 0);
    CHECK(rf_mkdirs(TD_LIB_DIR) == 0 && rf_mkdirs(TD_TAPE_DIR) == 0 && rf_mkdirs(TD_ROOT "/Tables") == 0);
    for (int k = 0; k < SONGS; k++) { snprintf(t, sizeof t, "Song %02d of deck %d", k, i); song(t, 2 + (uint32_t)k); }
    CHECK(library_init_at(TD_LIB_DIR, TD_ROOT "/index.bin") == 0 && library_scan(NULL) == 0);
    history_init(TD_ROOT);
    extras_init(TD_ROOT);
    sounds_open(TD_ROOT);
    filters_init(TD_ROOT);
    names_init(TD_ROOT, i ? i == 1 ? "A phone" : "A computer" : "");
    tapes_init(TD_ROOT, TD_TAPE_DIR);
    pthread_t id;
    CHECK(!pthread_create(&id, NULL, wifi, NULL) && !pthread_create(&id, NULL, ears, NULL));
    group_init(TD_ROOT);
    for (int parent = getppid(); v->phase != OVER && getppid() == parent; usleep(50000)) {
        if (v->phase == SYNC) { me->songs = (int)library_count(); me->lent = (int)library_lent_count(); me->filters = filters(); }
        if (me->did == me->todo) continue;
        if (i == 0) { snprintf(p, sizeof p, TD_LIB_DIR "/Deck 0/All of them/Song 03 of deck 0.wav"); CHECK(remove(p) == 0); library_scan(NULL); }       /* one goes */
        if (i == 1) { song("A new song", 20); library_scan(NULL); CHECK(filters_save("Mellow")); }
        if (i == 2) { history_play_start("Song 01 of deck 2", "Deck 2", "All of them", TD_LIB_DIR "/Deck 2/All of them/Song 01 of deck 2.wav", 3000); history_play_pos(2900); history_play_end(); }
        group_now();
        me->did = me->todo;
    }
    _exit(0);
}

static bool alike(const int lent[DECKS], int n_filters, int real_s)
{
    for (int s = 0; s < real_s * 10; s++, usleep(100000)) {
        bool all = true;
        for (int i = 0; i < DECKS; i++) all &= v->d[i].lent == lent[i] && v->d[i].filters == n_filters && v->d[i].did == v->d[i].todo;
        if (all) return true;
        int st;
        if (waitpid(-1, &st, WNOHANG) > 0) { fprintf(stderr, "one of them is gone (%x)\n", (unsigned)st); return false; }
    }
    for (int i = 0; i < DECKS; i++) fprintf(stderr, "deck %d: %d songs of others, not %d; %d filters\n", i, v->d[i].lent, lent[i], v->d[i].filters);
    return false;
}
int main(int argc, char **argv)
{
    char p[400];
    if (argc < 4) return 2;
    const bool child = !strcmp(argv[1], "-");
    snprintf(p, sizeof p, "%s/shared", argv[child ? 2 : 1]);
    const int fd = open(p, O_RDWR | O_CREAT, 0600);
    CHECK(fd >= 0 && ftruncate(fd, sizeof *v) == 0);
    v = mmap(NULL, sizeof *v, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    CHECK(v != MAP_FAILED);
    signal(SIGPIPE, SIG_IGN);
    if (child) { one(argv[2], atoi(argv[3])); return 0; }
    const int minutes = argc > 4 ? atoi(argv[4]) : 10;
    pid_t pid[DECKS];
    for (int i = 0; i < DECKS; i++) if (!(pid[i] = fork())) {
        char n[4]; snprintf(n, sizeof n, "%d", i);
        execl(argv[i ? 2 : 3], "test_idle", "-", argv[1], n, (char *)NULL);      /* the first one is a board */
        _exit(3);
    }
    const int first[DECKS] = { 2 * SONGS, 2 * SONGS, 2 * SONGS }, then[DECKS] = { 2 * SONGS + 1, 2 * SONGS - 1, 2 * SONGS };
    bool ok = alike(first, 0, 60);
    if (ok) {
        puts("they have each other's songs");
        for (int i = 0; i < DECKS; i++) v->d[i].todo++;
        ok = alike(then, 1, 60);
    }
    int chatty = 0;
    if (ok) {
        puts("and what has changed: a song gone, a new one, a filter, a song that was played");
        usleep(180 * 1000000 / SPEED);       /* three minutes to settle */
        v->phase = IDLE;
        usleep((useconds_t)(minutes * 60 * (1000000ll / SPEED)));
        v->phase = OVER;
        for (int i = 0; i < DECKS; i++) {
            deck_t *d = &v->d[i];
            if (d->sent > 4000u * (unsigned)(minutes + 1)) { chatty++; printf("deck %d says too much\n", i); }
            printf("\ndeck %d, %s, %d minutes with nothing to do: %u bytes sent\n", i, i ? "an app" : "a board", minutes, (unsigned)d->sent);
            for (int k = 0; k < d->kinds; k++) {
                const bool writes = !strncmp(d->c[k].what, "WRITES", 6);
                printf("  %4d x %s\n", d->c[k].n, d->c[k].what);
                const bool asks = !strncmp(d->c[k].what, "asks", 4);
                if (writes) { chatty++; printf("         ^ nothing is new, so nothing should be written\n"); }
                else if (asks && (!strstr(d->c[k].what, "getScanStatus") || d->c[k].n > minutes + 1)) { chatty++; printf("         ^ nothing is new, so once a minute how it is will do\n"); }
            }
        }
    } else v->phase = OVER;
    for (int i = 0; i < DECKS; i++) { usleep(100000); kill(pid[i], SIGTERM); waitpid(pid[i], NULL, 0); }
    if (!ok) { fputs("FAIL: they never had the same\n", stderr); return 1; }
    if (chatty) { fprintf(stderr, "FAIL: %d things were done that nobody needs while nothing happened\n", chatty); return 1; }
    puts("idle decks: OK");
    return 0;
}
