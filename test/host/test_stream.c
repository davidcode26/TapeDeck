/* A music server's songs as they are: the player, the tuner, the reader and the network code, all real, and a pretend server that sends the
 * files of test_player.c by HTTP. It breaks off, is slow, can't begin in the middle, or makes an MP3 of everything. In real time. */
#define STREAMS
#define main player_main
#include "test_player.c"
#undef main
#include "app/awake.h"
#include "audiofiles/flac_file.h"
#include "esp_crt_bundle.h"
#include "esp_tls.h"
#include "net/net_wifi.h"
#include "netkit/net_hold.h"
#include "radio/far.h"
#include "server/server.h"
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>

/* ---- the platform ---- */
static pthread_mutex_t s_nm = PTHREAD_MUTEX_INITIALIZER;
static int s_notes;
void xTaskNotifyGive(TaskHandle_t t) { (void)t; pthread_mutex_lock(&s_nm); s_notes++; pthread_mutex_unlock(&s_nm); }
uint32_t ulTaskNotifyTake(int clear, TickType_t w)
{
    (void)clear;
    for (TickType_t t = 0;; t++) {
        pthread_mutex_lock(&s_nm); const int n = s_notes; s_notes = 0; pthread_mutex_unlock(&s_nm);
        if (n || t >= w) return (uint32_t)n;
        usleep(1000);
    }
}
#define ITEMS 32768
struct fake_rb { pthread_mutex_t m; struct { void *p; size_t n; bool full; } it[ITEMS]; unsigned in, out; size_t used, cap; };
RingbufHandle_t xRingbufferCreateWithCaps(size_t n, int type, int caps) { (void)type; (void)caps; RingbufHandle_t r = calloc(1, sizeof *r); pthread_mutex_init(&r->m, NULL); r->cap = n; return r; }
int xRingbufferSendAcquire(RingbufHandle_t r, void **p, size_t n, TickType_t w)
{
    CHECK(n < r->cap / 2 - 8);
    for (TickType_t t = 0; t <= w; t++) {
        pthread_mutex_lock(&r->m);
        const bool ok = r->in - r->out < ITEMS && r->used + ((n + 15) & ~7u) <= r->cap;
        if (ok) { *p = malloc(n); r->it[r->in % ITEMS].p = *p; r->it[r->in % ITEMS].n = n; r->it[r->in++ % ITEMS].full = false; r->used += (n + 15) & ~7u; }
        pthread_mutex_unlock(&r->m);
        if (ok) return pdTRUE;
        usleep(1000);
    }
    return 0;
}
int xRingbufferSendComplete(RingbufHandle_t r, void *p) { pthread_mutex_lock(&r->m); CHECK(r->it[(r->in - 1) % ITEMS].p == p); r->it[(r->in - 1) % ITEMS].full = true; pthread_mutex_unlock(&r->m); return pdTRUE; }
void *xRingbufferReceive(RingbufHandle_t r, size_t *n, TickType_t w)
{
    CHECK(!w); void *p = NULL;
    pthread_mutex_lock(&r->m);
    if (r->out != r->in && r->it[r->out % ITEMS].full) { p = r->it[r->out % ITEMS].p; *n = r->it[r->out % ITEMS].n; }
    pthread_mutex_unlock(&r->m);
    return p;
}
void vRingbufferReturnItem(RingbufHandle_t r, void *p) { pthread_mutex_lock(&r->m); CHECK(r->it[r->out % ITEMS].p == p); r->used -= (r->it[r->out++ % ITEMS].n + 15) & ~7u; pthread_mutex_unlock(&r->m); free(p); }

bool net_on(void) { return true; }
net_hold_t *net_acquire(net_cb_t cb, void *arg) { cb(true, arg); return (net_hold_t *)&s_nm; }
void net_release(net_hold_t *h) { (void)h; }
void awake_keep(awake_t **h, const char *name, bool on) { (void)h; (void)name; (void)on; }

