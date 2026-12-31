#include "radio/radio.h"
#include "app/psram.h"
#include "radio/fetch.h"
#include "musicweb/hls.h"
#include "radio/far.h"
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
#include <stdlib.h>
#include <string.h>

static const char *TAG = "radio";

#define RING     (512 * 1024)                /* 13 s at 320 kbit/s, 32 s at 128, 2.7 s of FLAC and WAV; then the server has to wait */
#define STACK    (16 * 1024)
#define GIVE_UP  (10 * 60 * 1000000ll)       /* a station that has played may be away for so long */

#define GIVE_UP_SONG (60 * 1000000ll)

enum { IS_FRAME, IS_TITLE, IS_TRIM, IS_END, IS_INFO };
typedef struct { uint32_t tune; uint8_t is; air_fmt_t f; uint32_t end; } item_t;    /* in front of what it is. end: see mr_byte, of the next frame */
typedef struct { uint32_t skip; uint64_t total; } trim_t;

static SemaphoreHandle_t s_lock;             /* s_st; and the state with its trouble, when it changes */
static station_t         s_st IN_PSRAM;
static radio_file_t      s_file;             /* the song to play, or to go on with */
static bool              s_is_file, s_more;  /* more: s_file is a new one, after the one that is done */
static TaskHandle_t      s_task;
static RingbufHandle_t   s_ring;
static air_t            *s_air;
static uint8_t          *s_buf;              /* a frame of a song's file. Made the first time there is one */
static atomic_uint       s_tune;             /* goes up with every radio_tune and radio_off: what is of an older one is void */
static atomic_bool       s_on, s_net, s_no_net;
static _Atomic radio_state_t   s_state;
static _Atomic radio_trouble_t s_trouble;
static atomic_uint       s_ahead_us, s_ahead_n;          /* what waits in the ring; n: bytes */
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
    int      fails;                          /* in a row, */
    int64_t  lost_at;                        /* since then */
    radio_trouble_t gave_up;
    uint64_t us, have_us;                    /* one the server makes an MP3 of: where it is, and up to where we have it */
    bool     begun;
} take_t;

static bool go_on(void *arg) { return ((take_t *)arg)->tune == s_tune; }

