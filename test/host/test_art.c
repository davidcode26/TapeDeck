/* Covers from the internet: what is asked, which albums are taken, and the file that comes of it. */
#include "radio/art.h"
#include "radio/fetch.h"
#include "musicweb/art_find.h"
#include "app/app_events.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include <stdatomic.h>
#include <sys/stat.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- the pretended rest of the deck ---- */
static atomic_bool s_online = true;
static atomic_int s_events, s_holds, s_slow, s_asks, s_pics, s_busy;      /* busy: so many answers 503 first */
static const char *s_exact, *s_like;            /* the answers to the two questions */
static char s_url[2][AIR_URL];
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t s_c = PTHREAD_COND_INITIALIZER; static int s_note;
void xTaskNotifyGive(TaskHandle_t t) { (void)t; pthread_mutex_lock(&s_m); s_note = 1; pthread_cond_signal(&s_c); pthread_mutex_unlock(&s_m); }
uint32_t ulTaskNotifyTake(int c, TickType_t w) { (void)c; (void)w; pthread_mutex_lock(&s_m); while (!s_note) pthread_cond_wait(&s_c, &s_m); s_note = 0; pthread_mutex_unlock(&s_m); return 1; }
int64_t esp_timer_get_time(void) { return 0; }
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { (void)d; (void)n; CHECK(id == TD_EVT_ART); s_events++; return 0; }
bool net_on(void) { return true; }
net_hold_t *net_acquire(net_cb_t cb, void *arg) { s_holds++; cb(s_online, arg); return (net_hold_t *)&s_holds; }
void net_release(net_hold_t *h) { CHECK(h); s_holds--; }
bool thumb_make(const uint8_t *j, size_t n, uint16_t *s, uint16_t *l) { if (n < 3 || memcmp(j, "JPG", 3)) return false; s[0] = l[0] = j[3]; return true; }

/* an album's number ends in what happens to its picture: 0 none, 1 there, 2 not a picture we can show, 3 too large, 4 the server fails */
fetch_t fetch(air_t *a, const char *url, const air_to_t *to, bool home, bool (*go)(void *), void *arg)
{
    CHECK(!home && strlen(url) < AIR_URL);
    while (s_slow && go(arg)) usleep(200);
    if (!go(arg)) return FETCH_STOPPED;
    if (s_busy > 0) { s_busy--; a->status = 503; return FETCH_REFUSED; }
    if (!strncmp(url, "https://musicbrainz.org/ws/2/release-group/?", 44)) {
        const bool like = strstr(url, "releasegroup:(") != NULL;
        strcpy(s_url[like], url);
        s_asks++;
        const char *t = like ? s_like : s_exact;
        if (!t) return FETCH_NO_ANSWER;
        for (size_t n = strlen(t), k; n; t += k, n -= k) { k = n > 7 ? 7 : n; to->body(to->ctx, (const uint8_t *)t, k); }
        return FETCH_OK;
    }
    char id[37] = "", rest[40] = "";
    CHECK(sscanf(url, "https://coverartarchive.org/release-group/%36[0-9a-f-]%39s", id, rest) == 2 && !strcmp(rest, "/front-500") && to->file);
    s_pics++;
    switch (id[35]) {
    case '0': a->status = 404; return FETCH_REFUSED;
    case '2': to->body(to->ctx, (const uint8_t *)"PNG", 3); break;
    case '3': { static uint8_t big[1000]; memcpy(big, "JPG", 3); for (int i = 0; i < 500; i++) to->body(to->ctx, big, sizeof big); break; }
    case '4': return FETCH_NO_ANSWER;
    default:  to->body(to->ctx, (const uint8_t *)"JP", 2); to->body(to->ctx, (const uint8_t *)"Gx", 2); to->body(to->ctx, (const uint8_t *)id, 36);
    }
    return FETCH_OK;
}

