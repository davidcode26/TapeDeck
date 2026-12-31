/* The world's stations as a tree: what is asked, what is only read from the card afterwards, headings that open and close while a list
 * still comes in, a directory that is silent or breaks off, and no network. */
#include "radio/browse.h"
#include "radio/fetch.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include "rec/recorder.h"
#include <stdatomic.h>
#include <strings.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static atomic_bool s_online = true;
static atomic_int s_asked, s_result, s_most = 100000, s_slow;       /* result: of the next ones; most: it breaks off after so many stations */
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t s_c = PTHREAD_COND_INITIALIZER; static int s_note;
static atomic_bool s_hurry;                  /* waits that have an end are over at once */
void xTaskNotifyGive(TaskHandle_t t) { (void)t; pthread_mutex_lock(&s_m); s_note = 1; pthread_cond_signal(&s_c); pthread_mutex_unlock(&s_m); }
uint32_t ulTaskNotifyTake(int c, TickType_t w)
{
    (void)c;
    for (;;) {
        pthread_mutex_lock(&s_m);
        const int n = s_note;
        s_note = 0;
        pthread_mutex_unlock(&s_m);
        if (n) return 1;
        if (w != portMAX_DELAY && s_hurry) { usleep(20000); return 1; }
        usleep(200);
    }
}
static atomic_llong s_us;
int64_t esp_timer_get_time(void) { return s_us += 500000; }
bool net_on(void) { return true; }
bool net_is_on(bool *own) { *own = false; return s_online; }
net_hold_t *net_acquire(net_cb_t cb, void *arg) { cb(s_online, arg); return (net_hold_t *)&s_m; }
void net_release(net_hold_t *h) { CHECK(h); }

static void say(const air_to_t *to, const char *t) { for (size_t n = strlen(t), k; n; t += k, n -= k) { k = n > 900 ? 900 : n; to->body(to->ctx, (const uint8_t *)t, k); } }
fetch_t fetch(air_t *a, const char *url, const air_to_t *to, bool home, bool (*go)(void *), void *arg)
{
    (void)a;
    CHECK(!home && to->file);
    s_asked++;
    if (s_result) return (fetch_t)s_result;
    if (strstr(url, "/json/countries")) { say(to, "[{\"name\":\"The United States Of America\",\"iso_3166_1\":\"US\",\"stationcount\":300},{\"name\":\"Germany\",\"iso_3166_1\":\"DE\",\"stationcount\":200},{\"name\":\"France\",\"iso_3166_1\":\"FR\",\"stationcount\":100}]"); return FETCH_OK; }
    if (strstr(url, "/json/tags")) { say(to, "[{\"name\":\"pop\",\"stationcount\":70},{\"name\":\"jazz\",\"stationcount\":7}]"); return FETCH_OK; }
    const char *name = strstr(url, "&name=");
    if (name && !strcmp(name, "&name=none")) { say(to, "[]"); return FETCH_OK; }
    const char *code = strstr(url, "countrycode="), *tag = strstr(url, "&tag=");
    const int n = code ? (!strncmp(code + 12, "US", 2) ? 300 : 200) : tag ? 60 : name ? 40 : 1000;
    say(to, "[");
    for (int i = 0; i < n; i++) {
        if (!go(arg)) return FETCH_STOPPED;
        if (i >= s_most) return FETCH_NO_ANSWER;
        while (s_slow == 1 && i == n / 2 && go(arg)) { usleep(200); say(to, " "); }
        char b[500];
        snprintf(b, sizeof b, "%s{\"stationuuid\":\"%s-%d\",\"name\":\"Radio %d\",\"url_resolved\":\"http://x/%s/%d\",\"tags\":\"%s\",\"countrycode\":\"%s\",\"state\":\"%s\",\"codec\":\"MP3\",\"bitrate\":64,\"hls\":0}", i ? "," : "",
                 code ? code + 12 : "w", i, i, code ? code + 12 : tag ? tag + 5 : "w", i, i % 3 ? "pop" : "pop,jazz", code ? code + 12 : i % 4 ? "DE" : "FR", i % 5 ? "North" : "South");
        say(to, b);
    }
    say(to, "]");
    return FETCH_OK;
}

