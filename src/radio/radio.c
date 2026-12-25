#include "radio/radio.h"
#include "radio/fetch.h"
#include "app/app_events.h"
#include "app/awake.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include "server/server.h"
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

#define GIVE_UP_SONG (60 * 1000000ll)

enum { IS_FRAME, IS_TITLE, IS_TRIM, IS_END };
typedef struct { uint32_t tune; uint8_t is; air_fmt_t f; uint64_t end; } item_t;    /* in front of what it is. end: where in the file the next frame is */
typedef struct { uint32_t skip; uint64_t total; } trim_t;

static SemaphoreHandle_t s_lock;             /* s_st; and the state with its trouble, when it changes */
static station_t         s_st;
static radio_file_t      s_file;             /* the song to play, or to go on with */
static bool              s_is_file, s_more;  /* more: s_file is a new one, after the one that is done */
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
typedef struct {
    uint32_t tune;
    bool     heard, waits;
    int64_t  told_at;
    char     last[600];                  /* the length comes last, after a long address */
    /* a song's */
    uint64_t at;                             /* raw: the next frame begins here, or after */
    uint64_t us, have_us;                    /* else: where the server is, and up to where we have it */
    bool     raw, begun;
} take_t;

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
    const bool first = !t->told_at;          /* it was on already, who knows since when */
    t->waits = false;
    t->told_at = esp_timer_get_time();
    const item_t h = { .tune = t->tune, .is = IS_TITLE };
    radio_song_t s;
    station_t st;
    radio_station(&st);
    if (!air_song(t->last, s.artist, s.title, sizeof s.title) || !strcasecmp(s.title, st.name)) s = (radio_song_t){ 0 };
    else s.ms = first ? 0 : air_song_ms(t->last);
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

/* ---- a song of the server ---- */
/* An encoder's first frame is silence, with words about the others in it. The song without what it added: no gap between two */
static bool words(take_t *t, const air_fmt_t *f, const uint8_t *d, size_t len)
{
    const bool mpeg1 = (d[1] >> 3 & 3) == 3, mono = d[3] >> 6 == 3;
    const size_t x = 4 + (mpeg1 ? (mono ? 17 : 32) : mono ? 9 : 17);
    if (len < x + 8 || (memcmp(d + x, "Xing", 4) && memcmp(d + x, "Info", 4))) return false;
    const uint8_t k = d[x + 7];
    const size_t q = x + 8 + (k & 1 ? 4 : 0) + (k & 2 ? 4 : 0) + (k & 4 ? 100 : 0) + (k & 8 ? 4 : 0);
    if (!(k & 1) || q + 24 > len || (memcmp(d + q, "LAME", 4) && memcmp(d + q, "Lavc", 4) && memcmp(d + q, "Lavf", 4))) return true;
    const uint64_t all = (uint64_t)((uint32_t)d[x + 8] << 24 | (uint32_t)d[x + 9] << 16 | (uint32_t)d[x + 10] << 8 | d[x + 11]) * f->samples;
    const uint32_t g = (uint32_t)d[q + 21] << 16 | (uint32_t)d[q + 22] << 8 | d[q + 23], delay = g >> 12, pad = g & 0xFFF;
    if (all <= delay + pad) return true;
    const item_t h = { .tune = t->tune, .is = IS_TRIM };
    const trim_t r = { delay + 529, all - delay - pad };                    /* 529: every MP3 decoder's own (as in audiofiles/mp3_file.c) */
    add(t, &h, &r, sizeof r, 0);
    return true;
}