#define ID(k) "00000000-1111-2222-3333-44444444444" k
#define A(k, title, artist, year) "{\"id\":\"" ID(k) "\",\"score\":100,\"primary-type-id\":\"x\",\"title\":\"" title "\",\"first-release-date\":\"" year "\",\"primary-type\":\"Album\",\"artist-credit\":[{\"name\":\"" artist "\",\"artist\":{\"id\":\"" ID("9") "\",\"name\":\"other\",\"aliases\":[{\"name\":\"third\"}]}}],\"releases\":[{\"id\":\"" ID("8") "\",\"title\":\"wrong\"}],\"tags\":[{\"count\":1,\"name\":\"rock\"}]}"
#define L(...) "{\"created\":\"x\",\"count\":3,\"release-groups\":[" __VA_ARGS__ "]}"

static art_status_t find(const char *album, const char *artist)
{
    art_status_t a;
    art_find(7, album, artist);
    do { usleep(200); art_status(&a); } while (a.state == ART_BUSY);
    CHECK(a.id == 7);
    while (s_holds) usleep(200);
    return a;
}
static const char *title(int i) { static char t[128], b[128]; uint16_t px[THUMB_L * THUMB_L]; CHECK(art_picture(i, px, t, b, sizeof t) && px[0] == 'x'); return t; }

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    static af_t f;
    char u[AIR_URL];
    /* what is asked */
    af_want_t w = { "Abbey \"Road\" (2019 Remaster)", "AC/DC & Co" };
    CHECK(af_url(u, sizeof u, &w, 0) && !strcmp(strstr(u, "query="), "query=releasegroup:%22Abbey%20Road%22%20AND%20artist:%22AC%2FDC%20%26%20Co%22"));
    CHECK(af_url(u, sizeof u, &w, 1) && !strcmp(strstr(u, "query="), "query=releasegroup:(abbey%20road)%20AND%20artist:(ac%20dc%20co)"));
    w = (af_want_t){ "One", "" }; CHECK(af_url(u, sizeof u, &w, 0) && !strcmp(strstr(u, "query="), "query=releasegroup:%22One%22"));
    w = (af_want_t){ "???", "x" }; CHECK(!af_url(u, sizeof u, &w, 1) && !af_url(u, 40, &w, 0));
    memset(w.album, 'x', 127); memset(w.artist, '\xC3', 126); CHECK(af_url(u, sizeof u, &w, 0) > 0 && af_url(u, sizeof u, &w, 1) > 0);
    /* which are taken, and in what order */
    w = (af_want_t){ "Blue (Deluxe)", "Joni" };
    af_begin(&f, &w);
    const char *j = L(A("1", "Blue Moon", "Joni", "2001") "," A("2", "Blue", "Joni", "1971-06") "," A("3", "Blue (Deluxe)", "Joni", "") "," A("4", "Blue", "Someone", "1971") ",{\"id\":\"../../../../x/../aaaaaaaaaaaaaaaaaaa\",\"title\":\"Blue\"}");
    CHECK(af_feed(&f, j, strlen(j)) && af_done(&f) == 3);
    CHECK(f.hit[0].level == AF_SAME && f.hit[0].id[35] == '3' && !f.hit[0].year[0] && f.hit[1].level == AF_SAME_CORE && !strcmp(f.hit[1].year, "1971") && !strcmp(f.hit[1].kind, "Album") && f.hit[2].level == AF_LIKE);
    uint32_t r = 5; const size_t n = strlen(j); char *b = malloc(n);
    for (int i = 0; i < 20000; i++) {
        memcpy(b, j, n);
        for (int k = 0; k < 1 + i % 4; k++) { r = r * 1664525 + 1013904223; b[(r >> 8) % n] = i & 1 ? b[(r >> 16) % n] : (char)(r >> 24); }
        af_begin(&f, &w); af_feed(&f, b, n);
        for (int k = af_done(&f); k-- > 0;) CHECK(strlen(f.hit[k].id) == 36 && strspn(f.hit[k].id, "0123456789abcdefABCDEF-") == 36);
    }
    free(b);

    /* one that is the album: nobody has to be asked. What is only like it isn't even got */
    s_exact = L(A("1", "Blue", "Joni", "1971") "," A("1", "Blue Moon", "Joni", "2001"));
    art_status_t a = find("Blue", "Joni"); CHECK(a.state == ART_DONE && a.n == 1 && a.sure && s_pics == 1 && s_asks == 1 && !strcmp(title(0), "Blue"));
    a = find("Blue", ""); CHECK(a.n == 1 && !a.sure);                          /* of several artists: it could be anybody's */
    /* two of that name, one without a picture, one that can't be shown, one that is too large */
    s_exact = L(A("0", "Blue", "Joni", "1") "," A("2", "Blue", "Joni", "1") "," A("3", "Blue", "Joni", "1") "," A("1", "Blue", "Joni", "1971") "," A("1", "Blue", "Joni", "1999"));
    a = find("Blue", "Joni"); CHECK(a.state == ART_DONE && a.n == 2 && !a.sure);
    s_exact = L(A("4", "Blue", "Joni", "1") "," A("1", "Blue", "Joni", "1971")); a = find("Blue", "Joni"); CHECK(a.n == 1 && !a.sure);       /* one couldn't be got */
    s_exact = L(A("4", "Blue", "Joni", "1")); CHECK(find("Blue", "Joni").state == ART_FAILED);
    s_exact = L(A("0", "Blue", "Joni", "1")); a = find("Blue", "Joni"); CHECK(a.state == ART_DONE && !a.n);
    /* no such name: names like it, and never without asking */
    s_exact = L(""); s_like = L(A("1", "The Blue Album", "Joni", "1971")); s_asks = 0; a = find("Blue", "Joni"); CHECK(a.n == 1 && !a.sure && s_asks == 2);
    /* never more than there is room for */
