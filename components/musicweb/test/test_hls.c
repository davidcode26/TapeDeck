/* Stations cut in pieces: which list is taken, where one begins, and the sound out of the pieces, in parts of any size, whole and damaged */
#include "musicweb/hls.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define OK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static uint8_t s_out[400000]; static size_t s_n;
static void out(void *ctx, const uint8_t *d, size_t n) { (void)ctx; OK(s_n + n <= sizeof s_out); memcpy(s_out + s_n, d, n); s_n += n; }
static uint32_t s_seed = 3;
static uint32_t any(void) { return s_seed = s_seed * 1664525u + 1013904223u, s_seed >> 8; }

/* an ADTS frame of 44.1 kHz, stereo */
static size_t frame(uint8_t *p, size_t size) { const uint8_t h[7] = { 0xFF, 0xF1, 0x50, (uint8_t)(0x80 | size >> 11), (uint8_t)(size >> 3), (uint8_t)(size << 5 | 0x1F), 0xFC }; memcpy(p, h, 7); for (size_t i = 7; i < size; i++) p[i] = (uint8_t)any(); return size; }
static uint8_t s_ts[600000]; static size_t s_ts_n;
static void pkt(int pid, bool start, const uint8_t *d, size_t n)       /* n up to 184 */
{
    uint8_t *p = s_ts + s_ts_n;
    s_ts_n += 188;
    memset(p, 0xFF, 188);
    p[0] = 0x47; p[1] = (uint8_t)((start ? 0x40 : 0) | pid >> 8); p[2] = (uint8_t)pid; p[3] = n < 184 ? 0x30 : 0x10;
    if (n < 184) { p[4] = (uint8_t)(183 - n); if (n < 183) p[5] = 0; }
    memcpy(p + 188 - n, d, n);
}
static void ts_of(const uint8_t *es, size_t n, int type)               /* with pictures in between, that nobody wants */
{
    uint8_t b[184]; s_ts_n = 0;
    memset(b, 0xFF, sizeof b); memcpy(b, (uint8_t[]){ 0, 0, 0xB0, 13, 0, 1, 0xC1, 0, 0, 0, 1, 0xF0, 0x00 }, 13); pkt(0, true, b, 184);
    memset(b, 0xFF, sizeof b); memcpy(b, (uint8_t[]){ 0, 2, 0xB0, 23, 0, 1, 0xC1, 0, 0, 0xE1, 0, 0xF0, 0, 0x1B, 0xE1, 1, 0xF0, 0, (uint8_t)type, 0xE1, 2, 0xF0, 0 }, 23); pkt(0x1000, true, b, 184);
    while (n) {
        size_t pes = n < 3000 ? n : 3000; n -= pes;
        memcpy(b, (uint8_t[]){ 0, 0, 1, 0xC0, 0, 0, 0x80, 0x80, 5, 0x21, 0, 1, 0, 1 }, 14);
        size_t k = pes < 170 ? pes : 170; memcpy(b + 14, es, k); pkt(0x102, true, b, 14 + k); es += k; pes -= k;
        pkt(0x101, true, b, 100);
        while (pes) { k = pes < 184 ? pes : 184; pkt(0x102, false, es, k); es += k; pes -= k; }
    }
}
static bool take(const uint8_t *d, size_t n) { static hls_un_t u; hls_un_begin(&u); s_n = 0; bool ok = true; for (size_t k; n && ok; d += k, n -= k) { k = 1 + any() % 700; if (k > n) k = n; ok = hls_un_feed(&u, d, k, out, NULL); } return ok; }

static uint32_t s_frames;
static void on_frame(void *c, const air_fmt_t *f, const uint8_t *d, size_t n) { (void)c; (void)d; (void)n; OK(f->codec == AIR_AAC); s_frames++; }

