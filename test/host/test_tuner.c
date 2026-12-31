/* The tuner (radio.c) with a pretend network: stations that answer, refuse, break off and come back, while somebody
 * turns the dial as fast as they can and the player reads. Time runs 100 times as fast. */
#include "radio/radio.h"
#include "radio/fetch.h"
#include "server/server.h"
#include "app/app_events.h"
#include "app/awake.h"
#include "netkit/net_hold.h"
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

/* ---- the music server: songs of 1000 frames; the number of a frame is in it. raw: the file, in bytes; else frames as they are made ---- */
#define FRAMES 1000
#define FSIZE  417
static atomic_int  s_cut_at, s_no_ranges, s_offsets, s_info, s_not_there, s_lost, s_from_seen, s_no_length;
bool sv_can_start_at(void) { return s_offsets; }
void sv_song_lost(void) { s_lost++; }
fetch_t sv_song_url(char *out, size_t cap, const char *song, bool raw, uint32_t from_s, bool (*go_on)(void *), void *arg)
{ CHECK(go_on(arg) || true); CHECK(!raw || !from_s); if (s_not_there) return FETCH_NO_ANSWER; if (!strcmp(song, "flac")) return FETCH_CANT_PLAY; snprintf(out, cap, "song %s %d %u", song, raw, (unsigned)from_s); return FETCH_OK; }

static void info_frame(uint8_t *fr)            /* as LAME writes it: 576 samples in front, 1000 behind, and 999 frames after this one */
{
    memset(fr, 0, FSIZE); memcpy(fr, "\xFF\xFB\x90\x00", 4); memcpy(fr + 36, "Info\0\0\0\x01", 8); fr[46] = 999 >> 8; fr[47] = 999 & 255; memcpy(fr + 48, "LAME3.100", 9);
    const uint32_t g = 576u << 12 | 1000; fr[69] = (uint8_t)(g >> 16); fr[70] = (uint8_t)(g >> 8); fr[71] = (uint8_t)g;
}
static void frame_of(uint8_t *fr, int i, int tag)
{
    memset(fr, 0, FSIZE); memcpy(fr, "\xFF\xFB\x90\x00", 4);
    if (!i && s_info) info_frame(fr);
    fr[200] = (uint8_t)(i >> 8); fr[201] = (uint8_t)i; fr[202] = (uint8_t)tag;
}

struct fetching { air_t *a; int tag, left; bool words; uint64_t at; bool (*go_on)(void *); void *arg; };
static atomic_int s_calls, s_open;
fetch_t fetch_begin(fetching_t **out, air_t *a, const char *url, const air_to_t *to, bool home, bool (*go_on)(void *), void *arg)
{
    char id[80]; int raw; CHECK(sscanf(url, "song %79s %d", id, &raw) == 2 && raw && home && to->file && to->body && !s_open);
    *out = NULL; s_calls++;
    if (!strcmp(id, "gone")) return FETCH_REFUSED;
    if (!go_on(arg)) return FETCH_STOPPED;
    a->to = *to; a->passed = 0;
    fetching_t *f = calloc(1, sizeof *f); CHECK(f);
    *f = (fetching_t){ .a = a, .tag = atoi(id), .words = !strcmp(id, "words"), .left = atomic_exchange(&s_cut_at, 0), .go_on = go_on, .arg = arg };
    a->partial = to->from && !s_no_ranges;
    f->at = a->partial ? to->from : 0;
    CHECK(f->at < FRAMES * FSIZE);
    a->length = s_no_length ? UINT64_MAX : (f->words ? 300 : FRAMES * FSIZE) - f->at;
    s_open++; *out = f;
    return FETCH_OK;
}
bool fetch_more(fetching_t *f)
{
    if (!f->go_on(f->arg)) return false;
    uint8_t b[4 * FSIZE]; size_t n = 0;
    while (n < 1100 && f->at < (f->words ? 300 : FRAMES * FSIZE)) {
        if (f->words) { b[n++] = "no such song"[f->at++ % 12]; continue; }
        const int i = (int)(f->at / FSIZE); const size_t in = f->at % FSIZE, k = FSIZE - in;
        if (f->left && !--f->left) break;
        uint8_t fr[FSIZE]; frame_of(fr, i, f->tag); memcpy(b + n, fr + in, k); n += k; f->at += k;
    }
    f->a->passed += n;
    if (n) f->a->to.body(f->a->to.ctx, b, n);
    return n > 0;
}
void fetch_end(fetching_t *f) { if (f) { s_open--; free(f); } }