#define TWO A("1", "Blue", "Joni", "1") "," A("1", "Blue", "Joni", "1")
    s_exact = L(TWO "," TWO "," TWO "," TWO "," TWO "," TWO "," TWO); CHECK(find("Blue", "Joni").n == ART_PICS);
    /* a server that is busy, for a moment or for good; no net; none that is JSON */
    s_busy = 1; CHECK(find("Blue", "Joni").n == ART_PICS); s_busy = 100; CHECK(find("Blue", "Joni").state == ART_CROWDED); s_busy = 0;
    s_online = false; CHECK(find("Blue", "Joni").state == ART_NO_WIFI); s_online = true;
    s_exact = "<html>"; CHECK(find("Blue", "Joni").state == ART_FAILED); s_exact = NULL; CHECK(find("Blue", "Joni").state == ART_FAILED);

    /* the file: whole, beside the song, and never over another */
    char song[300], jpg[300], got[64] = "";
    snprintf(song, sizeof song, "%s/One.m4a", argv[1]); snprintf(jpg, sizeof jpg, "%s/cover.jpg", argv[1]); remove(jpg);
    FILE *o = fopen(song, "wb"); CHECK(o); fclose(o);
    s_exact = L(A("1", "Blue", "Joni", "1971")); find("Blue", "Joni");
    CHECK(!art_save(1, song, false) && !art_save(-1, song, false) && !art_save(0, "/nowhere/x.m4a", false) && access(jpg, F_OK));
    CHECK(art_save(0, song, false)); o = fopen(jpg, "rb"); CHECK(o && fread(got, 1, sizeof got, o) == 40 && !memcmp(got, "JPGx" ID("1"), 40)); fclose(o);
    CHECK(!art_save(0, song, false));
    snprintf(jpg, sizeof jpg, "%s/One.jpg", argv[1]); remove(jpg); CHECK(art_save(0, song, true) && !access(jpg, F_OK) && !art_save(0, song, true));           /* for that song alone */
    art_stop(); art_status(&a); CHECK(a.state == ART_IDLE && !a.n && !art_save(0, song, false) && !art_picture(0, NULL, got, got, sizeof got));

    /* given up and asked anew in the middle */
    s_slow = 1; for (int i = 0; i < 300; i++) { art_find((uint32_t)i, "Blue", "Joni"); usleep(300); if (i % 3 == 0) art_stop(); }
    s_slow = 0; CHECK(find("Blue", "Joni").sure);
    art_stop(); while (s_holds) usleep(200);
    printf("art: ok\n");
    return 0;
}
