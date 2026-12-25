/* radio/air.c, radio/stations.c, audiofiles/mp3_writer.c: what stations and the directory send, whole, in crumbs, and damaged.
 *   test_radio OUT_DIR [raw answers of real stations, with their headers...] */
#include "audiofiles/media_read.h"
#include "webtext/webtext.h"
#include "musicweb/air.h"
#include "musicweb/stations.h"
#include "audiofiles/mp3_writer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static struct { uint32_t frames, titles; uint64_t bytes, sum; char title[600]; air_fmt_t f; char body[4000]; size_t bn; mp3_writer_t *w; } g;
static uint64_t mix(uint64_t h, const uint8_t *p, size_t n) { while (n--) h = (h ^ *p++) * 0x100000001b3ull; return h; }
static void on_frame(void *c, const air_fmt_t *f, const uint8_t *d, size_t n)
{
    (void)c;
    g.frames++; g.bytes += n; g.sum = mix(g.sum, d, n); g.f = *f;
    if (g.w && f->codec == AIR_MP3) CHECK(mp3w_frame(g.w, d, n) == 0);
}
static void on_title(void *c, const char *t) { (void)c; g.titles++; snprintf(g.title, sizeof g.title, "%s", t); }
static void on_body(void *c, const uint8_t *d, size_t n) { (void)c; if (g.bn + n < sizeof g.body) { memcpy(g.body + g.bn, d, n); g.bn += n; g.body[g.bn] = 0; } }
static const air_to_t SOUND = { .frame = on_frame, .title = on_title }, BODY = { .body = on_body };
static air_t a;

/* in pieces of `step` bytes; 0: of any length */
static air_result_t run(const char *url, const air_to_t *to, const uint8_t *p, size_t n, size_t step)
{
    mp3_writer_t *w = g.w;
    memset(&g, 0, sizeof g); g.w = w; g.sum = 1469598103934665603ull;
    air_begin(&a, url, to);
    while (n) {
        size_t k = step ? step : 1 + (size_t)rand() % 3000; if (k > n) k = n;
        uint8_t *own = malloc(k); memcpy(own, p, k);                    /* its own block: reading past it is noticed */
        const air_result_t rc = air_feed(&a, own, k); free(own);
        if (rc) return rc;
        p += k; n -= k;
    }
    return air_end(&a);
}
static air_result_t text(const char *url, const air_to_t *to, const char *s) { return run(url, to, (const uint8_t *)s, strlen(s), 0); }

typedef struct { uint8_t *p; size_t n; } blob_t;
static void put(blob_t *b, const void *p, size_t n) { b->p = realloc(b->p, b->n + n + 1); memcpy(b->p + b->n, p, n); b->n += n; }
static void puts_(blob_t *b, const char *s) { put(b, s, strlen(s)); }

static size_t mp3_fr(uint8_t *f, int i) { const uint8_t h[4] = { 0xFF, 0xFB, (uint8_t)(0x90 | (i % 38 == 37 ? 2 : 0)), 0x64 }; memcpy(f, h, 4); for (int k = 4; k < 418; k++) f[k] = (uint8_t)rand(); return i % 38 == 37 ? 418 : 417; }
static size_t aac_fr(uint8_t *f, int i)
{
    const size_t n = 200 + (size_t)(i * 37 % 300);
    const uint8_t h[7] = { 0xFF, 0xF1, 0x58, (uint8_t)(0x80 | n >> 11), (uint8_t)(n >> 3), (uint8_t)(n << 5 | 0x1F), 0xFC };
    memcpy(f, h, 7); for (size_t k = 7; k < n; k++) f[k] = (uint8_t)rand(); return n;
}