static bool add(take_t *t, const item_t *h, const void *data, size_t len, uint32_t us)
{
    void *slot;
    while (xRingbufferSendAcquire(s_ring, &slot, sizeof *h + len, pdMS_TO_TICKS(200)) != pdTRUE) if (!go_on(t)) return false;
    memcpy(slot, h, sizeof *h);
    memcpy((uint8_t *)slot + sizeof *h, data, len);
    s_ahead_n += (unsigned)(sizeof *h + len);
    s_ahead_us += us;                        /* before it can be taken out */
    xRingbufferSendComplete(s_ring, slot);
    return true;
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
    t->us += us;
    if (t->us <= t->have_us) return;                                         /* it begins at the beginning again */
    t->have_us = t->us;
    if (!t->begun) {
        t->begun = true;
        if (f->codec == AIR_MP3 && words(t, f, data, len)) return;
    }
    t->heard = true;
    say(t->tune, RADIO_ON, RADIO_FINE);
    const item_t h = { .tune = t->tune, .f = *f };
    add(t, &h, data, len, us);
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

/* ---- a station that is cut in pieces (musicweb/hls.h) ---- */
#define LIST_MAX (256 * 1024)                /* some name every piece of the last hours */
typedef struct {
    air_t        a;                          /* takes the frames out of what the pieces hold; s_air fetches those */
    hls_un_t     un;
    hls_piece_t  piece;
    hls_info_t   info;
    char         list[AIR_HOP], to[AIR_HOP]; /* the address of the playlist; "": to be found */
    uint64_t     next;                       /* the piece to come, */
    bool         begun, bad;                 /* if any was taken */
    char        *text;
    size_t       n, got;
} cut_t;

static void on_cut_text(void *ctx, const uint8_t *d, size_t n)
{
    cut_t *c = ctx;
    if (n > LIST_MAX - 1 - c->n) { c->bad = true; return; }
    memcpy(c->text + c->n, d, n);
    c->n += n;
}
static void on_cut_sound(void *ctx, const uint8_t *d, size_t n) { cut_t *c = ctx; if (air_feed(&c->a, d, n) != AIR_OK) c->bad = true; }
static void on_cut_piece(void *ctx, const uint8_t *d, size_t n)
{
    cut_t *c = ctx;
    c->got += n;
    if (!c->bad && !hls_un_feed(&c->un, d, n, on_cut_sound, c)) c->bad = true;
}

static cut_t *cut_new(take_t *t)
{
    cut_t *c = heap_caps_calloc(1, sizeof *c, MALLOC_CAP_SPIRAM);
    if (!c) return NULL;
    if (!(c->text = heap_caps_malloc(LIST_MAX, MALLOC_CAP_SPIRAM))) { heap_caps_free(c); return NULL; }
    const air_to_t to = { .ctx = t, .frame = on_frame, .title = on_title };
    air_begin(&c->a, "", &to);
    c->a.in_body = true;                     /* only the sound comes in here */
    return c;
}
static void cut_free(cut_t *c) { if (c) heap_caps_free(c->text); heap_caps_free(c); }

/* The playlist as it is now, in c->text; of a list of lists the best one, which it is from then on */
static fetch_t cut_list(cut_t *c, take_t *t, const char *url, bool home)
{
    if (!c->list[0]) strlcpy(c->list, url, sizeof c->list);
    for (int i = 0; i < 3; i++) {
        const air_to_t to = { .ctx = c, .body = on_cut_text, .file = true };
        c->n = 0;
        c->bad = false;
        const fetch_t r = fetch(s_air, c->list, &to, home, go_on, t);
        if (r != FETCH_OK) return r;
        c->text[c->n] = 0;
        if (c->bad) return FETCH_CANT_PLAY;
        const char *at = s_air->url;         /* it may have been sent on */
        if (!hls_variant(c->text, c->to, sizeof c->to)) return hls_info(c->text, &c->info) ? FETCH_OK : FETCH_CANT_PLAY;
        if (!hls_join(c->list, sizeof c->list, at, c->to)) return FETCH_CANT_PLAY;
    }
    return FETCH_CANT_PLAY;
}

/* Until nobody wants it any more, or it is gone: the caller begins again then, and it goes on where it was */
static fetch_t listen_cut(cut_t *c, take_t *t, const char *url, bool home)
{
    int64_t new_at = esp_timer_get_time();
    c->list[0] = 0;
    for (int missing = 0;;) {
        fetch_t r = cut_list(c, t, url, home);
        if (r != FETCH_OK) return r;
        const uint64_t end = c->info.first + c->info.n;
        if (!c->info.n) { if (c->info.ended) return FETCH_NO_ANSWER; }
        else if (!c->begun || c->next < c->info.first || c->next > end + 3) c->next = hls_begin_at(c->text, &c->info);      /* also after a long gap, and when it counts anew */
        c->begun |= c->info.n > 0;
        static char base[AIR_HOP] IN_PSRAM;  /* s_air is used for the pieces */
        strlcpy(base, s_air->url, sizeof base);
        for (; c->next < end; c->next++) {
            if (!hls_piece(c->text, c->next, &c->piece) || !hls_join(c->to, sizeof c->to, base, c->piece.url)) return FETCH_CANT_PLAY;
            if (c->piece.title[0]) on_title(t, c->piece.title);
            const air_to_t to = { .ctx = c, .body = on_cut_piece, .file = true };
            const uint32_t had = c->a.frames;
            c->got = 0;
            c->bad = false;
            hls_un_begin(&c->un);
            r = fetch(s_air, c->to, &to, home, go_on, t);
            if (r == FETCH_STOPPED) return r;
            if (c->bad) return FETCH_CANT_PLAY;
            if (r != FETCH_OK && (c->got || r != FETCH_REFUSED || ++missing > 3)) { if (c->got) c->next++; return r == FETCH_CANT_PLAY ? r : FETCH_NO_ANSWER; }
            if (r == FETCH_OK) missing = 0;
            if (c->a.frames != had) new_at = esp_timer_get_time();
        }
        if (c->info.ended || esp_timer_get_time() - new_at > 3000ll * c->info.target_ms + 10000000) return FETCH_NO_ANSWER;
        for (uint32_t ms = c->info.target_ms / 2; ms && go_on(t);) { const uint32_t k = ms < 500 ? ms : 500; ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(k)); ms -= k; }
        if (!go_on(t)) return FETCH_STOPPED;
    }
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
    cut_t *cut = NULL;                       /* it is one of those */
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
        fetch_t r = FETCH_CANT_PLAY;
        if (!cut) {
            r = fetch(s_air, url, &mine, home, go_on, &t);
            if (r == FETCH_CANT_PLAY && s_air->hls && !(cut = cut_new(&t))) r = FETCH_NO_MEMORY;
        }
        const uint32_t before = cut ? cut->a.frames : 0;
        if (cut) r = listen_cut(cut, &t, url, home);
        const uint32_t frames = cut ? cut->a.frames - before : s_air->frames;
        if (r == FETCH_STOPPED || !go_on(&t)) break;
        ESP_LOGW(TAG, "the station is gone: %d, after %u frames", r, (unsigned)frames);
        const radio_trouble_t why = r == FETCH_REFUSED ? RADIO_REFUSED : r == FETCH_CANT_PLAY ? RADIO_CANT_PLAY : r == FETCH_NO_MEMORY ? RADIO_NO_MEMORY : RADIO_NO_ANSWER;
        if (frames) { fails = 0; lost_at = esp_timer_get_time(); }
        fails++;
        if (!t.heard ? why != RADIO_NO_ANSWER || fails == 3 : esp_timer_get_time() - lost_at > GIVE_UP) { gave_up = why; break; }
        say(tune, t.heard ? RADIO_AGAIN : RADIO_TUNING, RADIO_FINE);
        for (int s = fails < 5 ? fails * 2 - 1 : 15; s > 0 && go_on(&t); s--) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    }
    cut_free(cut);
    net_release(net);
    if (gave_up) say(tune, RADIO_OFF, gave_up);
}