static fetch_t song(air_t *a, const char *url, const air_to_t *to, bool (*go_on)(void *), void *arg)
{
    char id[80]; int raw; unsigned from_s; CHECK(sscanf(url, "song %79s %d %u", id, &raw, &from_s) == 3 && to->song);
    if (!strcmp(id, "gone")) return FETCH_REFUSED;
    if (!strcmp(id, "words")) return FETCH_OK;             /* an error, and not one frame */
    const air_fmt_t f = { .codec = AIR_MP3, .ch = 2, .samples = 1152, .kbps = 128, .rate = 44100 };
    CHECK(!raw && !to->from);
    int i = from_s ? (int)(from_s * 44100ull / 1152) : 0;
    s_from_seen = i;
    int left = s_cut_at; if (left) s_cut_at = 0;
    for (; i < FRAMES; i++) {
        uint8_t fr[FSIZE]; memset(fr, 0, sizeof fr);
        if (!go_on(arg)) return FETCH_STOPPED;
        if (left && !--left) return FETCH_NO_ANSWER;
        frame_of(fr, i, atoi(id));
        a->at = (uint64_t)i * FSIZE; a->frames++;
        to->frame(to->ctx, &f, fr, FSIZE);
    }
    return FETCH_OK;
}

/* "http://h/pieces255": a station cut in pieces of 3 s. Its list names a list, that the five newest; of 9 pieces one isn't there, of 11 one breaks off */
static atomic_int s_lists, s_masters, s_bad_pieces, s_quiet;
static fetch_t pieces(air_t *a, const char *url, const air_to_t *to, bool (*go_on)(void *), void *arg)
{
    snprintf(a->url, sizeof a->url, "%s", url);
    if (to->frame) { a->hls = true; return FETCH_CANT_PLAY; }
    CHECK(to->body && to->file);
    char b[2000]; int n = 0;
    if (strstr(url, "/pieces")) { s_masters++; n = snprintf(b, sizeof b, "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=128000,CODECS=\"mp4a.40.2\"\nlive/list.m3u8\n"); }
    else if (strstr(url, "/live/list.m3u8")) {
        static int64_t t0; if (!t0) t0 = esp_timer_get_time();
        const int first = 100 + (s_quiet ? 0 : (int)((esp_timer_get_time() - t0) / 3000000));
        s_lists++;
        n = snprintf(b, sizeof b, "#EXTM3U\n#EXT-X-TARGETDURATION:3\n#EXT-X-MEDIA-SEQUENCE:%d\n", first);
        for (int i = 0; i < 5; i++) n += snprintf(b + n, sizeof b - (size_t)n, "#EXTINF:3.0,Artist 255 - Song %d length=\"00:03:00\"\n../p%d.mp3\n", (first + i) / 8 % 5, first + i);
    }
    if (n) { to->body(to->ctx, (const uint8_t *)b, (size_t)n); return FETCH_OK; }
    int no; CHECK(sscanf(url, "http://h/p%d.mp3", &no) == 1);
    if (s_bad_pieces && no % 9 == 0) return FETCH_REFUSED;
    for (int i = 0; i < 115; i++) {
        uint8_t fr[418] = { 0xFF, 0xFB, 0x90, 0 };
        if (!go_on(arg)) return FETCH_STOPPED;
        if (s_bad_pieces && no % 11 == 0 && i == 60) return FETCH_NO_ANSWER;
        const uint32_t id = (uint32_t)no * 115 + (uint32_t)i; memcpy(fr + 100, &id, 4);
        to->body(to->ctx, fr, 200); to->body(to->ctx, fr + 200, 217);
    }
    return FETCH_OK;
}