/* n frames, with titles every `every` bytes, in chunks */
static blob_t station(const char *head, bool aac, int n, size_t every, bool chunked, size_t junk, uint64_t *sum)
{
    blob_t s = { 0 }, m = { 0 }, out = { 0 };
    for (size_t i = 0; i < junk; i++) { uint8_t c = (uint8_t)(rand() % 255); put(&s, &c, 1); }
    *sum = 1469598103934665603ull;
    for (int i = 0; i < n; i++) { uint8_t f[600]; size_t k = aac ? aac_fr(f, i) : mp3_fr(f, i); put(&s, f, k); *sum = aac ? mix(*sum, f + 7, k - 7) : mix(*sum, f, k); }
    if (every) {
        size_t at = 0; int t = 0;
        for (; at + every <= s.n; at += every) {
            put(&m, s.p + at, every);
            char x[16 * 40] = { 0 }; int k = t++ % 3 ? 0 : snprintf(x + 1, sizeof x - 1, "StreamTitle='It's No %d - Don't';StreamUrl='';", t) + 15;
            x[0] = (char)(k / 16); put(&m, x, 1 + (size_t)(k / 16) * 16);
        }
        put(&m, s.p + at, s.n - at);
    } else put(&m, s.p, s.n);
    puts_(&out, head);
    for (size_t at = 0; at < m.n;) {
        if (!chunked) { put(&out, m.p, m.n); break; }
        size_t k = 1 + (size_t)rand() % 5000; if (k > m.n - at) k = m.n - at;
        char l[32]; snprintf(l, sizeof l, "%zx%s\r\n", k, rand() % 2 ? ";x=1" : ""); puts_(&out, l); put(&out, m.p + at, k); puts_(&out, "\r\n"); at += k;
    }
    if (chunked) puts_(&out, "0\r\n\r\n");
    free(s.p); free(m.p);
    return out;
}

static void streams(void)
{
    static const char *const heads[] = {
        "ICY 200 OK\r\nicy-notice1:<BR>\r\nicy-metaint:%s\r\n\r\n",
        "HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\nIcy-MetaInt: %s\r\n\r\n",
        "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\nTransfer-Encoding: Chunked\nicy-metaint: %s\n\n",
    };
    int n = 0;
    for (int h = 0; h < 3; h++) for (int aac = 0; aac < 2; aac++) for (int e = 0; e < 4; e++) for (int j = 0; j < 2; j++) {
        static const char *const ev[] = { "0", "100", "8192", "16000" };
        char head[300]; snprintf(head, sizeof head, heads[h], ev[e]);
        uint64_t want; blob_t b = station(head, aac, 400, (size_t)atoi(ev[e]), h == 2, j ? 700 : 0, &want);
        static const size_t steps[] = { 0, 1, 1460, 1 << 20 };
        for (int s = 0; s < 4; s++) {
            CHECK(run("http://x/", &SOUND, b.p, b.n, steps[s]) == AIR_OK);
            CHECK(g.frames == 400 && g.sum == want && g.f.codec == (aac ? AIR_AAC : AIR_MP3) && g.f.ch == 2);
            CHECK(aac ? g.f.rate == 24000 && g.f.samples == 1024 : g.f.rate == 44100 && g.f.samples == 1152 && g.f.kbps == 128);
            if (e) CHECK(g.titles && !strncmp(g.title, "It's No ", 8) && !strcmp(g.title + strlen(g.title) - 8, " - Don't"));
            n++;
        }
        /* damage: nothing may break, and what is whole again afterwards is found again */
        for (int d = 0; d < 12; d++) {
            uint8_t *x = malloc(b.n); memcpy(x, b.p, b.n);
            for (int k = 0; k < 1 + d * 4; k++) x[(d < 6 ? 400 : 0) + (size_t)rand() % (b.n - 400)] = (uint8_t)rand();
            run("http://x/", &SOUND, x, b.n, 0); free(x); n++;
        }
        free(b.p);
    }
    /* noise for ever is given up */
    blob_t b = { 0 }; puts_(&b, "HTTP/1.0 200 OK\r\n\r\n"); for (int i = 0; i < 400000; i++) { uint8_t c = (uint8_t)(rand() % 250); put(&b, &c, 1); }
    CHECK(run("http://x/", &SOUND, b.p, b.n, 0) == AIR_CANT_PLAY); free(b.p);
    /* a header without end */
    b = (blob_t){ 0 }; puts_(&b, "HTTP/1.0 200 OK\r\nX: "); for (int i = 0; i < 100000; i++) put(&b, "y", 1);
    CHECK(run("http://x/", &SOUND, b.p, b.n, 0) == AIR_OK && !g.frames); free(b.p);
    printf("streams: %d ways, all well\n", n);
}

