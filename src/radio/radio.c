#include "radio/radio.h"
#include "radio/fetch.h"
#include "app/app_events.h"
#include "app/awake.h"
#include "net/net_hold.h"
#include "net/net_wifi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <string.h>

static const char *TAG = "radio";

#define RING     (512 * 1024)                /* 13 s at 320 kbit/s, 32 s at 128; then the server has to wait */
#define STACK    (12 * 1024)
#define GIVE_UP  (10 * 60 * 1000000ll)       /* a station that has played may be away for so long */

typedef struct { uint32_t tune; uint8_t song; air_fmt_t f; } item_t;                /* in front of a frame, or a song */

static SemaphoreHandle_t s_lock;             /* s_st; and the state with its trouble, when it changes */
static station_t         s_st;
static TaskHandle_t      s_task;
static RingbufHandle_t   s_ring;
static air_t            *s_air;
static atomic_uint       s_tune;             /* goes up with every radio_tune and radio_off: what is of an older one is void */
static atomic_bool       s_on, s_net, s_no_net;
static _Atomic radio_state_t   s_state;
static _Atomic radio_trouble_t s_trouble;
static atomic_uint       s_ahead_us;
static atomic_bool       s_ready;

static void say(uint32_t tune, radio_state_t st, radio_trouble_t t)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);   /* or a radio_off just now would be undone */
    const bool news = tune == s_tune && (s_state != st || s_trouble != t);
    if (news) { s_trouble = t; s_state = st; }
    xSemaphoreGive(s_lock);
    if (news) td_post(TD_EVT_RADIO, NULL, 0);
}

/* ---- what comes in ---- */
#define TITLE_US 2000000ll                   /* no song is that short: titles that come faster wait, and the newest wins */
typedef struct { uint32_t tune; bool heard, waits; int64_t told_at; char last[160]; } take_t;

static bool go_on(void *arg) { return ((take_t *)arg)->tune == s_tune; }

static void add(take_t *t, const item_t *h, const void *data, size_t len, uint32_t us)
{
    void *slot;
    while (xRingbufferSendAcquire(s_ring, &slot, sizeof *h + len, pdMS_TO_TICKS(200)) != pdTRUE) if (!go_on(t)) return;
    memcpy(slot, h, sizeof *h);
    memcpy((uint8_t *)slot + sizeof *h, data, len);
    s_ahead_us += us;                        /* before it can be taken out */
    xRingbufferSendComplete(s_ring, slot);
}

static void tell_title(take_t *t)
{
    t->waits = false;
    t->told_at = esp_timer_get_time();
    const item_t h = { .tune = t->tune, .song = 1 };
    radio_song_t s;
    station_t st;
    radio_station(&st);
    if (!air_song(t->last, s.artist, s.title, sizeof s.title) || !strcasecmp(s.title, st.name)) s = (radio_song_t){ 0 };
    add(t, &h, &s, sizeof s, 0);
}

static void on_frame(void *ctx, const air_fmt_t *f, const uint8_t *data, size_t len)
{
    take_t *t = ctx;
    if (t->waits && esp_timer_get_time() - t->told_at >= TITLE_US) tell_title(t);
    if (!t->heard) {
        t->heard = true;
        ESP_LOGI(TAG, "%s %u kbit/s, %u Hz, %u ch", f->codec == AIR_MP3 ? "MP3" : "AAC", f->kbps, (unsigned)f->rate, f->ch);
    }
    say(t->tune, RADIO_ON, RADIO_FINE);
    const item_t h = { .tune = t->tune, .f = *f };
    add(t, &h, data, len, (uint32_t)((uint64_t)f->samples * 1000000 / f->rate));
}

static void on_title(void *ctx, const char *raw)
{
    take_t *t = ctx;
    if (!strncmp(raw, t->last, sizeof t->last - 1)) return;             /* many repeat it all the time */
    strlcpy(t->last, raw, sizeof t->last);
    if (t->told_at && esp_timer_get_time() - t->told_at < TITLE_US) t->waits = true;      /* on_frame sees to it */
    else tell_title(t);
}

/* ---- the task ---- */
static void on_net(bool available, void *arg)
{
    (void)arg;
    s_net = available;
    s_no_net = !available;
    xTaskNotifyGive(s_task);
}