static void on_song_frame(void *ctx, const air_fmt_t *f, const uint8_t *data, size_t len)
{
    take_t *t = ctx;
    const uint32_t us = (uint32_t)((uint64_t)f->samples * 1000000 / f->rate);
    const uint64_t end = s_air->at + len;
    if (t->raw) { if (s_air->at < t->at) return; }                           /* it begins at the beginning again */
    else { t->us += us; if (t->us <= t->have_us) return; t->have_us = t->us; }
    if (!t->begun) {
        t->begun = true;
        if (f->codec == AIR_MP3 && words(t, f, data, len)) { t->at = end; return; }
    }
    t->heard = true;
    say(t->tune, RADIO_ON, RADIO_FINE);
    const item_t h = { .tune = t->tune, .f = *f, .end = t->raw ? end : 0 };
    add(t, &h, data, len, us);
    t->at = end;
}
static void on_no_title(void *ctx, const char *raw) { (void)ctx; (void)raw; }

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

/* One song, whole. false: it can't be had, or nobody wants it any more */
static bool get_song(uint32_t tune, const radio_file_t *f)
{
    static char url[AIR_URL];
    take_t t = { .tune = tune, .raw = f->raw, .at = f->at, .have_us = f->from_ms * 1000ull, .begun = f->from_ms > 0 };
    if (f->raw && !t.at && f->from_ms) { if (f->ms && f->size) t.at = f->size * f->from_ms / f->ms; else t.raw = false; }      /* false: count from the beginning */
    radio_trouble_t gave_up = RADIO_FINE;
    int64_t lost_at = esp_timer_get_time();
    for (int fails = 0; go_on(&t);) {
        if (!s_net) {
            const bool none = s_no_net || !net_on();
            say(tune, t.heard ? RADIO_AGAIN : RADIO_JOINING, none ? RADIO_NO_WIFI : RADIO_FINE);
            if (!net_on() || esp_timer_get_time() - lost_at > GIVE_UP_SONG) { gave_up = RADIO_NO_WIFI; break; }
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
            continue;
        }
        say(tune, t.heard ? RADIO_AGAIN : RADIO_TUNING, RADIO_FINE);
        /* what the server makes of a song has no bytes to ask for; if it can't begin at a time either, we wait until it has come so far */
        const uint32_t from_s = !f->raw && sv_can_start_at() ? (uint32_t)(t.have_us / 1000000) : 0;
        const air_to_t to = { .ctx = &t, .frame = on_song_frame, .title = on_no_title, .song = true, .from = t.raw ? t.at : 0 };
        const uint64_t had = t.raw ? t.at : t.have_us;
        t.us = from_s * 1000000ull;
        fetch_t r = FETCH_NO_ANSWER;
        s_air->frames = 0;
        if ((r = sv_song_url(url, sizeof url, f->id, f->raw, from_s, go_on, &t)) == FETCH_OK) r = fetch(s_air, url, &to, true, go_on, &t);
        if (r == FETCH_STOPPED || !go_on(&t)) return false;
        if (r == FETCH_OK && s_air->frames) return true;
        /* OK without any sound: a few words instead of the song, which is how a Subsonic server says that it has it no longer */
        const radio_trouble_t why = r == FETCH_REFUSED || r == FETCH_OK ? RADIO_REFUSED : r == FETCH_CANT_PLAY ? RADIO_CANT_PLAY : r == FETCH_NO_MEMORY ? RADIO_NO_MEMORY : RADIO_NO_ANSWER;
        ESP_LOGW(TAG, "the song broke off: %d, after %u frames", r, (unsigned)s_air->frames);
        if ((t.raw ? t.at : t.have_us) > had) { fails = 0; lost_at = esp_timer_get_time(); }
        fails++;
        if (why != RADIO_NO_ANSWER || (!t.heard && fails == 3) || esp_timer_get_time() - lost_at > GIVE_UP_SONG) { gave_up = why; break; }
        sv_song_lost();                      /* its number in the house may be another one now */
        say(tune, t.heard ? RADIO_AGAIN : RADIO_TUNING, RADIO_FINE);
        for (int s = fails < 5 ? fails * 2 - 1 : 10; s > 0 && go_on(&t); s--) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    }
    if (gave_up) say(tune, RADIO_OFF, gave_up);
    return false;
}