static void addresses(void)
{
    static const struct { const char *at, *to, *is; } t[] = {
        { "http://a.b/x/y?z=/q", "http://c.d:8000/e", "http://c.d:8000/e" }, { "http://a.b/x/y?z=/q", "/e", "http://a.b/e" }, { "http://a.b/x/y?z=/q", "e", "http://a.b/x/e" },
        { "https://a.b", "e", "https://a.b/e" }, { "https://a.b:1?x", "//c/e", "https://c/e" },
    };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        char h[500]; snprintf(h, sizeof h, "HTTP/1.1 302 Found\r\nLocation: %s\r\n\r\n", t[i].to);
        CHECK(text(t[i].at, &SOUND, h) == AIR_GO_TO && !strcmp(a.url, t[i].is));
    }
    CHECK(text("http://x/", &SOUND, "HTTP/1.1 404 Not Found\r\n\r\n") == AIR_REFUSED && a.status == 404);
    CHECK(text("http://x/", &SOUND, "HTTP/1.1 302 Found\r\n\r\n") == AIR_REFUSED);
    CHECK(text("http://x/", &SOUND, "SSH-2.0-what\r\n\r\n") == AIR_REFUSED);
    /* playlists, said to be one or not */
    CHECK(text("http://x/a.pls", &SOUND, "HTTP/1.0 200 OK\r\nContent-Type: audio/x-scpls\r\n\r\n[playlist]\nNumberOfEntries=1\nFile1=http://s.t:80/u\n") == AIR_GO_TO && !strcmp(a.url, "http://s.t:80/u"));
    CHECK(text("http://x/a.m3u", &SOUND, "HTTP/1.0 200 OK\r\n\r\n#EXTM3U\r\n#EXTINF:-1,x\r\nhttps://s.t/u?a=1\r\n") == AIR_GO_TO && !strcmp(a.url, "https://s.t/u?a=1"));
    CHECK(text("http://x/a.m3u8", &SOUND, "HTTP/1.0 200 OK\r\nContent-Type: application/vnd.apple.mpegurl\r\n\r\n#EXTM3U\n#EXT-X-VERSION:3\nhttp://s/t.ts\n") == AIR_CANT_PLAY);
    CHECK(text("http://x/a.ogg", &SOUND, "HTTP/1.0 200 OK\r\n\r\nOggS............") == AIR_CANT_PLAY);

    bool tls; char h[32], r[700]; uint16_t port; const char *path;
    CHECK(web_url_split("https://a.b?x=1#y", &tls, h, sizeof h, &port, &path) && tls && port == 443 && !strcmp(h, "a.b") && !strcmp(path, "?x=1#y"));
    CHECK(air_request(r, sizeof r, h, port, tls, path, true, 0) > 0 && !strncmp(r, "GET /?x=1 HTTP/1.1\r\nHost: a.b\r\n", 31) && strstr(r, "Icy-MetaData: 1\r\n"));
    CHECK(!strstr(r, "github") && air_request(r, sizeof r, "musicbrainz.org", 443, true, "/", false, 0) > 0 && strstr(r, "\r\nUser-Agent: TapeDeck/0.2 ( https://github.com/davidcode26/TapeDeck )\r\n"));
    CHECK(web_url_split("HTTP://a:8000/x", &tls, h, sizeof h, &port, &path) && !tls && port == 8000 && air_request(r, sizeof r, h, port, tls, path, false, 5000000000ull) > 0 && strstr(r, "Host: a:8000\r\n") && !strstr(r, "Icy") && strstr(r, "\r\nRange: bytes=5000000000-\r\n"));
    static const char *const no[] = { "", "ftp://a/", "http://", "http:///x", "http://a:0/", "http://a:99999/", "http://a:8x/", "http://u:p@a/", "http://a/x y", "http://a/\r\nEvil: 1", "http://an.address.that.is.too.long.to.fit.in/" };
    for (size_t i = 0; i < sizeof no / sizeof *no; i++) CHECK(!web_url_split(no[i], &tls, h, sizeof h, &port, &path));
}

