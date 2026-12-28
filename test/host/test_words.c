/* Timed lyrics from the internet: what is asked, which answer is taken, and the file that comes of it. */
#include "radio/words.h"
#include "radio/fetch.h"
#include "lib/lyrics.h"
#include "app/app_events.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include <stdatomic.h>
#include <sys/stat.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- the pretended rest of the deck ---- */
static atomic_bool s_online = true;
static atomic_int s_events, s_calls, s_holds, s_slow;
static const char *s_get, *s_search;            /* the answers; NULL: 404 */
static fetch_t s_result = FETCH_OK;
static char s_url[2][AIR_URL];
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t s_c = PTHREAD_COND_INITIALIZER; static int s_note;
void xTaskNotifyGive(TaskHandle_t t) { (void)t; pthread_mutex_lock(&s_m); s_note = 1; pthread_cond_signal(&s_c); pthread_mutex_unlock(&s_m); }
uint32_t ulTaskNotifyTake(int c, TickType_t w) { (void)c; (void)w; pthread_mutex_lock(&s_m); while (!s_note) pthread_cond_wait(&s_c, &s_m); s_note = 0; pthread_mutex_unlock(&s_m); return 1; }
int64_t esp_timer_get_time(void) { return 0; }
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { (void)d; (void)n; CHECK(id == TD_EVT_WORDS); s_events++; return 0; }
bool net_on(void) { return true; }
static net_cb_t s_cb; static void *s_cb_arg;
net_hold_t *net_acquire(net_cb_t cb, void *arg) { s_cb = cb; s_cb_arg = arg; s_holds++; cb(s_online, arg); return (net_hold_t *)&s_holds; }
void net_release(net_hold_t *h) { CHECK(h); s_holds--; }
fetch_t fetch(air_t *a, const char *url, const air_to_t *to, bool home, bool (*go)(void *), void *arg)
{
    const bool search = strstr(url, "/api/search?") != NULL;
    CHECK(!home && strlen(url) < AIR_URL);
    strcpy(s_url[search], url);
    s_calls++;
    while (s_slow && go(arg)) usleep(200);
    if (!go(arg)) return FETCH_STOPPED;
    if (s_result != FETCH_OK) { a->status = 503; return s_result; }
    const char *t = search ? s_search : s_get;
    if (!t) { a->status = 404; return FETCH_REFUSED; }
    for (size_t n = strlen(t), k; n; t += k, n -= k) { k = n > 7 ? 7 : n; to->body(to->ctx, (const uint8_t *)t, k); }
    return FETCH_OK;
}

static char s_file[300], s_lrc[300];
static words_state_t find(const char *title, const char *artist, uint32_t ms, bool card, char **text)
{
    lf_song_t s = { .ms = ms };
    snprintf(s.title, sizeof s.title, "%s", title); snprintf(s.artist, sizeof s.artist, "%s", artist);
    const int before = s_events;
    words_find(s_file, card, &s, false);
    while (s_events == before) usleep(200);
    CHECK(!words_busy(s_file));
    char p[300];
    const words_state_t st = words_take(p, sizeof p, text);
    CHECK(!strcmp(p, s_file) && words_take(p, sizeof p, &(char *){ 0 }) == WORDS_IDLE);
    CHECK((st == WORDS_FOUND || st == WORDS_NOT_SAVED) == (*text != NULL));
    CHECK(s_holds == 0);
    return st;
}
static bool is(const char *path, const char *want)
{
    char b[300] = ""; FILE *f = fopen(path, "rb");
    if (!f) return !want;
    b[fread(b, 1, sizeof b - 1, f)] = 0; fclose(f);
    return want && !strcmp(b, want);
}
static lf_t s_f;
static const char *pick(const char *title, const char *artist, uint32_t ms, int ask, const char *json)
{
    lf_song_t s = { .ms = ms };
    snprintf(s.title, sizeof s.title, "%s", title); snprintf(s.artist, sizeof s.artist, "%s", artist);
    lf_begin(&s_f, &s, ask);
    lf_feed(&s_f, json, strlen(json));
    return lf_found(&s_f);
}
#define T(title, artist, dur, words) "{\"id\":1,\"name\":\"" title "\",\"trackName\":\"" title "\",\"artistName\":\"" artist "\",\"albumName\":null,\"duration\":" dur ",\"instrumental\":false,\"hasWordSync\":false,\"plainLyrics\":\"x\\ny\",\"syncedLyrics\":" words ",\"lyricsfile\":null}"
#define W(x) "\"[00:01.00] " x "\\n[00:02.50] b\\n\""
#define EQ(got, want) do { const char *g_ = (got); CHECK(g_ && !strcmp(g_, "[00:01.00] " want "\n[00:02.50] b\n")); } while (0)