static void get_songs(uint32_t tune)
{
    static radio_file_t f;
    take_t t = { .tune = tune };
    s_net = s_no_net = false;
    net_hold_t *net = net_acquire(on_net, NULL);
    if (!net) say(tune, RADIO_OFF, RADIO_NO_MEMORY);
    while (net && go_on(&t)) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        f = s_file;
        s_more = false;
        xSemaphoreGive(s_lock);
        if (!go_on(&t) || !get_song(tune, &f)) break;
        const item_t h = { .tune = tune, .is = IS_END };
        add(&t, &h, "", 0, 0);
        say(tune, RADIO_DONE, RADIO_FINE);
        for (bool more = false; go_on(&t) && !more;) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            more = s_more;
            xSemaphoreGive(s_lock);
            if (!more) ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        }
    }
    net_release(net);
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
        const bool home = !s_st.id[0], song = s_is_file;     /* home: written into the list by hand, it may be one in the house */
        xSemaphoreGive(s_lock);
        if (tune == s_tune) { if (song) get_songs(tune); else listen_to(tune, url, home); }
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
static void begin(const station_t *s, const radio_file_t *f)
{
    if (!ready()) { s_trouble = RADIO_NO_MEMORY; s_state = RADIO_OFF; td_post(TD_EVT_RADIO, NULL, 0); return; }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s) s_st = *s;
    if (f) s_file = *f;
    s_is_file = f;
    s_more = false;
    s_on = true;
    s_trouble = RADIO_FINE;
    s_state = RADIO_TUNING;
    s_tune++;
    xSemaphoreGive(s_lock);
    td_post(TD_EVT_RADIO, NULL, 0);
    xTaskNotifyGive(s_task);
}

void radio_tune(const station_t *s)     { begin(s, NULL); }
void radio_play(const radio_file_t *f)  { begin(NULL, f); }

bool radio_follow(const radio_file_t *f)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool ok = s_on && s_is_file && !s_more && s_state == RADIO_DONE;
    if (ok) { s_file = *f; s_more = true; s_state = RADIO_TUNING; }
    xSemaphoreGive(s_lock);
    if (ok) xTaskNotifyGive(s_task);
    return ok;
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
bool radio_is_song(void)
{
    if (!s_lock) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool is = s_is_file;
    xSemaphoreGive(s_lock);
    return is;
}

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
static trim_t   s_trim;
static uint64_t s_read_to;

static void drop(void)
{
    item_t h;
    memcpy(&h, s_next, sizeof h);
    if (h.is == IS_FRAME) s_ahead_us -= (uint32_t)((uint64_t)h.f.samples * 1000000 / h.f.rate);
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

void     radio_trim(uint32_t *skip, uint64_t *total) { *skip = s_trim.skip; *total = s_trim.total; }
uint64_t radio_at(void)       { return s_read_to; }
bool     radio_any(void)      { item_t h; return look(&h); }
uint32_t radio_ahead_ms(void) { item_t h; return look(&h) ? s_ahead_us / 1000 : 0; }

radio_got_t radio_read(uint8_t *buf, size_t cap, size_t *len, air_fmt_t *f, radio_song_t *song)
{
    item_t h;
    if (!look(&h)) return RADIO_NOTHING;
    const size_t n = s_next_n - sizeof h;
    if (h.is == IS_TITLE) memcpy(song, s_next + sizeof h, sizeof *song);
    else if (h.is == IS_TRIM) memcpy(&s_trim, s_next + sizeof h, sizeof s_trim);
    else if (h.is == IS_FRAME) {
        s_read_to = h.end;
        *f = h.f;
        *len = n < cap ? n : cap;
        memcpy(buf, s_next + sizeof h, *len);
    }
    drop();
    return h.is == IS_TITLE ? RADIO_SONG : h.is == IS_TRIM ? RADIO_TRIM : h.is == IS_END ? RADIO_END : RADIO_FRAME;
}