static void songs(void)
{
    static const struct { const char *raw, *artist, *title; } t[] = {
        { "Metallica - Welcome Home (Sanitarium)", "Metallica", "Welcome Home (Sanitarium)" }, { "Joe Mcbride - Lake O` The Pines ", "Joe Mcbride", "Lake O` The Pines" },
        { "Fresh Air", "", "Fresh Air" }, { "", NULL, NULL }, { " - ", NULL, NULL }, { "-", NULL, NULL }, { "Bj\xF6rk - J\xF3ga", "Bj\xC3\xB6rk", "J\xC3\xB3ga" }, { "Bj\xC3\xB6rk - J\xC3\xB3ga", "Bj\xC3\xB6rk", "J\xC3\xB3ga" },
        { "Morgan & Morgan, P.A. - text=\"Morgan & Morgan, P.A.\" song_spot=\"T\" MediaBaseId=\"0\"", NULL, NULL },
        { "Adele - text=\"Hello\" song_spot=\"M\" MediaBaseId=\"0\"", "Adele", "Hello" }, { " - text=\"Spot Block End\" amgTrackId=\"9876543\" length=\"00:00:00\"", NULL, NULL },
        { "A\tB\r\nC - D", "A B C", "D" },
        /* KOST and KIIS, as they came in December 2026 */
        { "title=\"Please Come Home For Christmas\",artist=\"JON BON JOVI\",url=\"song_spot=\"F\" MediaBaseId=\"0\" itunesTrackId=\"0\" length=\"00:02:52\"\"", "JON BON JOVI", "Please Come Home For Christmas" },
        { "Selena Gomez - text=\"Good For You\" song_spot=\"M\" MediaBaseId=\"2116612\" itunesTrackId=\"0\"", "Selena Gomez", "Good For You" },
        { "TITLE=\"The 12\" Mix\",ARTIST=\"\"Weird Al\" Yankovic\",url=\"\"", "\"Weird Al\" Yankovic", "The 12\" Mix" }, { "title=\"Hello\",artist=\"Adele\"", "Adele", "Hello" },
        { "title=\"Alone\"", "", "Alone" }, { "title=\"\",artist=\"\"", NULL, NULL }, { "title=\"", NULL, NULL }, { "title=\"Cut off here", "", "Cut off here" },
        { "title=\"Sweet James\",artist=\"Sweet James\",url=\"song_spot=\"T\" MediaBaseId=\"0\"\"", NULL, NULL },
    };
    CHECK(air_song_ms("Selena Gomez - text=\"Good For You\" song_spot=\"M\" amgArtworkURL=\"null\" length=\"00:03:06\" unsID=\"-1\"") == 186000);
    CHECK(!air_song_ms("Adele - Hello") && !air_song_ms(" length=\"00:00:00\"") && !air_song_ms(" length=\"00:03") && !air_song_ms(" length=\"00:99:06\"") && !air_song_ms(" length=\"-1:03:06\"") && !air_song_ms(" length=\"09:03:06\""));
    char ar[AIR_TEXT], ti[AIR_TEXT];
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        const bool ok = air_song(t[i].raw, ar, ti, sizeof ar);
        if (ok != (t[i].title != NULL) || (ok && (strcmp(ar, t[i].artist) || strcmp(ti, t[i].title)))) { fprintf(stderr, "song %zu: %d <%s> <%s>\n", i, ok, ar, ti); exit(1); }
    }
    for (int i = 0; i < 20000; i++) { char r[400]; int n = rand() % 399; for (int k = 0; k < n; k++) r[k] = (char)(rand() % 3 ? 32 + rand() % 96 : 1 + rand() % 255); r[n] = 0; air_song(r, ar, ti, sizeof ar); CHECK(strlen(ar) < AIR_TEXT && strlen(ti) < AIR_TEXT); }
}