static void until(const char *w)               /* what it says is read once each time: the next moment it may be something else */
{
    char b[200];
    for (int i = 0; i < 25000; i++, usleep(200)) { browse_say(b, sizeof b); if (*w ? strstr(b, w) != NULL : !*b) return; }
    fprintf(stderr, "it says: %s, not: %s\n", b, w);
    exit(1);
}
static void rows(uint32_t n) { for (int i = 0; i < 25000 && browse_rows() != n; i++) usleep(200); if (browse_rows() != n) { fprintf(stderr, "%u rows, not %u\n", (unsigned)browse_rows(), (unsigned)n); exit(1); } }
static browse_row_t row(uint32_t i) { browse_row_t r; CHECK(browse_row(i, &r)); return r; }

static browse_t s_b;                           /* what "by" adds nothing to: where, and what is open */
static void by(const sl_by_t *b, int n, const char *name) { browse_t v = s_b; v.n = n; for (int i = 0; i < n; i++) v.by[i] = b[i]; snprintf(v.name, sizeof v.name, "%s", name ? name : ""); browse_by(&v); }
static area_t s_val[SL_GROUPS];
static int values(int by, int n) { browse_want(by); int k = -1; for (int i = 0; i < 25000 && k != n; i++) { k = browse_values(s_val, SL_GROUPS); usleep(200); } if (k != n) fprintf(stderr, "%d values, not %d\n", k, n); return k == n; }
int main(void)
{
    /* country, state, station */
    by((sl_by_t[]){ SL_COUNTRY, SL_STATE }, 2, NULL);
    rows(3); until("");
    CHECK(s_asked == 1 && !strcmp(row(1).area.name, "Germany") && row(1).area.n == 200 && row(1).level == 0 && !row(1).open);
    CHECK(browse_tap(1) == 1);
    rows(5); until("");
    CHECK(s_asked == 2 && row(1).open && row(2).level == 1 && !strcmp(row(2).area.name, "North") && row(2).area.n == 160 && row(4).level == 0 && !strcmp(row(4).area.name, "France"));
    CHECK(browse_tap(3) == 3);
    rows(45); until("");
    CHECK(row(3).open && row(4).level == -1 && row(4).deep == 2 && !strcmp(row(4).station.name, "Radio 0") && !strcmp(row(4).station.place, "South") && !strcmp(row(5).station.name, "Radio 5") && !strcmp(row(44).area.name, "France"));
    CHECK(browse_tap(20) == -1 && !browse_row(45, &(browse_row_t){ 0 }));
    CHECK(browse_tap(0) == 0);                        /* another country: that one closes */
    rows(5); until("");
    CHECK(s_asked == 3 && row(0).open && !row(3).open && browse_tap(3) == 1);              /* the one above it closed: it moves up */
    rows(5); until(""); CHECK(row(1).open && s_asked == 3);        /* only one list is in memory; Germany is read from the card */

    /* what was asked for once is on the card */
    browse_over(); by((sl_by_t[]){ SL_COUNTRY, SL_GENRE }, 2, NULL);
    rows(3); until(""); const int before = s_asked;
    s_online = false; browse_tap(1); rows(5); until("");
    CHECK(s_asked == before && !strcmp(row(2).area.name, "pop") && row(3).area.n == 67);
    CHECK(browse_tap(3) == 3); rows(5 + 67); until("");
    s_hurry = true; browse_tap(71); until("no internet"); CHECK(browse_rows() == 3 && row(2).open);      /* France isn't, and nothing can be asked */
    s_online = true; until(""); rows(5); CHECK(s_asked == before + 1);

    /* a kind of music, and the countries in it by their names; the whole world */
    by((sl_by_t[]){ SL_GENRE, SL_COUNTRY }, 2, NULL); rows(2); until("");
    browse_tap(1); rows(4); until(""); CHECK(!strcmp(row(2).area.name, "Germany") && row(2).area.n == 15 && !strcmp(row(3).area.name, "France"));
    by(NULL, 0, NULL); rows(1000); until(""); CHECK(row(999).level == -1 && row(999).deep == 0);

    /* by a name: its headings are made of what fits alone, nothing is asked twice, and nothing of it is kept */
    { const int asked = s_asked; uint32_t from, n; by((sl_by_t[]){ SL_COUNTRY, SL_STATE }, 2, "Radio"); rows(2); until("");
      CHECK(s_asked == asked + 1 && !strcmp(row(0).area.name, "Germany") && row(0).area.n == 30 && !strcmp(row(1).area.name, "France") && row(1).area.n == 10);
      CHECK(browse_tap(1) == 1); rows(4); until(""); CHECK(row(2).level == 1 && browse_tap(2) == 2); rows(4 + row(2).area.n); until("");
      CHECK(browse_shape(&from, &n) == browse_rows() && from == 3 && n == row(2).area.n && row(3).level == -1 && s_asked == asked + 1);
      by((sl_by_t[]){ SL_GENRE }, 1, "Radio"); rows(2); until(""); CHECK(!strcmp(row(0).area.name, "pop") && row(0).area.n == 40 && row(1).area.n == 14);
      by(NULL, 0, "Radio"); rows(40); until(""); by(NULL, 0, "none"); until("Nothing found"); CHECK(!browse_rows() && !browse_shape(&from, &n) && !n);
      by(NULL, 0, NULL); rows(1000); until(""); CHECK(!system("ls '" TD_ROOT "/Radio' | grep -c -i name | grep -q '^0'")); }

    /* only one country, state, kind of music: what divides them is made of that list, and from the outermost heading on */
    { uint32_t from, n; sl_where_t in; char c[48] = "";
      by((sl_by_t[]){ SL_COUNTRY, SL_STATE, SL_GENRE }, 3, NULL); rows(3); browse_tap(1); rows(5); until("");
      CHECK(browse_only(1, &in, c, sizeof c) && !strcmp(in.code, "DE") && !in.state[0] && !strcmp(c, "Germany"));
      CHECK(browse_only(2, &in, c, sizeof c) && !strcmp(in.code, "DE") && !strcmp(in.state, "North") && !strcmp(c, "Germany") && !browse_only(99, &in, c, sizeof c));
      area_t open[BROWSE_LEVELS]; CHECK(browse_open(open) == 1 && !strcmp(open[0].code, "DE"));
      const int asked = s_asked; s_b.in = (sl_where_t){ .code = "DE" };
      by((sl_by_t[]){ SL_STATE, SL_GENRE }, 2, NULL); rows(2); until(""); CHECK(!strcmp(row(0).area.name, "North") && row(0).area.n == 160 && s_asked == asked);
      CHECK(values(SL_STATE, 2) && !strcmp(s_val[1].name, "South") && values(SL_GENRE, 2) && s_val[1].n == 67 && values(SL_COUNTRY, 3) && !strcmp(s_val[1].name, "Germany"));
      strcpy(s_b.in.state, "South"); by(NULL, 0, NULL); rows(40); until(""); CHECK(browse_shape(&from, &n) == 40 && !from && n == 40 && values(SL_STATE, 2));
      strcpy(s_b.in.genre, "jazz"); by(NULL, 0, NULL); rows(14); until(""); CHECK(values(SL_GENRE, 2) && s_asked == asked);
      s_b.in = (sl_where_t){ .genre = "jazz" }; by((sl_by_t[]){ SL_COUNTRY, SL_STATE }, 2, NULL); rows(2); until(""); CHECK(!strcmp(row(0).area.name, "Germany") && row(0).area.n == 15 && values(SL_COUNTRY, 2));
      s_b.in = (sl_where_t){ .code = "FR" }; by((sl_by_t[]){ SL_STATE }, 1, "Radio"); rows(2); until(""); CHECK(row(0).area.n + row(1).area.n == 10 && values(SL_COUNTRY, 2) && !strcmp(s_val[0].name, "Germany"));
      s_b.in = (sl_where_t){ .genre = "" };
      /* as it was left: two headings open, one in the other, before anything of them is known */
      strcpy(s_b.open[0].code, "US"); strcpy(s_b.open[0].name, "x"); strcpy(s_b.open[1].name, "South"); s_b.opened = 2;
      by((sl_by_t[]){ SL_COUNTRY, SL_STATE }, 2, NULL); rows(3 + 2 + 60); until(""); CHECK(row(0).open && row(2).open && row(3).level == -1 && browse_open(open) == 2);
      strcpy(s_b.open[1].name, "Gone"); by((sl_by_t[]){ SL_COUNTRY, SL_STATE }, 2, NULL); rows(5); until(""); CHECK(row(4).level == 0 && !browse_row(5, &(browse_row_t){ 0 }));     /* one that isn't there any more */
      s_b.opened = 0; by(NULL, 0, NULL); rows(1000); until(""); }

    /* silent, then not any more; breaking off; stations are there while the rest still comes */
    browse_over(); rows(0); until("");
    CHECK(!system("rm -r '" TD_ROOT "/Radio'") && !system("mkdir '" TD_ROOT "/Radio'"));
    s_result = FETCH_NO_ANSWER; by(NULL, 0, NULL); until("doesn't answer"); CHECK(!browse_rows());
    s_result = 0; rows(1000); until("");
    by((sl_by_t[]){ SL_COUNTRY }, 1, NULL); rows(3); s_most = 120; browse_tap(0); until("broke off after 120"); CHECK(browse_rows() == 123);
    browse_tap(0); s_most = 100000; until(""); CHECK(browse_rows() == 3);
    s_slow = 1; browse_tap(0); until("so far"); for (int i = 0; i < 25000 && browse_rows() < 100; i++) usleep(200);
    CHECK(browse_rows() >= 100 && !strcmp(row(1).station.name, "Radio 0"));
    browse_tap(0); s_slow = 0; until(""); rows(3);       /* closed meanwhile: it isn't wanted */
    browse_tap(0); rows(303); until("");
    CHECK(!system("test ! -e '" TD_ROOT "/Radio/in-US.tsv.part' && test -s '" TD_ROOT "/Radio/in-US.tsv'"));

    /* tapped without end */
    unsigned seed = 5;
    for (int i = 0; i < 3000; i++) {
        seed = seed * 1103515245u + 12345u;
        const unsigned k = seed >> 16;
        if (k % 50 == 0) browse_want((int)(k / 50 % 4) - 1);
        if (k % 40 == 0) { s_b.in = k & 256 ? (sl_where_t){ .code = "DE" } : (sl_where_t){ .genre = "" }; }
        if (k % 40 == 0) by((sl_by_t[]){ k & 64 ? SL_COUNTRY : SL_GENRE, k & 64 ? SL_STATE : SL_COUNTRY, k & 64 ? SL_GENRE : SL_STATE }, (int)(k >> 8) % 4, k & 128 ? "Radio" : NULL);
        else if (k % 97 == 0) browse_over();
        else { const uint32_t n = browse_rows(); if (n) { browse_row_t r; browse_row(k % n, &r); browse_tap((k >> 3) % (n < 12 ? n : 12)); } }
        if (k % 7 == 0) usleep(k % 900);
    }
    browse_over(); rows(0); until("");
    usleep(50000);
    puts("browsing stations ok");
    return 0;
}