/* "good7": plays for ever; "cut7": 300 frames at a time; "no": no answer; "gone": refused; "odd": can't be played */
fetch_t fetch(air_t *a, const char *url, const air_to_t *to, bool home, bool (*go_on)(void *), void *arg)
{
    s_fetches++;
    a->frames = 0;
    if (!strncmp(url, "song ", 5)) return song(a, url, to, go_on, arg);
    CHECK(home);
    if (strstr(url, "//h/")) return pieces(a, url, to, go_on, arg);
                                                       /* these have no id: written by hand */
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
        if (i % 100 == 0) { char t[64]; snprintf(t, sizeof t, "Artist %d - Song %d length=\"00:03:00\"", tag, i / 100 % 5); to->title(to->ctx, t); to->title(to->ctx, t); }
        memset(fr, tag, 417);
        a->frames++;
        to->frame(to->ctx, &f, fr, 417);
        if (i % 16 == 0) usleep(100);
    }
    return FETCH_OK;
}

/* ---- the player ---- */
static atomic_int s_ahead;                             /* only the player may ask for it */
static atomic_int s_halfway, s_timed;                   /* songs without their length, as they were on already; and with it */
static atomic_int s_now, s_got, s_songs, s_wrong;       /* the tag that is tuned in, 0: none or changing */
static atomic_bool s_stop, s_hold;
static atomic_uint s_piece; static atomic_int s_gaps, s_twice;      /* the last frame of a piece, and what was wrong with its number */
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
        if (g == RADIO_FRAME) { CHECK(n == 417 && f.rate == 44100); s_got++; if (same && b[0] != was) s_wrong++;
            if (b[0] == 0xFF) { uint32_t id; memcpy(&id, b + 100, 4); if (s_piece && id <= s_piece) s_twice++; else if (s_piece && id != s_piece + 1) s_gaps++; s_piece = id; } }
        else if (g == RADIO_SONG) { int k = 0, no = -1; s_songs++; sscanf(s.title, "Song %d", &no); CHECK(s.ms == 180000 || (!s.ms && (!no || strstr(s.artist, "255")))); if (!s.ms) s_halfway++; else s_timed++; if (same && (sscanf(s.artist, "Artist %d", &k) != 1 || k != was)) s_wrong++; }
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
static void tune(const char *url) { station_t s = { 0 }; snprintf(s.name, sizeof s.name, "S %s", url); snprintf(s.url, sizeof s.url, "%s", url); s_now = 0; radio_tune(&s); s_now = !strncmp(url, "good", 4) ? atoi(url + 4) : !strncmp(url, "cut", 3) ? atoi(url + 3) : strstr(url, "pieces255") ? 255 : 0; }
static void off(void) { s_now = 0; radio_off(); }

/* what comes out until the end of a song: the first frame, how many, and that none is missing */
static int s_first, s_count; static uint32_t s_skip; static uint64_t s_total, s_byte, s_raw; static int s_infos;
static bool song_out(int tag, int most)
{
    static uint8_t b[2048]; size_t n; air_fmt_t f; radio_song_t none;
    s_first = -1; s_count = 0; s_skip = 0; s_total = 0;
    for (int idle = 0; idle < 40000;) {
        const bool any = radio_any();
        const radio_got_t g = radio_read(b, sizeof b, &n, &f, &none);
        if (g == RADIO_NOTHING) { if (radio_state() == RADIO_OFF && !radio_any()) return false; idle++; usleep(100); continue; }
        CHECK(any || g); idle = 0;
        if (g == RADIO_END) return true;
        if (g == RADIO_TRIM) { CHECK(!s_count); radio_trim(&s_skip, &s_total); continue; }
        if (g == RADIO_INFO) { const radio_info_t *is = radio_info(); CHECK(!s_count && is->mi.fmt == MF_MP3 && is->mi.sample_rate == 44100); s_skip = is->mi.pre_skip; s_total = is->mi.total_samples; s_raw = is->raw; s_infos++; continue; }
        CHECK(g == RADIO_FRAME && n == FSIZE && b[202] == tag);
        const int i = b[200] << 8 | b[201];
        if (s_first < 0) s_first = i;
        if (s_offsets && i == s_first + s_count - 1) s_count--;         /* a second needn't begin with a frame */
        CHECK(i == s_first + s_count);
        s_byte = radio_at();
        if (++s_count == most) return true;
    }
    CHECK(!"it never ended"); return false;
}
static radio_file_t file(int tag, bool raw, uint32_t from_ms, uint64_t at) { radio_file_t f = { .fmt = raw ? MF_MP3 : MF_UNKNOWN, .size = FRAMES * FSIZE, .from_ms = from_ms, .at = (uint32_t)at }; snprintf(f.id, sizeof f.id, "%d", tag); return f; }
static bool done(void) { return radio_state() == RADIO_DONE; }
static bool follow(int tag) { const radio_file_t f = file(tag, true, 0, 0); return radio_follow(&f); }