static station_t st[ST_FOUND], back[ST_SAVED];
static void directory(const char *dir)
{
    CHECK(station_fm("WNYC 93.9 FM") == 939 && station_fm("102,7 KIIS") == 1027 && station_fm("Z 92 (Miami) - 92.3 FM") == 923 && station_fm("Radio 1") == 0 && station_fm("WVMT 620") == 0);
    CHECK(station_fm("v1.93.9") == 0 && station_fm("88.55") == 0 && station_fm("109.1") == 0 && station_fm("87.4") == 0 && station_fm("Bloomberg 99.1/105.7") == 991 && station_fm("99999999999999999999.1") == 0);

    static const char js[] = "[{\"stationuuid\":\"id-1\",\"name\":\"\\tKEXP \\u0022Seattle\\\" 90.3 \\ud83d\\ude00 caf\\u00e9\",\"url\":\"http://a/b\",\"url_resolved\":\"https://a.b/c?d=1\",\"tags\":\"indie,rock\",\"state\":\"Washington\",\"codec\":\"MP3\",\"bitrate\":128,\"hls\":0,\"geo_lat\":null},"
        "{\"stationuuid\":\"id-2\",\"name\":\"cut up\",\"url_resolved\":\"https://a.b/x.m3u8\",\"codec\":\"AAC\",\"bitrate\":0,\"hls\":1}, {\"stationuuid\":\"id-3\",\"name\":\"ogg\",\"url_resolved\":\"https://a.b/x\",\"codec\":\"OGG\",\"hls\":0},"
        "{\"stationuuid\":\"id-1\",\"name\":\"twice\",\"url_resolved\":\"https://a.b/c\",\"codec\":\"MP3\",\"hls\":0},{\"stationuuid\":\"id-5\",\"name\":\"x\",\"url_resolved\":\"\",\"url\":\"http://only/this\",\"country\":\"The United States Of America\",\"codec\":\"AAC+\",\"bitrate\":64,\"hls\":0,\"more\":{\"name\":[1,2,{\"a\":\"b\"}]}},"
        "{\"stationuuid\":\"id-6\",\"name\":\"bad\",\"url_resolved\":\"javascript:alert(1)\",\"codec\":\"MP3\",\"hls\":0}]";
    for (size_t step = 1; step < 40; step += 3) {
        st_found_t f = { .s = st, .max = ST_FOUND }; web_json_t j; web_json_begin(&j, st_found_pair, &f);
        for (size_t at = 0; at < sizeof js - 1; at += step) CHECK(web_json_feed(&j, js + at, sizeof js - 1 - at < step ? sizeof js - 1 - at : step));
        CHECK(f.n == 2 && !strcmp(st[0].name, "KEXP \"Seattle\" 90.3 \xF0\x9F\x98\x80 caf\xC3\xA9") && !strcmp(st[0].url, "https://a.b/c?d=1") && st[0].fm == 903 && st[0].kbps == 128 && !strcmp(st[0].place, "Washington"));
        CHECK(!strcmp(st[1].url, "http://only/this") && !strcmp(st[1].place, "United States") && !strcmp(st[1].codec, "AAC+"));
    }
    for (int i = 0; i < 20000; i++) {
        char *x = malloc(sizeof js); memcpy(x, js, sizeof js); for (int k = 0; k < 1 + i % 9; k++) x[(size_t)rand() % (sizeof js - 1)] = (char)rand();
        st_found_t f = { .s = back, .max = 3 }; web_json_t j; web_json_begin(&j, st_found_pair, &f); web_json_feed(&j, x, sizeof js - 1); CHECK(f.n <= 3); free(x);
    }
    area_t ar[4]; st_areas_t as = { .a = ar, .max = 4 }; web_json_t j; web_json_begin(&j, st_areas_pair, &as);
    static const char c[] = "[{\"name\":\"The United States Of America\",\"iso_3166_1\":\"US\",\"stationcount\":12484},{\"name\":\"Germany\",\"iso_3166_1\":\"DE\",\"stationcount\":\"6846\"},{\"name\":\"\",\"stationcount\":3}]";
    CHECK(web_json_feed(&j, c, sizeof c - 1)); st_areas_sort(&as); CHECK(as.n == 2 && !strcmp(ar[0].code, "DE") && ar[0].n == 6846 && !strcmp(ar[1].code, "US"));

    char u[400]; st_query_t q = { "US", "New York", "R&B caf\xC3\xA9" };
    CHECK(st_url_search(u, sizeof u, &q, true) && strstr(u, "&countrycode=US&stateExact=true&state=New%20York&tag=R%26B%20caf%C3%A9") && !st_url_search(u, 60, &q, true));
    CHECK(st_url_states(u, sizeof u, "The United States Of America") && strstr(u, "/json/states/The%20United%20States%20Of%20America/?"));

    char p[400], t[410]; snprintf(p, sizeof p, "%s/stations.m3u", dir); snprintf(t, sizeof t, "%s.tmp", p); remove(p); remove(t);
    CHECK(stations_load(p, back, ST_SAVED) == 0 && stations_save(p, st, 2) && stations_load(p, back, ST_SAVED) == 2 && !memcmp(back, st, 2 * sizeof *st));
    CHECK(rename(p, t) == 0 && stations_load(p, back, ST_SAVED) == 2);                       /* the power went half way */
    FILE *f = fopen(p, "w"); fputs("\xEF\xBB\xBF#EXTM3U\r\n#EXTINF:-1 tvg-logo=\"a,b\",WRMC 91.1\r\nhttp://x.y:80/z\r\nnot an address\r\n\r\nhttps://bare.org/s\r\n#EXTINF:-1,no address follows", f); fclose(f);
    CHECK(stations_load(p, back, ST_SAVED) == 2 && !strcmp(back[0].name, "WRMC 91.1") && back[0].fm == 911 && !strcmp(back[1].name, "bare.org") && stations_load(p, back, 1) == 1);
}