/* false: there is no network, or nobody wants it any more */
static bool reach_net(take_t *t)
{
    while (go_on(t) && !s_net) {
        const bool none = s_no_net || !net_on();
        say(t->tune, t->heard ? RADIO_AGAIN : RADIO_JOINING, none ? RADIO_NO_WIFI : RADIO_FINE);
        if (!net_on() || esp_timer_get_time() - t->lost_at > GIVE_UP_SONG) { t->gave_up = RADIO_NO_WIFI; return false; }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    }
    if (!go_on(t)) return false;
    say(t->tune, t->heard ? RADIO_AGAIN : RADIO_TUNING, RADIO_FINE);
    return true;
}

static radio_trouble_t trouble_of(fetch_t r)
{
    return r == FETCH_REFUSED ? RADIO_REFUSED : r == FETCH_CANT_PLAY ? RADIO_CANT_PLAY : r == FETCH_NO_MEMORY ? RADIO_NO_MEMORY : RADIO_NO_ANSWER;
}

/* A song broke off, or there is no answer: waits a while. false: that's enough. news: some of it had come */
static bool again_song(void *arg, fetch_t r, bool news)
{
    take_t *t = arg;
    ESP_LOGW(TAG, "the song broke off: %d", r);
    if (news) { t->fails = 0; t->lost_at = esp_timer_get_time(); }
    t->fails++;
    if (r != FETCH_NO_ANSWER || (!t->heard && t->fails == 3) || esp_timer_get_time() - t->lost_at > GIVE_UP_SONG) { t->gave_up = trouble_of(r); return false; }
    sv_song_lost();                          /* its number in the house may be another one now */
    say(t->tune, t->heard ? RADIO_AGAIN : RADIO_TUNING, RADIO_FINE);
    for (int s = t->fails < 5 ? t->fails * 2 - 1 : 10; s > 0 && go_on(t); s--) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    return reach_net(t);
}

/* What the player has to know before the first frame. Vorbis' headers are the reader's, which may be gone by then */
static bool tell_info(take_t *t, const radio_info_t *is)
{
    const media_info_t *mi = &is->mi;
    const uint32_t a = mi->vorbis_len[0], b = mi->vorbis_len[1];
    radio_info_t *i = heap_caps_malloc(sizeof *i + a + b, MALLOC_CAP_SPIRAM);
    if (!i) return false;
    *i = *is;
    if (a) memcpy(i->vorbis, mi->vorbis[0], a);
    if (b) memcpy(i->vorbis + a, mi->vorbis[1], b);
    i->mi.vorbis[0] = i->vorbis;
    i->mi.vorbis[1] = i->vorbis + a;
    const item_t h = { .tune = t->tune, .is = IS_INFO };
    if (!add(t, &h, &i, sizeof i, 0)) { heap_caps_free(i); return false; }
    return true;
}