int main(void)
{
    char u[AIR_HOP];
    /* lists of lists: sound before pictures, the best sound that the Wi-Fi is sure to bring */
    OK(hls_variant("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=64000,CODECS=\"mp4a.40.5\"\nlow.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=192000,CODECS=\"mp4a.40.2\"\nhigh.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=1500000,CODECS=\"flac\"\nflac.m3u8\n", u, sizeof u) && !strcmp(u, "high.m3u8"));
    OK(hls_variant("#EXTM3U\r\n#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1x1\r\ntv.m3u8\r\n#EXT-X-STREAM-INF:AVERAGE-BANDWIDTH=9,BANDWIDTH=64000\r\nradio.m3u8\r\n", u, sizeof u) && !strcmp(u, "radio.m3u8"));
    OK(hls_variant("#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1x1\nbig\n#EXT-X-STREAM-INF:BANDWIDTH=500000,CODECS=\"avc1,mp4a\"\nsmall\n", u, sizeof u) && !strcmp(u, "small"));
    OK(!hls_variant("#EXTM3U\n#EXTINF:6,\na.ts\n", u, sizeof u) && !hls_variant("", u, sizeof u) && !hls_variant("#EXT-X-STREAM-INF:BANDWIDTH=1\n", u, sizeof u));
    /* pieces */
    const char *l = "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXT-X-MEDIA-SEQUENCE:18446744073\n#EXTINF:6.0,\n1.aac\n#EXTINF:5.9,title=\"So What\",artist=\"Miles Davis\"\n2.aac?x=1\n#EXTINF:6,no desc\n/3.aac\n#EXT-X-PROGRAM-DATE-TIME:2026\n#EXTINF:6,Miles Davis - Blue in Green\n4.aac";
    hls_info_t i; static hls_piece_t p;
    OK(hls_info(l, &i) && i.first == 18446744073ull && i.n == 4 && i.target_ms == 6000 && !i.ended);
    OK(hls_begin_at(l, &i) == i.first + 2);
    OK(hls_piece(l, i.first, &p) && !strcmp(p.url, "1.aac") && !p.title[0] && p.ms == 6000);
    char ar[128], ti[128];
    OK(hls_piece(l, i.first + 1, &p) && !strcmp(p.url, "2.aac?x=1") && air_song(p.title, ar, ti, sizeof ti) && !strcmp(ti, "So What") && !strcmp(ar, "Miles Davis"));
    OK(hls_piece(l, i.first + 2, &p) && !p.title[0] && hls_piece(l, i.first + 3, &p) && !strcmp(p.title, "Miles Davis - Blue in Green") && !strcmp(p.url, "4.aac"));
    OK(!hls_piece(l, i.first + 4, &p) && !hls_piece(l, i.first - 1, &p));
    OK(hls_info("#EXTM3U\n#EXT-X-KEY:METHOD=NONE\n#EXTINF:3,\na\n#EXT-X-ENDLIST\n", &i) && i.ended && hls_begin_at("#EXTINF:3,\na\n", &i) == 0);
    OK(!hls_info("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"k\"\n#EXTINF:3,\na\n", &i) && !hls_info("#EXTM3U\n#EXT-X-MAP:URI=\"i.mp4\"\n", &i) && !hls_info("<html>", &i));
    OK(hls_join(u, sizeof u, "https://h/a/b.m3u8?t=/x", "c.ts") && !strcmp(u, "https://h/a/c.ts") && hls_join(u, sizeof u, "https://h/a/b", "/c") && !strcmp(u, "https://h/c") && hls_join(u, sizeof u, "https://h/a", "//g/c") && !strcmp(u, "https://g/c") && !hls_join(u, 5, "https://h/a", "c"));

    static const char *const dots[][2] = { { "../c", "https://h/a/c" }, { "../../../c?x=../y", "https://h/c?x=../y" }, { "./c", "https://h/a/b/c" }, { "d/../c/.", "https://h/a/b/c/" }, { "/x/..", "https://h/" }, { "..c", "https://h/a/b/..c" }, { "//g//c", "https://g//c" } };
    for (size_t k = 0; k < sizeof dots / sizeof *dots; k++) OK(hls_join(u, sizeof u, "https://h/a/b/l", dots[k][0]) && !strcmp(u, dots[k][1]));

    /* sound as it is, behind tags with the time, and out of a transport stream */
    static uint8_t es[260000], in[300000]; size_t n = 0;
    for (int k = 0; k < 500; k++) n += frame(es + n, 200 + any() % 300);
    uint8_t tag[73] = { 'I', 'D', '3', 4, 0, 0, 0, 0, 0, 63 };
    memcpy(in, tag, 73); memcpy(in + 73, tag, 73); memcpy(in + 146, es, n);
    for (int k = 0; k < 20; k++) { OK(take(es, n) && s_n == n && !memcmp(s_out, es, n)); OK(take(in, n + 146) && s_n == n && !memcmp(s_out, es, n)); }
    ts_of(es, n, 0x0F);
    for (int k = 0; k < 20; k++) OK(take(s_ts, s_ts_n) && s_n == n && !memcmp(s_out, es, n));
    ts_of(es, n, 0x11); OK(!take(s_ts, s_ts_n));             /* a kind we don't know */
    OK(!take((const uint8_t *)"\0\0\0\x18" "ftypmp42....", 16));
    /* the pieces make one stream for air.h */
    ts_of(es, n, 0x0F);
    { static air_t a; const air_to_t to = { .frame = on_frame }; air_begin(&a, "", &to); a.in_body = true; for (int k = 0; k < 3; k++) { OK(take(s_ts, s_ts_n)); for (size_t at = 0; at < s_n; at += 1000) OK(air_feed(&a, s_out + at, s_n - at < 1000 ? s_n - at : 1000) == AIR_OK); } OK(s_frames == 1500 && a.frames == 1500); }
    /* damaged: nothing worse than less sound */
    for (int k = 0; k < 400; k++) { ts_of(es, 20000, 0x0F); for (int j = 0; j < 30; j++) s_ts[any() % s_ts_n] = (uint8_t)any(); take(s_ts + any() % 300, s_ts_n - 300); }
    for (int k = 0; k < 20000; k++) { char t[400]; snprintf(t, sizeof t, "%s", l); for (int j = 0; j < 6; j++) t[any() % strlen(l)] = (char)(any() % 96 + 32); if (hls_info(t, &i)) { hls_begin_at(t, &i); for (uint32_t j = 0; j <= i.n; j++) hls_piece(t, i.first + j, &p); } hls_variant(t, u, sizeof u); }
    puts("pieces ok");
    return 0;
}