static void listen_to(uint32_t tune, const char *url, bool home)
{
    static const air_to_t to = { .frame = on_frame, .title = on_title };
    take_t t = { .tune = tune };
    air_to_t mine = to;
    mine.ctx = &t;
    s_net = s_no_net = false;
    net_hold_t *net = net_acquire(on_net, NULL);
    radio_trouble_t gave_up = RADIO_FINE;
    int64_t lost_at = 0;
    for (int fails = 0; go_on(&t);) {
        if (!s_net) {
            const bool none = s_no_net || !net_on() || !net;
            say(tune, t.heard ? RADIO_AGAIN : RADIO_JOINING, none ? RADIO_NO_WIFI : RADIO_FINE);
            if (!t.heard && (!net_on() || !net)) { gave_up = RADIO_NO_WIFI; break; }
            if (lost_at && esp_timer_get_time() - lost_at > GIVE_UP) { gave_up = RADIO_NO_WIFI; break; }
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
            continue;
        }
        say(tune, t.heard ? RADIO_AGAIN : RADIO_TUNING, RADIO_FINE);
        const fetch_t r = fetch(s_air, url, &mine, home, go_on, &t);
        if (r == FETCH_STOPPED || !go_on(&t)) break;
        ESP_LOGW(TAG, "the station is gone: %d, after %u frames", r, (unsigned)s_air->frames);
        const radio_trouble_t why = r == FETCH_REFUSED ? RADIO_REFUSED : r == FETCH_CANT_PLAY ? RADIO_CANT_PLAY : r == FETCH_NO_MEMORY ? RADIO_NO_MEMORY : RADIO_NO_ANSWER;
        if (s_air->frames) { fails = 0; lost_at = esp_timer_get_time(); }
        fails++;
        if (!t.heard ? why != RADIO_NO_ANSWER || fails == 3 : esp_timer_get_time() - lost_at > GIVE_UP) { gave_up = why; break; }
        say(tune, t.heard ? RADIO_AGAIN : RADIO_TUNING, RADIO_FINE);
        for (int s = fails < 5 ? fails * 2 - 1 : 15; s > 0 && go_on(&t); s--) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    }
    net_release(net);
    if (gave_up) say(tune, RADIO_OFF, gave_up);
}

static void radio_task(void *arg)
{
    (void)arg;
    awake_t *up = NULL;
    static char url[AIR_URL];
    for (uint32_t done = 0;;) {
        const uint32_t tune = s_tune;
        if (tune == done || !s_on) { awake_keep(&up, "radio", false); done = tune; ulTaskNotifyTake(pdTRUE, portMAX_DELAY); continue; }
        awake_keep(&up, "radio", true);
        xSemaphoreTake(s_lock, portMAX_DELAY);
        strlcpy(url, s_st.url, sizeof url);
        const bool home = !s_st.id[0];      /* written into the list by hand: it may be one in the house */
        xSemaphoreGive(s_lock);
        if (tune == s_tune) listen_to(tune, url, home);
        done = tune;
    }
}

/* made once, the first time somebody listens, and kept: memory stays in one piece */
static bool ready(void)
{
    if (s_ready) return true;
    if (!s_lock && !(s_lock = xSemaphoreCreateMutex())) return false;
    if (!s_ring) s_ring = xRingbufferCreateWithCaps(RING, RINGBUF_TYPE_NOSPLIT, MALLOC_CAP_SPIRAM);
    if (!s_air) s_air = heap_caps_malloc(sizeof *s_air, MALLOC_CAP_SPIRAM);
    s_ready = s_ring && s_air && xTaskCreatePinnedToCoreWithCaps(radio_task, "radio", STACK, NULL, 6, &s_task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
    return s_ready;
}

/* ---- from the outside ---- */
void radio_tune(const station_t *s)
{
    if (!ready()) { s_trouble = RADIO_NO_MEMORY; s_state = RADIO_OFF; td_post(TD_EVT_RADIO, NULL, 0); return; }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_st = *s;
    s_on = true;
    s_trouble = RADIO_FINE;
    s_state = RADIO_TUNING;
    s_tune++;
    xSemaphoreGive(s_lock);
    td_post(TD_EVT_RADIO, NULL, 0);
    xTaskNotifyGive(s_task);
}

void radio_off(void)
{
    if (!s_ready || !s_on) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_on = false;
    s_tune++;
    const bool was = s_state != RADIO_OFF;   /* off already: it gave up by itself, and why is still to be told */
    if (was) { s_trouble = RADIO_FINE; s_state = RADIO_OFF; }
    xSemaphoreGive(s_lock);
    if (was) td_post(TD_EVT_RADIO, NULL, 0);
    xTaskNotifyGive(s_task);
}

radio_state_t   radio_state(void)   { return s_state; }
radio_trouble_t radio_trouble(void) { return s_trouble; }

void radio_station(station_t *out)
{
    if (!s_lock) { memset(out, 0, sizeof *out); return; }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_st;
    xSemaphoreGive(s_lock);
}

/* ---- for the player ---- */
static uint8_t *s_next;                      /* taken out of the ring already, not used yet */
static size_t   s_next_n;

static void drop(void)
{
    item_t h;
    memcpy(&h, s_next, sizeof h);
    if (!h.song) s_ahead_us -= (uint32_t)((uint64_t)h.f.samples * 1000000 / h.f.rate);
    vRingbufferReturnItem(s_ring, s_next);
    s_next = NULL;
}

static bool look(item_t *h)                  /* at the next one of this station */
{
    if (!s_ready) return false;
    for (;;) {
        if (!s_next && !(s_next = xRingbufferReceive(s_ring, &s_next_n, 0))) return false;
        memcpy(h, s_next, sizeof *h);
        if (h->tune == s_tune) return true;
        drop();
    }
}

uint32_t radio_ahead_ms(void) { item_t h; return look(&h) ? s_ahead_us / 1000 : 0; }

radio_got_t radio_read(uint8_t *buf, size_t cap, size_t *len, air_fmt_t *f, radio_song_t *song)
{
    item_t h;
    if (!look(&h)) return RADIO_NOTHING;
    const size_t n = s_next_n - sizeof h;
    if (h.song) memcpy(song, s_next + sizeof h, sizeof *song);
    else {
        *f = h.f;
        *len = n < cap ? n : cap;
        memcpy(buf, s_next + sizeof h, *len);
    }
    drop();
    return h.song ? RADIO_SONG : RADIO_FRAME;
}