/* the same, with the time of each word: a "Lyricsfile" */
#define TW(title, artist, dur, words, file) "{\"trackName\":\"" title "\",\"artistName\":\"" artist "\",\"duration\":" dur ",\"hasWordSync\":true,\"syncedLyrics\":" words ",\"lyricsfile\":\"" file "\"}"
#define YAML(w) "version: '1.0'\\nmetadata:\\n  title: x\\nlines:\\n- text: " w " two\\n  start_ms: 1000\\n  end_ms: 2000\\n  words:\\n  - text: '" w " '\\n    start_ms: 1000\\n  - text: two\\n    start_ms: 1500\\nplain: |-\\n  " w " two\\n"
#define WORDED(w) "[00:01.00] <00:01.00>" w " <00:01.50>two<00:02.00>\n[00:02.00]\n"

static bool yaml(const char *y, const char *want)
{
    char out[600];
    const bool ok = lf_words(out, sizeof out, y);
    if (ok != (want != NULL) || (ok && strcmp(out, want))) { fprintf(stderr, "%s\n-> %d %s\n", y, ok, out); return false; }
    return true;
}
static void word_files(void)
{
    /* lines without words among them, a pause, quotes of each kind, wrapped lines */
    CHECK(yaml("lines:\n- text: 'It''s a'\n  start_ms: 61230\n  end_ms: 62000\n  words:\n  - text: 'It''s '\n    start_ms: 61230\n  - text: a\n    start_ms: 61900\n    end_ms: 62000\n"
               "- text: \"only \\\"the\\\" l\\u00EDne\"\n  start_ms: 70000\n", "[01:01.23] <01:01.23>It's <01:01.90>a<01:02.00>\n[01:02.00]\n[01:10.00] only \"the\" l\xC3\xADne\n"));
    CHECK(yaml("lines:\n  -   start_ms: 1000   \n      words:\n        - start_ms: 1000\n          text: \"one \"\n        - start_ms: 1200\n          text: \"two\"\n      text: >-\n        one\n        two\n",
               "[00:01.00] <00:01.00>one <00:01.20>two\n"));
    CHECK(yaml("lines:\n- text: one\n    two\n  start_ms: 1000\n  words:\n  - text: 'one\n\n      two'\n    start_ms: 1000\nplain: x", "[00:01.00] <00:01.00>one two\n"));
    CHECK(yaml("lines:\n- text: \xE6\x97\xA5\xE6\x9C\xAC\n  start_ms: 1000\n  words:\n  - text: \xE6\x97\xA5\n    start_ms: 1000\n  - text: \xE6\x9C\xAC\n    start_ms: 1400", "[00:01.00] <00:01.00>\xE6\x97\xA5<00:01.40>\xE6\x9C\xAC\n"));
    /* nothing in it, or nothing to trust */
    CHECK(yaml("", NULL) && yaml("lines:\n", NULL) && yaml("lines: []\nplain: x", NULL) && yaml("lines:\n- text: a\n  start_ms: 1\n", NULL) && yaml("lines:\n- text: a\n  words:\n  - text: a\n    start_ms: 1\n", NULL));
#define TWO(a, b, t) "lines:\n- text: " t "\n  start_ms: 1\n  words:\n  - text: 'a '\n    start_ms: " a "\n  - text: b\n    start_ms: " b "\n"
    CHECK(yaml(TWO("10", "20", "a b"), "[00:00.00] <00:00.01>a <00:00.02>b\n") && yaml(TWO("20", "10", "a b"), NULL) && yaml(TWO("10", "20", "other"), NULL) && yaml(TWO("x", "20", "a b"), NULL));
    CHECK(yaml("metadata:\n  offset_ms: 0\n" TWO("10", "20", "a b"), "[00:00.00] <00:00.01>a <00:00.02>b\n") && yaml("metadata:\n  offset_ms: 300\n" TWO("10", "20", "a b"), NULL));
    for (size_t cap = 1; cap < 60; cap++) { char *b = malloc(cap); const bool ok = lf_words(b, cap, TWO("10", "20", "a b")); CHECK(strlen(b) < cap && (!ok || !strcmp(b, "[00:00.00] <00:00.01>a <00:00.02>b\n"))); free(b); }
    /* long ones */
    char *big = malloc(300000), *out = malloc(LF_TEXT); size_t n = (size_t)snprintf(big, 300000, "lines:\n- text: ");
    memset(big + n, 'x', 200000); strcpy(big + n + 200000, "\n  start_ms: 1\n  words:\n  - text: x\n    start_ms: 1\n"); CHECK(!lf_words(out, LF_TEXT, big));
    for (n = (size_t)snprintf(big, 300000, "lines:\n"); n < 290000;) n += (size_t)snprintf(big + n, 300000 - n, "- text: ab\n  start_ms: 1000\n  words:\n  - text: ab\n    start_ms: 1000\n");
    CHECK(!lf_words(out, 20000, big)); lf_words(out, LF_TEXT, big); free(big);
    /* damaged: whatever comes out can be read */
    const char *all = "metadata:\n  title: x\nlines:\n- text: 'It''s \"a\"'\n  start_ms: 1000\n  end_ms: 1900\n  words:\n  - text: 'It''s '\n    start_ms: 1000\n  - text: \"\\\"a\\u0022\"\n    start_ms: 1500\n- text: >-\n    c d\n  start_ms: 9000\nplain: |\n  z\n";
    CHECK(lf_words(out, LF_TEXT, all));
    const size_t len = strlen(all); uint32_t r = 11; int read = 0;
    for (int i = 0; i < 60000; i++) {
        char *b = malloc(len + 1); memcpy(b, all, len + 1);
        for (int k = 0; k < 1 + i % 5; k++) { r = r * 1664525 + 1013904223; const uint32_t at = (r >> 8) % len; b[at] = i & 1 ? b[(r >> 16) % len] : (char)(r >> 24 ? r >> 24 : 1); }
        if (i % 7 == 0) b[(r >> 4) % len] = 0;
        if (lf_words(out, LF_TEXT, b)) {
            lyrics_t w; CHECK(lyrics_parse(strdup(out), &w) && w.timed); read++;
            for (uint32_t l = 0; l < w.n; l++) for (uint32_t k = 0; k < w.line[l].words; k++) CHECK(w.line[l].word[k].at < strlen(w.line[l].text));
            lyrics_free(&w);
        }
        free(b);
    }
    if (read < 5000) { fprintf(stderr, "FAIL only %d of the damaged ones could be read\n", read); exit(1); }
    free(out);

    /* which one: by the word before by the line, unless its length is more than a second further off */
#define IS(got, want) do { const char *g_ = (got); CHECK(g_ && !strcmp(g_, want)); } while (0)
    IS(pick("Song", "Abc", 200000, 1, "[" T("Song", "Abc", "200", W("line")) "," TW("Song", "Abc", "200.9", W("x"), YAML("one")) "]"), WORDED("one")); CHECK(lf_by_word(&s_f));
    IS(pick("Song", "Abc", 200000, 1, "[" TW("Song", "Abc", "200.9", "null", YAML("one")) "," T("Song", "Abc", "200", W("line")) "]"), WORDED("one"));
    EQ(pick("Song", "Abc", 200000, 1, "[" T("Song", "Abc", "200", W("line")) "," TW("Song", "Abc", "202", W("x"), YAML("one")) "]"), "line"); CHECK(!lf_by_word(&s_f));
    CHECK(!pick("Song", "Abc", 200000, 1, "[" TW("Song", "Abc", "204", W("x"), YAML("one")) "]") && !lf_by_word(&s_f));
    EQ(pick("Song", "Abc", 200000, 0, TW("Song", "Abc", "200", W("line"), "version: 2\\n")), "line");
}