/* The file itself, read here (far.c) and handed out frame by frame. CANT_PLAY, REFUSED: not like that */
static fetch_t file_song(take_t *t, const radio_file_t *f)
{
    static radio_info_t is IN_PSRAM;
    media_info_t *const mi = &is.mi;
    const far_ask_t ask = { .id = f->id, .size = f->size, .go_on = go_on, .again = again_song, .arg = t };
    if (!s_buf) s_buf = heap_caps_malloc(MEDIA_FRAME_MAX, MALLOC_CAP_SPIRAM);
    bf_t *b = s_buf ? far_open(s_air, &ask) : NULL;
    if (!b) return FETCH_NO_MEMORY;
    far_patient(f->fmt == MF_MP3);           /* the others are had sooner as an MP3 of the server's */
    media_reader_t *r = mr_open_from(b, f->fmt, mi);
    bool ok = r && !far_trouble() && media_playable(mi) && (!f->from_ms || !mr_go_on(r, f->at, f->from_ms)) && !far_trouble();
    if (ok) {
        ESP_LOGI(TAG, "format %d as it is, %u Hz, %u ch, %u kbit/s", mi->fmt, (unsigned)mi->sample_rate, mi->channels, mi->kbps);
        is.raw = mr_raw_samples(r);
        is.exact = mr_pos_exact(r);
        is.at_ms = mr_pos_ms(r);
        is.from_ms = f->from_ms;
    }
    size_t len;
    uint32_t samples;
    while (ok && go_on(t) && mr_read(r, s_buf, MEDIA_FRAME_MAX, &len, &samples) == 1) {
        if (len > MEDIA_FRAME_MAX) continue;
        if (!t->heard && !tell_info(t, &is)) break;          /* only now: without a frame it may still come as an MP3. */
        far_patient(true);                                   /* From here on it is this one, however long it takes */
        t->heard = true;
        say(t->tune, RADIO_ON, RADIO_FINE);
        const item_t h = { .tune = t->tune, .f = { .codec = AIR_NONE, .ch = mi->channels, .samples = (uint16_t)samples, .rate = mi->sample_rate }, .end = mr_byte(r) };
        add(t, &h, s_buf, len, (uint32_t)((uint64_t)samples * 1000000 / mi->sample_rate));
    }
    const fetch_t why = !go_on(t) ? FETCH_STOPPED : far_trouble() ? far_trouble() : t->heard ? FETCH_OK : FETCH_CANT_PLAY;
    mr_close(r);
    return why;
}

/* An MP3 the server makes of it while it sends it */
static fetch_t made_song(take_t *t, const radio_file_t *f)
{
    static char url[AIR_URL] IN_PSRAM;
    const air_to_t to = { .ctx = t, .frame = on_song_frame, .title = on_no_title, .song = true };
    t->have_us = f->from_ms * 1000ull;
    t->begun = f->from_ms > 0;
    for (;;) {
        /* that has no bytes to ask for; if it can't begin at a time either, we wait until it has come so far */
        const uint32_t from_s = sv_can_start_at() ? (uint32_t)(t->have_us / 1000000) : 0;
        const uint64_t had = t->have_us;
        t->us = from_s * 1000000ull;
        s_air->frames = 0;
        fetch_t r = sv_song_url(url, sizeof url, f->id, false, from_s, go_on, t);
        if (r == FETCH_OK) r = fetch(s_air, url, &to, true, go_on, t);
        if (r == FETCH_STOPPED || !go_on(t)) return FETCH_STOPPED;
        if (r == FETCH_OK && s_air->frames) return FETCH_OK;
        if (r == FETCH_OK) r = FETCH_REFUSED;          /* without any sound: a few words instead of the song, which is how a Subsonic server says that it has it no longer */
        if (!again_song(t, r, t->have_us > had)) return r;
    }
}

/* One song, whole. false: it can't be had, or nobody wants it any more */
static bool get_song(uint32_t tune, const radio_file_t *f)
{
    take_t t = { .tune = tune, .lost_at = esp_timer_get_time() };
    fetch_t r = FETCH_NO_ANSWER;
    if (reach_net(&t)) {
        r = f->fmt == MF_UNKNOWN ? FETCH_CANT_PLAY : file_song(&t, f);
        if (!t.heard && (r == FETCH_CANT_PLAY || r == FETCH_REFUSED)) r = made_song(&t, f);
    }
    if (r == FETCH_OK) return true;
    if (r != FETCH_STOPPED && go_on(&t)) say(tune, RADIO_OFF, t.gave_up ? t.gave_up : trouble_of(r));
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
    static char url[AIR_URL] IN_PSRAM;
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
static uint32_t s_read_to;
static radio_info_t *s_info;                 /* of the song that is being read */

static void drop(void)
{
    item_t h;
    memcpy(&h, s_next, sizeof h);
    s_ahead_n -= (unsigned)s_next_n;
    if (h.is == IS_INFO) {                   /* the one before isn't needed any more, or this one never was */
        radio_info_t *i;
        memcpy(&i, s_next + sizeof h, sizeof i);
        if (h.tune == s_tune) { radio_info_t *was = s_info; s_info = i; i = was; }
        heap_caps_free(i);
    }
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
const radio_info_t *radio_info(void) { return s_info; }
uint32_t radio_at(void)       { return s_read_to; }
bool     radio_any(void)      { item_t h; return look(&h); }
uint32_t radio_ahead_ms(void) { item_t h; return look(&h) ? s_ahead_us / 1000 : 0; }
bool     radio_enough(uint32_t ms) { return radio_ahead_ms() >= ms || (radio_any() && s_ahead_n > RING / 4 * 3); }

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
    return h.is == IS_TITLE ? RADIO_SONG : h.is == IS_TRIM ? RADIO_TRIM : h.is == IS_INFO ? RADIO_INFO : h.is == IS_END ? RADIO_END : RADIO_FRAME;
}
