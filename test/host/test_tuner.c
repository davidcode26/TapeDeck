/* The tuner (radio.c) with a pretend network: stations that answer, refuse, break off and come back, while somebody
 * turns the dial as fast as they can and the player reads. Time runs 100 times as fast. */
#include "radio/radio.h"
#include "radio/fetch.h"
#include "app/app_events.h"
#include "app/awake.h"
#include "net/net_hold.h"
#include "net/net_wifi.h"
#include "fake.h"
#include <stdatomic.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

/* ---- the platform ---- */
static pthread_mutex_t s_nm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  s_nc = PTHREAD_COND_INITIALIZER;
static int s_notes;
void xTaskNotifyGive(TaskHandle_t t) { (void)t; pthread_mutex_lock(&s_nm); s_notes++; pthread_cond_signal(&s_nc); pthread_mutex_unlock(&s_nm); }
uint32_t ulTaskNotifyTake(int clear, TickType_t w)
{
    (void)clear;
    struct timespec t; clock_gettime(CLOCK_REALTIME, &t);
    t.tv_nsec += (w == portMAX_DELAY ? 0 : (long)w * 10000); t.tv_sec += t.tv_nsec / 1000000000; t.tv_nsec %= 1000000000;
    pthread_mutex_lock(&s_nm);
    while (!s_notes) if (w == portMAX_DELAY) pthread_cond_wait(&s_nc, &s_nm); else if (pthread_cond_timedwait(&s_nc, &s_nm, &t)) break;
    const uint32_t n = (uint32_t)s_notes; s_notes = 0;
    pthread_mutex_unlock(&s_nm);
    return n;
}
int64_t esp_timer_get_time(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return ((int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000) * 100; }

struct fake_rb { pthread_mutex_t m; struct { void *p; size_t n; bool full; } it[512]; unsigned in, out; size_t used, cap; };
RingbufHandle_t xRingbufferCreateWithCaps(size_t n, int type, int caps) { (void)type; (void)caps; RingbufHandle_t r = calloc(1, sizeof *r); pthread_mutex_init(&r->m, NULL); r->cap = n; return r; }
int xRingbufferSendAcquire(RingbufHandle_t r, void **p, size_t n, TickType_t w)
{
    for (TickType_t t = 0; t <= w; t += 50) {
        pthread_mutex_lock(&r->m);
        const bool ok = r->in - r->out < 512 && r->used + n <= r->cap;
        if (ok) { *p = malloc(n); r->it[r->in % 512].p = *p; r->it[r->in % 512].n = n; r->it[r->in++ % 512].full = false; r->used += n; }
        pthread_mutex_unlock(&r->m);
        if (ok) return pdTRUE;
        usleep(500);
    }
    return 0;
}
int xRingbufferSendComplete(RingbufHandle_t r, void *p) { pthread_mutex_lock(&r->m); for (unsigned i = r->out; i != r->in; i++) if (r->it[i % 512].p == p) r->it[i % 512].full = true; pthread_mutex_unlock(&r->m); return pdTRUE; }
static int s_out;                              /* taken and not given back: one at most */
void *xRingbufferReceive(RingbufHandle_t r, size_t *n, TickType_t w)
{
    (void)w; void *p = NULL;
    pthread_mutex_lock(&r->m);
    CHECK(!s_out);
    if (r->out != r->in && r->it[r->out % 512].full) { p = r->it[r->out % 512].p; *n = r->it[r->out % 512].n; s_out = 1; }
    pthread_mutex_unlock(&r->m);
    return p;
}
void vRingbufferReturnItem(RingbufHandle_t r, void *p) { pthread_mutex_lock(&r->m); CHECK(s_out && r->it[r->out % 512].p == p); r->used -= r->it[r->out % 512].n; r->out++; s_out = 0; pthread_mutex_unlock(&r->m); free(p); }
size_t xRingbufferGetCurFreeSize(RingbufHandle_t r) { return r->cap - r->used; }

/* ---- the network ---- */
static atomic_bool s_wifi = true, s_joined = true;
static atomic_int  s_news, s_fetches;
bool net_on(void) { return s_wifi; }
void net_holds_changed(void) { atomic_fetch_add(&s_news, 1); }
static void *wifi(void *a) { (void)a; for (int seen = -1;;) { const int n = s_news; if (n != seen) { seen = n; const net_wanted_t w = net_wanted(); if (w.need) net_tell(w, s_wifi && s_joined ? NET_YES : NET_NO); } usleep(200); } }
static atomic_int s_events;
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { (void)d; (void)n; CHECK(id == TD_EVT_RADIO); s_events++; return ESP_OK; }

/* "good7": plays for ever; "cut7": 300 frames at a time; "no": no answer; "gone": refused; "odd": can't be played */
fetch_t fetch(air_t *a, const char *url, const air_to_t *to, bool home, bool (*go_on)(void *), void *arg)
{
    s_fetches++;
    CHECK(home);                                       /* these have no id: written by hand */
    a->frames = 0;
    usleep((useconds_t)(rand() % 300));
    if (!go_on(arg)) return FETCH_STOPPED;
    if (!strcmp(url, "no")) return FETCH_NO_ANSWER;
    if (!strcmp(url, "gone")) return FETCH_REFUSED;
    if (!strcmp(url, "odd")) return FETCH_CANT_PLAY;
    const bool cut = !strncmp(url, "cut", 3);
    const uint8_t tag = (uint8_t)atoi(url + (cut ? 3 : 4));
    const air_fmt_t f = { .codec = AIR_MP3, .ch = 2, .samples = 1152, .kbps = 128, .rate = 44100 };
    static uint8_t fr[418];
    for (int i = 0; !cut || i < 300; i++) {
        if (!go_on(arg)) return FETCH_STOPPED;
        if (i % 100 == 0) { char t[40]; snprintf(t, sizeof t, "Artist %d - Song %d", tag, i / 100 % 5); to->title(to->ctx, t); to->title(to->ctx, t); }
        memset(fr, tag, 417);
        a->frames++;
        to->frame(to->ctx, &f, fr, 417);
        if (i % 16 == 0) usleep(100);
    }
    return FETCH_OK;
}

/* ---- the player ---- */
static atomic_int s_ahead;                             /* only the player may ask for it */
static atomic_int s_now, s_got, s_songs, s_wrong;       /* the tag that is tuned in, 0: none or changing */
static atomic_bool s_stop, s_hold;
static void *player(void *x)
{
    (void)x;
    static uint8_t b[2048]; size_t n; air_fmt_t f; radio_song_t s;
    while (!s_stop) {
        if (s_hold) { usleep(200); continue; }
        const int was = s_now;
        const radio_got_t g = radio_read(b, sizeof b, &n, &f, &s);
        const uint32_t ahead = radio_ahead_ms();
        CHECK(ahead < 60000); s_ahead = (int)ahead;
        const bool same = was && was == s_now;
        if (g == RADIO_FRAME) { CHECK(n == 417 && f.rate == 44100); s_got++; if (same && b[0] != was) s_wrong++; }
        else if (g == RADIO_SONG) { int k = 0; s_songs++; if (same && (sscanf(s.artist, "Artist %d", &k) != 1 || k != was)) s_wrong++; }
        else usleep(100);
    }
    return NULL;
}

static bool until(bool (*f)(void)) { for (int i = 0; i < 20000; i++) { if (f()) return true; usleep(200); } return false; }
static bool is_on(void)    { return radio_state() == RADIO_ON; }
static bool is_off(void)   { return radio_state() == RADIO_OFF; }
static bool again(void)    { return radio_state() == RADIO_AGAIN; }
static bool joining(void)  { return radio_state() == RADIO_JOINING; }
static bool let_go(void)   { return !awake_held() && !net_wanted().need; }
static bool frames(void)   { return s_got > 1000; }
static void tune(const char *url) { station_t s = { 0 }; snprintf(s.name, sizeof s.name, "S %s", url); snprintf(s.url, sizeof s.url, "%s", url); s_now = 0; radio_tune(&s); s_now = !strncmp(url, "good", 4) ? atoi(url + 4) : !strncmp(url, "cut", 3) ? atoi(url + 3) : 0; }
static void off(void) { s_now = 0; radio_off(); }

int main(void)
{
    pthread_t w, p;
    CHECK(radio_state() == RADIO_OFF && !radio_ahead_ms()); radio_off();
    pthread_create(&w, NULL, wifi, NULL); pthread_create(&p, NULL, player, NULL);
    tune("good7"); CHECK(until(is_on) && until(frames) && awake_held() && net_wanted().need && s_songs >= 1 && s_songs < 60);
    /* nobody takes anything: the ring fills and the station has to wait; what is ahead is counted right */
    s_hold = true; usleep(300000); s_hold = false;
    off(); CHECK(is_off() && !radio_trouble() && until(let_go)); usleep(20000); CHECK(is_off() && !s_ahead);
    /* it gives up, says why, and that is still there when the player has switched it off */
    static const struct { const char *url; radio_trouble_t t; int tries; } bad[] = { { "no", RADIO_NO_ANSWER, 3 }, { "gone", RADIO_REFUSED, 1 }, { "odd", RADIO_CANT_PLAY, 1 } };
    for (int i = 0; i < 3; i++) { s_fetches = 0; tune(bad[i].url); CHECK(until(is_off) && radio_trouble() == bad[i].t && s_fetches == bad[i].tries); off(); CHECK(radio_trouble() == bad[i].t && until(let_go)); }
    /* it breaks off, and comes back by itself */
    s_got = 0; tune("cut9"); CHECK(until(is_on) && until(again) && until(is_on) && until(frames)); off(); CHECK(until(let_go));
    /* the Wi-Fi: switched off; out of reach for a while; gone while it plays */
    s_wifi = false; tune("good3"); CHECK(until(is_off) && radio_trouble() == RADIO_NO_WIFI); s_wifi = true;
    s_joined = false; tune("good3"); CHECK(until(joining)); usleep(20000); CHECK(joining()); s_joined = true; s_news++; CHECK(until(is_on)); off(); CHECK(until(let_go));
    /* the dial, turned as fast as it goes */
    static const char *const any[] = { "good1", "good2", "cut3", "good4", "gone", "no", "cut5", "odd" };
    for (int i = 0; i < 3000; i++) {
        if (rand() % 4) tune(any[rand() % 8]); else { off(); CHECK(is_off()); }
        if (rand() % 3 == 0) usleep((useconds_t)(rand() % 3000));
    }
    tune("good6"); s_got = 0; CHECK(until(is_on) && until(frames)); off(); CHECK(is_off() && until(let_go));
    usleep(20000); CHECK(is_off() && !s_ahead && !s_wrong);
    s_stop = true; pthread_join(p, NULL);
    fprintf(stderr, "test_tuner OK: %d changes of state\n", (int)s_events);
    return 0;
}