int main(int argc, char **argv)
{
    word_files();
    CHECK(argc == 2);
    /* ---- addresses ---- */
    char u[AIR_URL];
    CHECK(lf_url(u, sizeof u, &(lf_song_t){ "Björk & Co?", "A=B", 200600 }, 0) && !strcmp(u, "https://lrclib.net/api/get?track_name=Bj%C3%B6rk%20%26%20Co%3F&artist_name=A%3DB&duration=201"));
    CHECK(lf_url(u, sizeof u, &(lf_song_t){ "S", "A", 0 }, 0) && !strstr(u, "duration"));
    CHECK(lf_url(u, sizeof u, &(lf_song_t){ "S", "A", 3700000 }, 0) && !strstr(u, "duration"));
    CHECK(!lf_url(u, sizeof u, &(lf_song_t){ "", "A", 1000 }, 1) && !lf_url(u, sizeof u, &(lf_song_t){ "S", "", 1000 }, 0));
    CHECK(lf_url(u, sizeof u, &(lf_song_t){ "Song (feat. X) - 2011 Remaster", "One; Two", 1000 }, 1) && !strcmp(u, "https://lrclib.net/api/search?track_name=Song&artist_name=One"));
    CHECK(lf_url(u, sizeof u, &(lf_song_t){ "(What)", "A feat. B", 1000 }, 1) && !strcmp(u, "https://lrclib.net/api/search?track_name=%28What%29&artist_name=A"));
    lf_song_t l = { .ms = 1000 };
    for (int i = 0; i < 42; i++) { strcat(l.title, "\xE6\x97\xA5"); strcat(l.artist, "\xE6\x9C\xAC"); }
    CHECK(!lf_url(u, sizeof u, &l, 0) && lf_url(u, sizeof u, &l, 1) && strstr(u, "%97%A5&artist_name=%E6") && !strcmp(u + strlen(u) - 9, "%E6%9C%AC"));
    for (size_t cap = 1; cap < 120; cap++) { char *b = malloc(cap); lf_url(b, cap, &(lf_song_t){ "Björk", "Someone Else", 200000 }, cap & 1); free(b); }

    /* ---- which one ---- */
    EQ(pick("Song", "A", 200000, 0, T("Song", "A", "201.3", W("a"))), "a");
    CHECK(!pick("Song", "A", 200000, 0, T("Song", "A", "204.0", W("a"))) && !pick("Song", "A", 200000, 0, T("Song", "A", "200.0", "null")));
    CHECK(!pick("Song", "A", 200000, 0, T("Song", "A", "200.0", "\"no stamps\\n[ar:me]\"")) && !pick("S", "A", 1000, 1, "[]") && !pick("S", "A", 1000, 1, "<html>"));
    EQ(pick("Song", "Abc", 200000, 1, "[" T("Song", "Abc", "202", W("far")) "," T("Song", "Abc", "200.5", W("near")) "," T("Song", "Abc", "190", W("wrong")) "," T("Other", "Abc", "200", W("other")) "," T("Song", "Xyz", "200", W("stranger")) "]"), "near");
    EQ(pick("Song", "Abc", 200000, 1, "[" T("Song (Live)", "Abc", "200", W("live")) "," T("Song", "Abc", "201", W("right")) "]"), "right");
    EQ(pick("Déjà Vu (Remastered)", "Beyoncé", 200000, 1, "[" T("Deja vu", "BEYONC\\u00c9 & Jay-Z", "200", W("\\u00e9\\ud83d\\ude00")) "]"), "\xC3\xA9\xF0\x9F\x98\x80");
    EQ(pick("Don’t", "The Band", 200000, 1, "[" T("Don't", "Band", "200", W("a")) "]"), "a");
    EQ(pick("Song", "", 200000, 1, "[" T("Song", "Whoever", "200", W("a")) "]"), "a");
    CHECK(!pick("Song", "", 0, 1, "[" T("Song", "Whoever", "200", W("a")) "]") && !pick("Song", "U2", 200000, 1, "[" T("Song", "U2 Tribute", "200", W("a")) "]"));
    CHECK(!pick("???", "Abc", 200000, 1, "[" T("!!!", "Abc", "200", W("a")) "]"));
    EQ(pick("日本", "Abc", 200000, 1, "[" T("日本", "Abc", "200", W("a")) "]"), "a");
    char *big = malloc(400000);                 /* too long: cut, so not taken; and one behind it is */
    size_t n = (size_t)snprintf(big, 400000, "[{\"trackName\":\"Song\",\"artistName\":\"Abc\",\"duration\":200,\"syncedLyrics\":\"[00:01.00] ");
    memset(big + n, 'x', 200000); strcpy(big + n + 200000, "\"}]");
    CHECK(!pick("Song", "Abc", 200000, 1, big));
    strcpy(big + n + 200000, "\"}," T("Song", "Abc", "202", W("ok")) "]");
    EQ(pick("Song", "Abc", 200000, 1, big), "ok");
    free(big);
    /* damaged */
    const char *all = "[" T("Song", "Abc", "200", W("\\u00e9\\ud83d\\ude00")) "," T("Song (x)", "Abc", "201", W("b")) "]";
    const size_t len = strlen(all);
    uint32_t r = 7;
    for (int i = 0; i < 20000; i++) {
        char *b = malloc(len + 1); memcpy(b, all, len + 1);
        for (int k = 0; k < 1 + i % 6; k++) { r = r * 1664525 + 1013904223; b[(r >> 8) % len] = (char)(r >> 24 ? r >> 24 : 1); }
        const char *t = pick("Song", "Abc", 200000, i & 1, b);
        if (t) { lyrics_t w; CHECK(lyrics_parse(strdup(t), &w) && w.timed); lyrics_free(&w); }
        free(b);
    }

    /* ---- all the way ---- */
    char *text;
    snprintf(s_file, sizeof s_file, "%s/A.Song.opus", argv[1]); snprintf(s_lrc, sizeof s_lrc, "%s/A.Song.lrc", argv[1]);
    remove(s_lrc); fclose(fopen(s_file, "w"));
    s_get = T("Song", "Abc", "200", W("got"));
    CHECK(!lyrics_beside(s_file) && find("Song", "Abc", 200000, true, &text) == WORDS_FOUND && s_calls == 2);      /* by the line: it looks for better ones */
    lyrics_t w;
    CHECK(lyrics_parse(text, &w) && w.timed && w.n == 2 && w.line[1].ms == 2500 && !strcmp(w.line[0].text, "got")); lyrics_free(&w);
    CHECK(is(s_lrc, "[00:01.00] got\n[00:02.50] b\n") && lyrics_beside(s_file) && lyrics_load(s_file, &w) && w.timed); lyrics_free(&w);
    char tmp[310]; snprintf(tmp, sizeof tmp, "%s.tmp", s_lrc); CHECK(is(tmp, NULL));
    FILE *f = fopen(s_lrc, "w"); fputs("mine", f); fclose(f);                    /* the user's own stays */
    CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_NOT_SAVED && is(s_lrc, "mine")); free(text); remove(s_lrc);
    CHECK(find("Song", "Abc", 200000, false, &text) == WORDS_FOUND && is(s_lrc, NULL)); free(text);        /* a server's */
    s_search = "[" TW("Song", "Abc", "200", W("x"), YAML("one")) "]";
    CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_FOUND && is(s_lrc, WORDED("one"))); free(text);
    CHECK(lyrics_load(s_file, &w) && w.n == 2 && w.line[0].words == 2 && !strcmp(w.line[0].text, "one two") && w.line[0].word[1].ms == 1500 && w.line[0].word[1].at == 4 && !w.line[1].text[0]);
    CHECK(lyrics_sung(&w.line[0], 999) == 0 && lyrics_sung(&w.line[0], 1000) == 4 && lyrics_sung(&w.line[0], 1499) == 4 && lyrics_sung(&w.line[0], 1500) == 7); lyrics_free(&w); remove(s_lrc);
    s_search = "[" T("Song", "Abc", "200", W("other")) "]"; CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_FOUND && is(s_lrc, "[00:01.00] got\n[00:02.50] b\n")); free(text); remove(s_lrc);
    s_search = "<html>"; CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_FOUND && is(s_lrc, "[00:01.00] got\n[00:02.50] b\n")); free(text); remove(s_lrc);       /* the first will do */
    s_get = TW("Song", "Abc", "200", W("x"), YAML("one")); s_calls = 0; CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_FOUND && s_calls == 1 && is(s_lrc, WORDED("one"))); free(text); remove(s_lrc);
    s_get = NULL; s_search = "[" T("Song", "Abc", "199", W("searched")) "]"; s_calls = 0;
    CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_FOUND && s_calls == 2 && is(s_lrc, "[00:01.00] searched\n[00:02.50] b\n")); free(text); remove(s_lrc);
    s_get = T("Song", "Abc", "200", "null");                                    /* it is known, but without times */
    CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_FOUND); free(text); remove(s_lrc);
    s_search = "[]"; CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_NONE && is(s_lrc, NULL));
    s_search = "<html>"; CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_FAILED);
    s_result = FETCH_REFUSED; s_calls = 0; CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_FAILED && s_calls == 1);
    s_result = FETCH_NO_ANSWER; CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_FAILED);
    s_result = FETCH_OK; s_online = false; s_calls = 0; CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_NO_WIFI && !s_calls);
    s_online = true; s_get = T("Song", "Abc", "200", W("got"));
    for (int i = 0; i < 3; i++) {               /* no network, and it waits: 0 for one, 1 till the song is over, 2 till another is asked for */
        lf_song_t sg = { "Song", "Abc", 200000 };
        const int before = s_events;
        char p[300];
        s_online = false; s_calls = 0;
        words_find(s_file, false, &sg, true);
        while (!s_holds) usleep(100);
        s_cb(false, s_cb_arg); usleep(20000);
        CHECK(s_events == before && words_busy(s_file) && !s_calls);
        s_online = true;
        if (i == 0) s_cb(true, s_cb_arg); else if (i == 1) words_no_wait(); else words_find(s_file, false, &sg, false);
        while (s_events == before) usleep(100);
        CHECK(words_take(p, sizeof p, &text) == (i == 1 ? WORDS_NO_WIFI : WORDS_FOUND) && !strcmp(p, s_file) && s_events == before + 1); free(text);
        while (s_holds) usleep(100);
    }
    remove(s_file); CHECK(find("Song", "Abc", 200000, true, &text) == WORDS_NOT_SAVED && is(s_lrc, NULL)); free(text);    /* deleted meanwhile */
    fclose(fopen(s_file, "w"));
    for (int i = 0; i < 200; i++) {             /* asked for the next one while it is still looking: one answer, for the last */
        const int before = s_events;
        lf_song_t s = { "Song", "Abc", 200000 };
        s_slow = 1;
        words_find("/nowhere/first.mp3", false, &s, false);
        if (i % 3) usleep((useconds_t)(i * 7));
        words_find(s_file, false, &s, false);
        CHECK(!words_busy("/nowhere/first.mp3"));
        s_slow = 0;
        while (s_events == before) usleep(100);
        char p[300];
        CHECK(words_take(p, sizeof p, &text) == WORDS_FOUND && !strcmp(p, s_file)); free(text);
        CHECK(s_events == before + 1);
    }
    remove(s_file);
    puts("addresses, matching, 20,000 damaged answers, the file, and a newer question: ok");
    return 0;
}