static uint32_t count(const char *p, media_info_t *mi, uint64_t *sum)
{
    static uint8_t b[8192]; size_t len; uint32_t smp, n = 0;
    media_reader_t *r = mr_open(p, mi); CHECK(r); *sum = 1469598103934665603ull;
    while (mr_read(r, b, sizeof b, &len, &smp) == 1) { *sum = mix(*sum, b, len); n++; }
    mr_close(r); return n;
}

static void files(const char *dir)
{
    char p[400]; snprintf(p, sizeof p, "%s/radio.mp3", dir);
    const rec_tags_t t = { .title = "J\xC3\xB3ga", .artist = "Bj\xC3\xB6rk", .album = "KEXP 90.3", .genre = "Radio", .comment = "c", .source = "KEXP 90.3", .encoder = "Tape Deck 0.2", .recorded = "2026-12-22T19:30:05", .partial = true };
    uint64_t want, got; media_info_t mi;
    static const int len[] = { 1, 2, 50, 199, 200, 201, 5000 };
    for (size_t i = 0; i < sizeof len / sizeof *len; i++) {
        blob_t b = station("HTTP/1.0 200 OK\r\n\r\n", false, len[i], 0, false, 0, &want); const size_t head = 19;
        mp3_writer_t *w = mp3w_open(p); CHECK(w);
        for (size_t at = head; at < b.n;) { const size_t k = b.p[at + 2] & 2 ? 418 : 417; CHECK(mp3w_frame(w, b.p + at, k) == 0); at += k; }
        CHECK(mp3w_sync(w) == 0);
        const uint32_t ms = mp3w_duration_ms(w);
        char cut[410]; snprintf(cut, sizeof cut, "%s/cut.mp3", dir); char cmd[900]; snprintf(cmd, sizeof cmd, "cp '%s' '%s'", p, cut); CHECK(system(cmd) == 0);
        CHECK(mp3w_close(w, &t) == 0);
        if (len[i] > 1) {
            CHECK(count(p, &mi, &got) == (uint32_t)len[i] && got == want && mi.duration_ms == ms);
            CHECK(!strcmp(mi.title, t.title) && !strcmp(mi.artist, t.artist) && !strcmp(mi.album, t.album) && !strcmp(mi.source, t.source) && mi.ours && mi.partial && !mi.place[0]);
        }
        /* the power goes: anywhere in the last frame, and right after the start */
        uint32_t d = 0;
        FILE *f = fopen(cut, "r+b"); fseek(f, 0, SEEK_END); const long sz = ftell(f);
        for (int k = 0; k < 3 && len[i] > 2; k++) { CHECK(ftruncate(fileno(f), sz - 1 - k * 138) == 0); CHECK(mp3w_recover(cut, &t, &d) == 0 && count(cut, &mi, &got) == (uint32_t)len[i] - 1 && mi.partial && mi.duration_ms == d); }
        fclose(f); CHECK(truncate(cut, 4200) == 0 && mp3w_recover(cut, &t, &d) != 0 && truncate(cut, 0) == 0 && mp3w_recover(cut, &t, &d) != 0); remove(cut);
        free(b.p);
    }
}