/* ---- the server ---- */
static _Atomic bool s_no_ranges, s_no_raw, s_away, s_silent;
static _Atomic int  s_cut, s_rate;                    /* it breaks off after so many bytes, once; bytes a second, 0: all at once */
static _Atomic int  s_raws, s_mp3s, s_open;           /* what it was asked for */
bool sv_can_start_at(void) { return false; }
void sv_song_lost(void) { }
fetch_t sv_song_url(char *out, size_t cap, const char *song, bool raw, uint32_t from_s, bool (*go_on)(void *), void *arg)
{ (void)from_s; if (!go_on(arg)) return FETCH_STOPPED; CHECK((size_t)snprintf(out, cap, "http://server.local:4533/%s/%s", raw ? "raw" : "mp3", song) < cap); return FETCH_OK; }

static char s_dir[300];
static struct { FILE *f; char head[300]; size_t head_n, given; uint64_t left; int cut; int64_t t0; } s_c;       /* one connection at a time */
esp_err_t esp_crt_bundle_attach(void *c) { (void)c; return 0; }
esp_tls_t *esp_tls_init(void) { CHECK(!s_open++); return calloc(1, sizeof(esp_tls_t)); }
int esp_tls_conn_destroy(esp_tls_t *t) { s_open--; if (s_c.f) fclose(s_c.f); s_c.f = NULL; free(t); return 0; }
int esp_tls_conn_new_async(const char *h, int n, int port, const esp_tls_cfg_t *c, esp_tls_t *t) { (void)h; (void)n; (void)t; CHECK(c->is_plain_tcp && port == 4533); return s_away ? -1 : 1; }
esp_err_t esp_tls_get_conn_sockfd(esp_tls_t *t, int *fd) { (void)t; *fd = 3; return 0; }
ssize_t esp_tls_get_bytes_avail(esp_tls_t *t) { (void)t; return 0; }
int fake_getsockopt(int fd, int level, int what, void *v, socklen_t *n) { (void)fd; (void)level; (void)what; (void)n; *(int *)v = 0; return 0; }      /* the call is taken */
int fake_getpeername(int fd, struct sockaddr *a, socklen_t *n) { (void)fd; (void)n; a->sa_family = AF_INET; ((struct sockaddr_in *)(void *)a)->sin_addr.s_addr = htonl(0xC0A80105); return 0; }
static size_t may(void)                                /* so much has arrived */
{
    if (s_silent) return 0;
    if (s_c.given < s_c.head_n || !s_rate) return 4096;
    const int64_t all = (esp_timer_get_time() - s_c.t0) * s_rate / 1000000 - (int64_t)(s_c.given - s_c.head_n);
    return all > 0 ? (size_t)all : 0;
}
int fake_select(int n, fd_set *r, fd_set *w, fd_set *e, struct timeval *tv)
{
    (void)n; (void)r; (void)e;
    if (w) return 1;
    for (int i = 0; i < tv->tv_usec / 5000; i++) { if (may()) return 1; usleep(5000); }
    return 0;
}
ssize_t esp_tls_conn_write(esp_tls_t *t, const void *p, size_t n)
{
    (void)t;
    char q[700], what[4], song[100], path[420]; unsigned long long from = 0;
    CHECK(n < sizeof q); memcpy(q, p, n); q[n] = 0;
    CHECK(sscanf(q, "GET /%3[a-z0-9]/%99s HTTP/1.1", what, song) == 2);
    const bool raw = !strcmp(what, "raw"); if (raw) s_raws++; else s_mp3s++;
    const char *range = strstr(q, "Range: bytes=");
    if (range && !s_no_ranges && raw) CHECK(sscanf(range, "Range: bytes=%llu-", &from) == 1 && from);
    snprintf(path, sizeof path, "%s/%s", s_dir, raw ? song : "2.mp3");
    s_c.given = 0; s_c.cut = s_cut; s_cut = 0; s_c.left = 0; s_c.t0 = esp_timer_get_time();
    s_c.f = raw && s_no_raw ? NULL : fopen(path, "rb");
    if (!s_c.f) { s_c.head_n = (size_t)snprintf(s_c.head, sizeof s_c.head, "HTTP/1.1 %s\r\n\r\n", s_no_raw ? "403 Forbidden" : "404 Not Found"); return (ssize_t)n; }
    fseek(s_c.f, 0, SEEK_END); const uint64_t size = (uint64_t)ftell(s_c.f); CHECK(from < size); fseek(s_c.f, (long)from, SEEK_SET);
    s_c.left = size - from;
    if (!raw) s_c.head_n = (size_t)snprintf(s_c.head, sizeof s_c.head, "HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\n\r\n");
    else if (from) s_c.head_n = (size_t)snprintf(s_c.head, sizeof s_c.head, "HTTP/1.1 206 Partial Content\r\nContent-Length: %llu\r\nContent-Range: bytes %llu-%llu/%llu\r\n\r\n", (unsigned long long)s_c.left, from, (unsigned long long)size - 1, (unsigned long long)size);
    else s_c.head_n = (size_t)snprintf(s_c.head, sizeof s_c.head, "HTTP/1.1 200 OK\r\nContent-Length: %llu\r\n\r\n", (unsigned long long)size);
    return (ssize_t)n;
}
ssize_t esp_tls_conn_read(esp_tls_t *t, void *p, size_t n)
{
    (void)t;
    if (s_c.given < s_c.head_n) { const size_t k = s_c.head_n - s_c.given; CHECK(k <= n); memcpy(p, s_c.head + s_c.given, k); s_c.given += k; return (ssize_t)k; }
    size_t k = may(); if (k > n) k = n; if (k > s_c.left) k = (size_t)s_c.left;
    if (s_c.cut && (s_c.cut -= (int)k) <= 0) { s_c.left = 0; return 0; }
    k = s_c.f && k ? fread(p, 1, k, s_c.f) : 0; s_c.left -= k; s_c.given += k;
    return (ssize_t)k;
}

