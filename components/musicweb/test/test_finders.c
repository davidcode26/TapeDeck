/* The lyrics finder and the cover finder: what they ask, and which answers they take. Tape Deck's own tests go on from here, with its downloads */
#include "musicweb/lyrics_find.h"
#include "musicweb/art_find.h"
#include "musicweb/air.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static lf_t s_f;
static const char *pick(const char *title, const char *artist, uint32_t ms, int ask, const char *json)
{
    lf_song_t s = { .ms = ms };
    snprintf(s.title, sizeof s.title, "%s", title); snprintf(s.artist, sizeof s.artist, "%s", artist);
    lf_begin(&s_f, &s, ask);
    lf_feed(&s_f, json, strlen(json));
    return lf_found(&s_f);
}
#define T(title, artist, dur, words) "{\"id\":1,\"trackName\":\"" title "\",\"artistName\":\"" artist "\",\"duration\":" dur ",\"plainLyrics\":\"x\\ny\",\"syncedLyrics\":" words ",\"lyricsfile\":null}"
#define W(x) "\"[00:01.00] " x "\\n[00:02.50] b\\n\""
#define EQ(got, want) do { const char *g_ = (got); CHECK(g_ && !strcmp(g_, "[00:01.00] " want "\n[00:02.50] b\n")); } while (0)

static void lyrics(void)
{
    char u[AIR_URL];
    CHECK(lf_url(u, sizeof u, &(lf_song_t){ "Bj\xC3\xB6rk & Co?", "A=B", 200600 }, 0) && !strcmp(u, "https://lrclib.net/api/get?track_name=Bj%C3%B6rk%20%26%20Co%3F&artist_name=A%3DB&duration=201"));
    CHECK(lf_url(u, sizeof u, &(lf_song_t){ "Song (feat. X) - 2011 Remaster", "One; Two", 1000 }, 1) && !strcmp(u, "https://lrclib.net/api/search?track_name=Song&artist_name=One"));
    CHECK(!lf_url(u, sizeof u, &(lf_song_t){ "", "A", 1000 }, 1) && !lf_url(u, sizeof u, &(lf_song_t){ "S", "", 1000 }, 0));
    for (size_t cap = 1; cap < 120; cap++) { char *b = malloc(cap); lf_url(b, cap, &(lf_song_t){ "Song", "Someone Else", 200000 }, cap & 1); free(b); }

    /* the length has to fit, and the lines have to have times */
    EQ(pick("Song", "A", 200000, 0, T("Song", "A", "201.3", W("a"))), "a");
    CHECK(!pick("Song", "A", 200000, 0, T("Song", "A", "204.0", W("a"))) && !pick("Song", "A", 200000, 0, T("Song", "A", "200.0", "null")));
    CHECK(!pick("Song", "A", 200000, 0, T("Song", "A", "200.0", "\"no stamps\\n[ar:me]\"")) && !pick("S", "A", 1000, 1, "[]") && !pick("S", "A", 1000, 1, "<html>"));
    /* of several: the names agree, and the nearest in length */
    EQ(pick("Song", "Abc", 200000, 1, "[" T("Song", "Abc", "202", W("far")) "," T("Song", "Abc", "200.5", W("near")) "," T("Song", "Abc", "190", W("wrong")) "," T("Other", "Abc", "200", W("other")) "," T("Song", "Xyz", "200", W("stranger")) "]"), "near");
    EQ(pick("Song", "Abc", 200000, 1, "[" T("Song (Live)", "Abc", "200", W("live")) "," T("Song", "Abc", "201", W("right")) "]"), "right");

    CHECK(lf_same("Deja vu", "D\xC3\xA9j\xC3\xA0 Vu", true) && !lf_same("Song", "Other", false));
    char p[64]; CHECK(lf_path(p, sizeof p, "Song.opus", ".lrc") && !strcmp(p, "Song.lrc"));
}

#define A(n, title, artist, date) "{\"id\":\"0000000" n "-aaaa-bbbb-cccc-00000000000" n "\",\"title\":\"" title "\",\"primary-type\":\"Album\",\"first-release-date\":\"" date "\",\"artist-credit\":[{\"name\":\"" artist "\"}]}"
#define L(x) "{\"release-groups\":[" x "]}"
static void covers(void)
{
    static af_t f;
    char u[AIR_URL];
    af_want_t w = { "Abbey \"Road\" (2019 Remaster)", "AC/DC & Co" };
    CHECK(af_url(u, sizeof u, &w, 0) && !strcmp(strstr(u, "query="), "query=releasegroup:%22Abbey%20Road%22%20AND%20artist:%22AC%2FDC%20%26%20Co%22"));
    CHECK(af_url(u, sizeof u, &w, 1) && !strcmp(strstr(u, "query="), "query=releasegroup:(abbey%20road)%20AND%20artist:(ac%20dc%20co)"));
    w = (af_want_t){ "???", "x" }; CHECK(!af_url(u, sizeof u, &w, 1) && !af_url(u, 40, &w, 0));

    w = (af_want_t){ "Blue (Deluxe)", "Joni" };
    af_begin(&f, &w);
    const char *j = L(A("1", "Blue Moon", "Joni", "2001") "," A("2", "Blue", "Joni", "1971-06") "," A("3", "Blue (Deluxe)", "Joni", "") "," A("4", "Blue", "Someone", "1971") ",{\"id\":\"../../../../x/../aaaaaaaaaaaaaaaaaaa\",\"title\":\"Blue\"}");
    CHECK(af_feed(&f, j, strlen(j)) && af_done(&f) == 3);
    CHECK(f.hit[0].level == AF_SAME && f.hit[0].id[35] == '3' && f.hit[1].level == AF_SAME_CORE && !strcmp(f.hit[1].year, "1971") && f.hit[2].level == AF_LIKE);
    CHECK(af_cover_url(u, sizeof u, &f.hit[0]) && strstr(u, f.hit[0].id));
    /* damaged: an album's number is never anything but a number */
    uint32_t r = 5; const size_t n = strlen(j); char *b = malloc(n);
    for (int i = 0; i < 20000; i++) {
        memcpy(b, j, n);
        for (int k = 0; k < 1 + i % 4; k++) { r = r * 1664525 + 1013904223; b[(r >> 8) % n] = i & 1 ? b[(r >> 16) % n] : (char)(r >> 24); }
        af_begin(&f, &w); af_feed(&f, b, n);
        for (int k = af_done(&f); k-- > 0;) CHECK(strlen(f.hit[k].id) == 36 && strspn(f.hit[k].id, "0123456789abcdefABCDEF-") == 36);
    }
    free(b);
}

int main(void)
{
    lyrics(); covers();
    printf("finders: all well\n");
    return 0;
}
