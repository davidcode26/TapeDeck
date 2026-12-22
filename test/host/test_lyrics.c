/* Lyrics from tags, the .lrc beside a song that beats them, and damaged files under AddressSanitizer. */
#include "lib/lyrics.h"
#include "play/media_read.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, s_file); exit(1); } } while (0)
static const char *s_dir, *s_file = "";
static char s_path[600];
static const char *at(const char *n) { s_file = n; snprintf(s_path, sizeof s_path, "%s/%s", s_dir, n); return s_path; }

/* want: "ms text|ms text", or without times for plain lyrics; NULL: none */
static void is(const char *file, bool timed, const char *want)
{
    lyrics_t l;
    bool got = lyrics_load(at(file), &l);
    CHECK(got == (want != NULL));
    if (!got) return;
    char b[500]; size_t o = 0; b[0] = 0;
    for (uint32_t i = 0; i < l.n; i++) {
        if (timed) o += (size_t)snprintf(b + o, sizeof b - o, "%s%u %s", i ? "|" : "", (unsigned)l.line[i].ms, l.line[i].text);
        else if (l.line[i].text[0]) o += (size_t)snprintf(b + o, sizeof b - o, "%s%s", o ? "|" : "", l.line[i].text);
    }
    if (l.timed != timed || strcmp(b, want)) { fprintf(stderr, "FAIL %s: timed %d, \"%s\" instead of \"%s\"\n", file, l.timed, b, want); exit(1); }
    lyrics_free(&l);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2); s_dir = argv[1];
#define LRC "1500 Björk sings|3000 日本|4000 "
    is("uslt_lrc.mp3", true, LRC);          is("lyr.m4a", true, LRC);        is("both.opus", true, LRC);
    is("uslt_plain.mp3", false, "One|Two é"); is("plain.opus", false, "One|Two"); is("ult.mp3", false, "old|tag");
    is("uslt_latin.mp3", false, "café ÿà|b");
    is("sylt.mp3", true, "1500 First|2500 |61003 Second");
    is("sylt_syl.mp3", true, "1000 Hello you|5000 New line");
    is("sylt_u16.mp3", true, "7000 Zwölf");  is("sylt_frames.mp3", false, "fallback");
    is("none.mp3", false, NULL);             is("none.opus", false, NULL);
    FILE *f = fopen(at("both.lrc"), "w"); fputs("[00:09.00]mine", f); fclose(f);
    is("both.opus", true, "9000 mine");
    f = fopen(at("both.lrc"), "w"); fputs("[ti:nothing in it]", f); fclose(f);
    is("both.opus", true, LRC); remove(at("both.lrc"));

    static const char *const src[] = { "uslt_lrc.mp3", "sylt_syl.mp3", "sylt_u16.mp3", "uslt_latin.mp3", "lyr.m4a", "both.opus" };
    srand(5);
    for (int k = 0; k < 6; k++) {
        f = fopen(at(src[k]), "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
        uint8_t *a = malloc((size_t)n), *b = malloc((size_t)n); CHECK(fread(a, 1, (size_t)n, f) == (size_t)n); fclose(f);
        long from = 0;                      /* an M4A is mostly audio: damage the tags, which come last or first */
        if (k == 4) for (from = n - 8; from > 0 && memcmp(a + from, "udta", 4); from--) { }
        char name[40]; snprintf(name, sizeof name, "bad%s", strrchr(src[k], '.'));
        int fd = -1;
        for (int i = 0; i < 1000; i++) {
            memcpy(b, a, (size_t)n);
            long span = n - from < 700 ? n - from : 700;
            for (int j = 0; j <= rand() % 4; j++) b[from + rand() % span] = (uint8_t)(rand() & 1 ? 0xFF : rand());
            size_t len = i % 5 ? (size_t)n : (size_t)(from + rand() % span);
            f = fopen(at(name), "wb"); CHECK(fwrite(b, 1, len, f) == len); fclose(f);
            lyrics_t l; if (lyrics_load(s_path, &l)) lyrics_free(&l);
            uint8_t *img; size_t il; if (k > 3 && media_cover(s_path, &img, &il) == 0) free(img);
        }
        (void)fd; free(a); free(b); remove(s_path);
    }
    puts("test_lyrics OK");
    return 0;
}