/* ---- the reader: the same frames as from the file itself, wherever it begins, whatever happens to the connection ---- */
static bool yes(void *a) { (void)a; return true; }
static bool once_more(void *a, fetch_t why, bool news) { (void)a; CHECK(why == FETCH_NO_ANSWER && news); return true; }
static media_reader_t *far(const char *name, media_fmt_t fmt, media_info_t *mi, bool patient)
{
    static air_t air;
    bf_t *b = far_open(&air, &(far_ask_t){ .id = name, .go_on = yes, .again = once_more }); CHECK(b && bf_far(b));
    far_patient(patient);
    return mr_open_from(b, fmt, mi);
}
static void same(const char *name)
{
    static uint8_t x[MEDIA_FRAME_MAX], y[MEDIA_FRAME_MAX];
    media_info_t a, b; char path[420]; snprintf(path, sizeof path, "%s/%s", s_dir, name);
    media_reader_t *here = mr_open(path, &a); CHECK(here);
    s_raws = 0;
    media_reader_t *there = far(name, media_fmt_from_path(path), &b, false); CHECK(there);
    const int opened = s_raws; int most = 0, frames = 0;
    CHECK(a.fmt == b.fmt && a.total_samples == b.total_samples && a.channels == b.channels && a.streams == b.streams && a.coupled == b.coupled && !strcmp(a.title, b.title) && a.from == b.from && a.pre_skip == b.pre_skip);
    for (int k = 0; k < 14; k++) {
        s_raws = 0;
        if (k) { const uint32_t ms = k == 13 ? 0 : (uint32_t)(rand() % (int)a.duration_ms); CHECK(!mr_seek_ms(here, ms) && !mr_seek_ms(there, ms)); if (s_raws > most) most = s_raws; }
        CHECK(mr_raw_samples(here) == mr_raw_samples(there));
        if (k & 1) s_cut = 1 + rand() % 200000;
        for (int i = 0; k == 13 || i < 300; i++) {
            size_t n = 0, m = 0; uint32_t s = 0, t = 0; const int rx = mr_read(here, x, sizeof x, &n, &s), ry = mr_read(there, y, sizeof y, &m, &t);
            CHECK(rx == ry); if (rx != 1) break;
            CHECK(n == m && s == t && !memcmp(x, y, n)); frames++;
        }
        CHECK(!far_trouble()); s_cut = 0;
    }
    printf("  %s: %d frames; %d connections to open it, %d at most to jump\n", name, frames, opened, most);
    CHECK(opened <= 3 && most <= 8);
    mr_close(here); mr_close(there); CHECK(!s_open);
}