static void songs(void)
{
    radio_file_t f = file(5, true, 0, 0);
    CHECK(!radio_follow(&f));                                           /* there is nothing to follow */
    /* one after the other, none missing, the end between them */
    radio_play(&f); CHECK(radio_is_song() && song_out(5, 0) && !s_first && s_count == FRAMES && s_byte == FRAMES * FSIZE && until(done));
    CHECK(follow(6) && !follow(7)); CHECK(song_out(6, 0) && s_count == FRAMES && until(done) && follow(7) && song_out(7, 100) && awake_held());
    /* another one instead: nothing of the old one comes out any more */
    f = file(8, true, 0, 0); radio_play(&f); CHECK(song_out(8, 0) && !s_first && s_count == FRAMES);
    /* the encoder's own frame isn't sound, but says how much of the rest is */
    s_info = 1;
    for (int raw = 0; raw < 2; raw++) { f = file(9, raw, 0, 0); radio_play(&f); CHECK(song_out(9, 0) && s_first == 1 && s_count == FRAMES - 1 && s_skip == 576 + 529 && s_total == 999 * 1152 - 1576); }
    f = file(9, true, 5000, 0); radio_play(&f); CHECK(song_out(9, 0) && s_first > 180 && s_first < 200 && s_raw == (uint64_t)(s_first - 1) * 1152); s_info = 0;
    /* it breaks off, several times: on from there, whether the server can do that or not */
    for (int k = 0; k < 8; k++) {
        s_no_ranges = k & 1; s_offsets = (k & 2) != 0; const bool raw = k & 4;
        s_infos = 0; s_cut_at = 700; f = file(3, raw, 0, 0); radio_play(&f); CHECK(song_out(3, 300)); s_cut_at = 600; CHECK(!s_first && s_infos == raw); const int n = s_count; CHECK(song_out(3, 0) && s_first == n && s_count == FRAMES - n);
        /* from the middle: to the frame if the byte is known, else about there */
        f = file(3, raw, 10000, raw ? 400 * FSIZE : 0); radio_play(&f); CHECK(song_out(3, 0) && s_count == FRAMES - s_first && s_first >= (raw ? 400 : 382) && s_first <= (raw ? 400 : 384));
        if (!raw) CHECK((s_from_seen > 300) == (s_offsets == 1));       /* asked for from there, if it can */
    }
    s_no_ranges = s_offsets = 0;
    f = file(3, true, 10000, 0); radio_play(&f); CHECK(song_out(3, 0) && s_first >= 372 && s_first <= 374 && s_count == FRAMES - s_first);      /* a few frames early, for the decoder */
    f.size = 0; s_infos = 0; radio_play(&f); CHECK(song_out(3, 0) && s_first >= 372 && s_infos == 1);
    s_no_length = 1; f = file(3, true, 0, 0); radio_play(&f); CHECK(song_out(3, 0) && s_count == FRAMES && s_infos == 2);      /* the answer doesn't say how long it is: the server's list does */
    f.size = 0; radio_play(&f); CHECK(song_out(3, 0) && s_count == FRAMES && s_infos == 2); s_no_length = 0;                   /* nor does that: it is made as it is sent, so as an MP3 */
    /* not what it was said to be: the server makes an MP3 of it */
    f = file(3, true, 0, 0); f.fmt = MF_FLAC; radio_play(&f); CHECK(song_out(3, 0) && !s_first && s_count == FRAMES && s_infos == 2 && until(done));
    /* it can't be had; also when it was to follow: what is there of the one before still plays */
    static const char *const bad[] = { "gone", "words", "flac" };
    for (int k = 0; k < 3; k++) {
        f = file(1, true, 0, 0); snprintf(f.id, sizeof f.id, "%s", bad[k]); radio_play(&f); CHECK(!song_out(1, 0) && radio_trouble() == (k == 2 ? RADIO_CANT_PLAY : RADIO_REFUSED));
        const radio_file_t no = f; f = file(2, true, 0, 0); radio_play(&f); CHECK(song_out(2, FRAMES - 100) && until(done) && radio_follow(&no) && until(is_off));
        CHECK(radio_any() && song_out(2, 0) && s_count == 100 && !radio_any() && radio_trouble()); radio_off(); CHECK(until(let_go));
    }
    s_not_there = 1; s_lost = 0; f = file(4, true, 0, 0); radio_play(&f); CHECK(!song_out(4, 0) && radio_trouble() == RADIO_NO_ANSWER && s_lost); s_not_there = 0;
    s_wifi = false; radio_play(&f); CHECK(!song_out(4, 0) && radio_trouble() == RADIO_NO_WIFI); s_wifi = true;
    /* as fast as somebody can press keys, songs and stations */
    for (int i = 0; i < 2000; i++) {
        const int k = rand() % 6;
        if (k == 0) radio_off(); else if (k == 1) tune("good2"); else if (k == 2) follow(1 + rand() % 9); else { f = file(1 + rand() % 9, rand() & 1, rand() % 3 ? 0 : 5000, 0); radio_play(&f); }
        if (k > 2 && rand() % 3) CHECK(song_out(atoi(f.id), 1 + rand() % 1200));
    }
    f = file(9, true, 0, 0); radio_play(&f); CHECK(song_out(9, 0) && s_count == FRAMES); radio_off(); CHECK(is_off() && until(let_go) && !radio_any() && !s_open);
}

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
    /* cut in pieces: each once and in order; with pieces missing there are gaps, and none comes twice; with no new ones it is lost, and is there again */
    s_got = 0; tune("http://h/pieces255"); CHECK(until(is_on) && until(frames)); s_got = 0; CHECK(until(frames) && !s_gaps && !s_twice && s_masters == 1 && s_lists > 2);
    s_bad_pieces = 1; for (int i = 0; i < 4; i++) { s_got = 0; CHECK(until(frames)); } CHECK(s_gaps && !s_twice); s_bad_pieces = 0;
    s_quiet = 1; CHECK(until(again)); s_quiet = 0; s_piece = 0; CHECK(until(is_on)); off(); CHECK(until(let_go)); s_piece = 0;
    /* the Wi-Fi: switched off; out of reach for a while; gone while it plays */
    s_wifi = false; tune("good3"); CHECK(until(is_off) && radio_trouble() == RADIO_NO_WIFI); s_wifi = true;
    s_joined = false; tune("good3"); CHECK(until(joining)); usleep(20000); CHECK(joining()); s_joined = true; s_news++; CHECK(until(is_on)); off(); CHECK(until(let_go));
    /* the dial, turned as fast as it goes */
    static const char *const any[] = { "good1", "good2", "cut3", "good4", "gone", "no", "cut5", "odd", "http://h/pieces255" };
    for (int i = 0; i < 3000; i++) {
        if (rand() % 4) tune(any[rand() % 9]); else { off(); CHECK(is_off()); }
        if (rand() % 3 == 0) usleep((useconds_t)(rand() % 3000));
    }
    tune("good6"); s_got = 0; CHECK(until(is_on) && until(frames)); off(); CHECK(is_off() && until(let_go));
    usleep(20000); CHECK(is_off() && !s_ahead && !s_wrong);
    s_stop = true; pthread_join(p, NULL);
    songs();
    fprintf(stderr, "test_tuner OK: %d changes of state\n", (int)s_events);
    return 0;
}