/* what real stations sent (curl --raw -i): only that nothing breaks, and that there is sound */
static void real(const char *dir, const char *path)
{
    FILE *f = fopen(path, "rb"); CHECK(f); static uint8_t b[4 << 20]; const size_t n = fread(b, 1, sizeof b, f); fclose(f);
    char p[400]; snprintf(p, sizeof p, "%s/real.mp3", dir);
    g.w = mp3w_open(p); const air_result_t rc = run("http://x/", &SOUND, b, n, 0);
    char ar[AIR_TEXT] = "", ti[AIR_TEXT] = ""; if (g.titles) air_song(g.title, ar, ti, sizeof ar);
    printf("%-10s rc %d status %d %s %6u Hz %u ch ~%3u kbps %5u frames %.1f s, lost %u  <%s> <%s>\n", strrchr(path, '/') + 1, rc, a.status, g.f.codec == AIR_AAC ? "AAC" : g.f.codec ? "MP3" : "-", g.f.rate, g.f.ch, g.f.kbps, g.frames, g.f.rate ? (double)g.frames * g.f.samples / g.f.rate : 0, a.lost, ar, ti);
    const uint32_t fr = g.frames; const bool mp3 = g.f.codec == AIR_MP3;
    if (mp3 && fr > 1) { const rec_tags_t t = { .title = "x", .encoder = "Tape Deck" }; CHECK(mp3w_close(g.w, &t) == 0); media_info_t mi; uint64_t s; const uint32_t c = count(p, &mi, &s); CHECK(c == fr && s == g.sum); } else mp3w_abort(g.w);
    g.w = NULL;
}

int main(int argc, char **argv)
{
    CHECK(argc >= 2);
    CHECK(text("http://x/", &BODY, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\n[{\"a\"\r\n4\r\n:1}]\r\n0\r\n\r\n") == AIR_OK && !strcmp(g.body, "[{\"a\":1}]"));
    streams(); addresses(); songs(); directory(argv[1]); files(argv[1]);
    for (int i = 2; i < argc; i++) real(argv[1], argv[i]);
    printf("radio: all well\n");
    return 0;
}