/* An Ogg file with two stereo streams in a packet, longer than the writer's own test makes it, and of very different sizes in its two halves */
static void page(FILE *f, uint64_t gran, int no, int flags, const uint8_t *p, size_t n)
{
    uint8_t h[27 + 255] = "OggS"; h[5] = (uint8_t)flags; for (int i = 0; i < 8; i++) h[6 + i] = (uint8_t)(gran >> 8 * i);
    h[18] = (uint8_t)no; h[19] = (uint8_t)(no >> 8); size_t k = 0, left = n; for (; left >= 255; left -= 255) h[27 + k++] = 255; h[27 + k++] = (uint8_t)left; h[26] = (uint8_t)k;
    CHECK(fwrite(h, 27 + k, 1, f) == 1 && fwrite(p, n, 1, f) == 1);
}
static void four(const char *path)
{
    FILE *f = fopen(path, "wb"); CHECK(f);
    static const uint8_t head[] = { 'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, 4, 56, 1, 0x80, 0xBB, 0, 0, 0, 0, 255, 2, 2, 0, 1, 2, 3 };
    static const char tags[] = "OpusTags\4\0\0\0test\2\0\0\0\13\0\0\0TITLE=Voice\22\0\0\0TAPEDECK_FROM=live";
    page(f, 0, 0, 2, head, sizeof head); page(f, 0, 1, 0, (const uint8_t *)tags, sizeof tags - 1);
    for (int i = 0; i < 15000; i++) { uint8_t p[600]; const size_t n = i < 7500 ? 60 : 550; for (size_t k = 0; k < n; k++) p[k] = (uint8_t)(i * 31 + (int)k); p[0] = 0xFC; page(f, (uint64_t)(i + 1) * 960, i + 2, i == 14999 ? 4 : 0, p, n); }
    fclose(f);
}

/* ---- the player ---- */
static void begin(uint32_t song, uint32_t ms)
{
    media_info_t mi; mr_close(mr_open(s_path[song], &mi)); s_skip = mi.pre_skip;
    uint32_t *ids = malloc(sizeof *ids); ids[0] = song;
    forget(); s_fresh = true; s_song = LIB_NONE; s_raws = s_mp3s = 0; s_cant = 0;
    CHECK(player_play_list_at(ids, 1, LIB_NONE, false, ms) == ESP_OK); SOON(s_song == song);
}
static void stop(void) { player_stop(); SOON(s_state == TD_PLAY_STOPPED); for (int i = 0; i < 3000 && s_open; i++) usleep(1000); CHECK(!s_open); }
/* what has been heard so far goes up evenly from that time: nothing is missing, there twice or silent. Leaves out the last bit */
static double even(double from_ms, double off)
{
    pthread_mutex_lock(&s_m);
    CHECK(s_n > 9000);
    double first = 0; int bad = 0; size_t at = 0;
    for (size_t i = s_n / 2; i < s_n; i++) first += (s_out[i] * 2.0 - i / 48.0) / (double)(s_n - s_n / 2);
    for (size_t i = 200; i < s_n; i++) if (fabs(s_out[i] * 2.0 - (first + i / 48.0)) > (i < 4800 ? 30 : 18) && !bad++) at = i;      /* from 44.1 kHz there is some ripple, and more after so sudden a start; a frame is 20 ms or more */
    if (bad || fabs(first - from_ms) > off) fprintf(stderr, "begins at %.0f ms, not %.0f; %d of %zu samples are wrong, first %zu: %d\n", first, from_ms, bad, s_n, at, s_out[at]);
    CHECK(!bad && fabs(first - from_ms) <= off);
    const double to = first + (double)s_n / 48;
    pthread_mutex_unlock(&s_m);
    return to;
}

static void plays(uint32_t song, const char *what)
{
    begin(song, 0); SOON(enough(24000)); even(0, 2); CHECK(s_state == TD_PLAY_PLAYING && !player_can_wind());
    const int asked = s_raws; CHECK(!s_mp3s);
    begin(song, 30000); SOON(enough(24000)); even(30000, song == MP3 || song == AAC ? 30 : song == OPUS ? 10 : 2); CHECK(!s_mp3s);      /* our Opus files begin 6.5 ms late, on the card too */
    /* paused, the connection is let go; then on from there */
    player_pause(true); SOON(s_state == TD_PLAY_PAUSED); SOON(!s_open); const double at = even(30000, 30); usleep(100000);
    forget(); player_pause(false); SOON(enough(24000)); even(at, 60); CHECK(!s_mp3s && s_state == TD_PLAY_PLAYING);
    player_prev(); SOON(player_position_ms() < 2000); forget(); SOON(enough(9600)); even(player_position_ms() - 200, 250);
    stop();
    printf("  %s: %d connections to play it\n", what, asked);
}

static void mp3_instead(uint32_t song, uint32_t ms, const char *why)
{
    const int skip = s_skip;
    begin(song, ms); s_skip = 0; SOON(enough(24000)); even(ms, 60); CHECK(s_mp3s && s_state == TD_PLAY_PLAYING && !s_cant);
    stop(); s_skip = skip; printf("  %s: as an MP3\n", why);
}

/* The voice of songs that come from the server: of a karaoke file, and of a song that has a copy like that there */
static double part(void)                                 /* how much of the last 100 ms is there, compared with all of the sound; the position is a little behind it */
{
    pthread_mutex_lock(&s_m); double d = 0; const size_t n = s_n;
    if (n > 9600) d = (double)(s_out[n - 1] - s_out[n - 4801]) / 50;      /* it goes up by 50 in 100 ms, by three quarters of that without the voice */
    pthread_mutex_unlock(&s_m); return d;
}
static bool without(void) { const double p = part(); return p > 0.70 && p < 0.80; }
static bool with(void) { const double p = part(); return p > 0.95 && p < 1.05; }
static void sung(void)
{
    s_all_served |= 1u << SUNG;
    player_voice(100); begin(SUNG, 0); SOON(enough(24000)); even(0, 2); CHECK(player_can_voice() && !s_mp3s);
    player_voice(0); usleep(300000); SOON(without()); player_voice(100); usleep(300000); SOON(with());
    begin(SUNG, 20000); SOON(enough(24000)); even(20000, 10);

    /* an app finds the voice itself, and the song goes on without a break */
    begin(OPUS, 10000); SOON(enough(24000)); player_voice(0); SOON(without()); CHECK(player_copy_id() == LIB_NONE);
    pthread_mutex_lock(&s_m); for (size_t i = 4800; i < s_n; i++) CHECK(abs(s_out[i] - s_out[i - 1]) < 12); pthread_mutex_unlock(&s_m);
    stop(); player_voice(100); s_board = true;               /* a board takes the server's copy */
    begin(OPUS, 10000); SOON(enough(48000)); even(10000, 10); CHECK(player_copy_id() == LIB_NONE);
    player_voice(0); SOON(player_copy_id() == SUNG); SOON(without());
    pthread_mutex_lock(&s_m);                             /* over into it at the same spot */
    size_t at = 0; for (size_t i = 4800; i < s_n; i++) if (s_out[i] - s_out[i - 1] < -600) { at = i; break; }
    CHECK(at); const int before = s_out[at - 1]; size_t j = at; while (j < s_n && s_out[j] < 1000) j++;
    j += 480; CHECK(j < s_n);
    const double after = s_out[j] / 0.75 - 5; printf("  the server's copy: from %d ms on to %.0f ms\n", before * 2, after * 2);
    CHECK(fabs(after - before) < 25); pthread_mutex_unlock(&s_m);
    CHECK(s_song == OPUS && !s_mp3s && s_state == TD_PLAY_PLAYING);
    player_pause(true); SOON(s_state == TD_PLAY_PAUSED); player_pause(false); forget(); SOON(enough(24000)); SOON(without()); CHECK(player_copy_id() == SUNG);
    player_voice(100); usleep(300000); SOON(with()); stop();
    /* the fader is down already; and paused when it goes down */
    player_voice(0); begin(OPUS, 0); SOON(enough(24000)); SOON(without()); CHECK(s_raws <= 3); stop();
    player_voice(100); begin(OPUS, 10000); SOON(enough(24000)); player_pause(true); SOON(s_state == TD_PLAY_PAUSED); player_voice(50); usleep(600000); CHECK(s_state == TD_PLAY_PAUSED);
    player_voice(0); forget(); player_pause(false); SOON(enough(24000)); SOON(without()); CHECK(player_copy_id() == SUNG); stop();
    /* the copy isn't one, or is gone: the song itself */
    for (int k = 0; k < 2; k++) {
        s_sung = k ? SUNG : MP3; char was[300]; strcpy(was, s_path[SUNG]); char away[320]; snprintf(away, sizeof away, "%s.away", was); if (k) CHECK(!rename(was, away));
        player_voice(0); begin(OPUS, 10000); SOON(enough(24000)); CHECK(s_song == OPUS && !s_cant && player_copy_id() == LIB_NONE); stop();
        if (k) CHECK(!rename(away, was));
    }
    s_sung = SUNG; player_voice(100); begin(WAV, 0); SOON(enough(48000)); SOON(with()); stop(); s_board = false; puts("  the voice ok");
}

int main(int argc, char **argv)
{
    CHECK(argc >= 2); snprintf(s_dir, sizeof s_dir, "%s", argv[1]); setvbuf(stdout, NULL, _IOLBF, 0);
    make(s_dir);
    char p[420]; snprintf(p, sizeof p, "%s/four.opus", s_dir); four(p);
    { media_info_t mi; CHECK(!media_probe(p, &mi) && mi.streams == 2 && mi.coupled == 2 && mi.channels == 4 && !strcmp(mi.title, "Voice") && mi.from == FROM_LIVE && mi.duration_ms > 299000); }
    /* FLAC takes the places of the soundscape and of two short songs */
    const wav_fmt_t cd = { 48000, 2, 16, false };
    static int16_t b[LONG_MS * 48 * 2]; for (int i = 0; i < LONG_MS * 48; i++) b[2 * i] = b[2 * i + 1] = at_ms(i / 48.0);
    static const uint32_t flacs[] = { SCAPE, LENT, GONE };
    for (int k = 0; k < 3; k++) {
        snprintf(s_path[flacs[k]], sizeof s_path[0], "%s/%u.flac", s_dir, (unsigned)flacs[k]); k_fmt[flacs[k]] = MF_FLAC;
        flac_writer_t *w = flac_open(s_path[flacs[k]], &cd, NULL); CHECK(w && !flac_write(w, b, (k ? SHORT_MS : LONG_MS) * 48 * 4) && !flac_close(w, &(rec_tags_t){ .title = "Even" }));
    }
    s_not_lent = true;
    enum { FLAC = SCAPE, FLAC_A = LENT, FLAC_B = GONE };

    same("four.opus"); same("12.opus"); same("0.wav"); same("1.opus"); same("2.mp3"); same("3.m4a"); same("5.flac");
    for (int i = 2; i < argc; i++) {                        /* what else there is: Apple Lossless, Vorbis, tags with a cover, a rate that varies */
        const char *n = strrchr(argv[i], '/'); CHECK(n);
        char to[420]; snprintf(to, sizeof to, "%s/x%s", s_dir, n + 1); FILE *in = fopen(argv[i], "rb"), *out = fopen(to, "wb"); CHECK(in && out);
        for (int c; (c = getc(in)) != EOF;) putc(c, out);
        fclose(in); fclose(out); same(strrchr(to, '/') + 1);
    }
    /* it can't begin in the middle: what is near comes all the same, what isn't can't be had, but with patience */
    s_no_ranges = true; { media_info_t mi; media_reader_t *r = far("3.m4a", MF_M4A, &mi, false); CHECK(!r && far_trouble() == FETCH_CANT_PLAY); r = far("3.m4a", MF_M4A, &mi, true); CHECK(r && !far_trouble()); mr_close(r); CHECK(!s_open); }
    s_no_ranges = false; puts("the reader ok");

    s_all_served = 1u << WAV | 1u << OPUS | 1u << MP3 | 1u << AAC | 1u << FLAC | 1u << FLAC_A | 1u << FLAC_B | 1u << WAV_B | 1u << OPUS_A | 1u << OPUS_B;
    CHECK(player_init() == ESP_OK);
    plays(WAV, "WAV"); plays(FLAC, "FLAC"); plays(OPUS, "Opus"); plays(AAC, "AAC"); plays(MP3, "MP3");
    sung();
    s_raws = s_mp3s = 0;
    gapless(OPUS_A, OPUS_B, "Opus to Opus"); gapless(FLAC_A, FLAC_B, "FLAC to FLAC"); gapless(FLAC_B, OPUS_A, "FLAC to Opus"); gapless(WAV_A, WAV_B, "the card's WAV to one of the server's"); gapless(FLAC_A, WAV_A, "a FLAC of the server to the card's WAV");
    CHECK(s_raws && !s_mp3s); s_ended = 0;

    /* it breaks off, and is away for a moment: nobody hears that */
    s_cut = 900000; begin(WAV, 0); SOON(enough(48000)); s_away = true; usleep(600000); s_away = false; usleep(5000000); CHECK(s_state == TD_PLAY_PLAYING && s_raws >= 2); even(0, 2); stop();
    s_cut = 300000; begin(AAC, 0); SOON(enough(48000)); usleep(1000000); even(0, 2); CHECK(s_raws >= 2 && !s_mp3s); stop(); puts("  broken off ok");
    /* too slow for this song: it waits, then goes on where it was. The keys work at once meanwhile */
    s_rate = 130000; begin(WAV, 0);
    int waits = 0; for (int i = 0, was = 0; i < 14000 && waits < 2; i++) { usleep(1000); const int st = s_state; if (st == TD_PLAY_WAITING && was == TD_PLAY_PLAYING) waits++; was = st; }
    CHECK(waits); even(0, 2); printf("  slow: %d waits\n", waits);
    s_silent = true; SOON(s_state == TD_PLAY_WAITING); usleep(200000);
    int64_t t = esp_timer_get_time(); player_pause(true); SOON(s_state == TD_PLAY_PAUSED); CHECK(esp_timer_get_time() - t < 400000);
    player_pause(false); usleep(100000); t = esp_timer_get_time(); player_stop(); SOON(s_state == TD_PLAY_STOPPED); CHECK(esp_timer_get_time() - t < 400000);
    s_silent = false; s_rate = 0; stop(); puts("  slow and silent ok");

    /* as an MP3, when it can't be had as it is */
    s_no_raw = true; mp3_instead(FLAC, 0, "the server doesn't give out files"); mp3_instead(OPUS, 20000, "the same, from the middle"); s_no_raw = false;
    s_no_ranges = true; mp3_instead(AAC, 0, "it can't begin in the middle, and has to"); mp3_instead(WAV, 30000, "the same, from the middle");
    begin(WAV, 0); SOON(enough(24000)); even(0, 2); CHECK(!s_mp3s); stop(); begin(MP3, 30000); SOON(enough(24000)); even(30000, 30); CHECK(!s_mp3s); stop(); s_no_ranges = false;
    k_fmt[AAC] = MF_UNKNOWN; mp3_instead(AAC, 0, "a kind we don't know"); k_fmt[AAC] = MF_FLAC; mp3_instead(AAC, 0, "not what it is said to be"); k_fmt[AAC] = MF_M4A;

    /* any key at any time, with a server that breaks off now and then */
    srand(7);
    for (int i = 0; i < 150; i++) {
        if (rand() % 4 == 0) s_cut = 1 + rand() % 300000;
        s_no_ranges = rand() % 8 == 0;
        const int k = rand() % 6; uint32_t *ids = malloc(5 * sizeof *ids); memcpy(ids, (uint32_t[]){ WAV, OPUS, FLAC, AAC, MP3 }, 5 * sizeof *ids);
        if (k < 2) { s_skip = 0; CHECK(player_play_list_at(ids, 5, ids[rand() % 5], false, rand() % 2 ? 0 : (uint32_t)(rand() % 50000)) == ESP_OK); } else { free(ids); if (k == 2) player_next(); else if (k == 3) player_prev(); else if (k == 4) player_toggle(); else if (rand() % 4 == 0) player_stop(); }
        usleep((useconds_t)(rand() % 60000));
    }
    s_cut = 0; s_no_ranges = false; begin(FLAC, 10000); SOON(enough(48000)); even(10000, 2); stop();
    puts("streams ok");
    fflush(stdout);
    _exit(0);
}
