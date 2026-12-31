#include "server/put_path.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static char o[384];
static bool is(const char *asked, const char *to) { return put_path("/m", asked, o, sizeof o) && !strcmp(o, to); }
static bool no(const char *asked) { return !put_path("/m", asked, o, sizeof o); }
int main(void)
{
    CHECK(is("a.mp3", "/m/a.mp3") && is("Björk/Début/01 a.FLAC", "/m/Björk/Début/01 a.FLAC") && is("/x//y/cover.JPG", "/m/x/y/cover.JPG"));
    CHECK(is("AC\\DC: Live?/a.mp3", "/m/AC_DC_ Live_/a.mp3") && is("R.E.M./ Up. /a.mp3", "/m/R.E.M/Up/a.mp3") && is("x/a.lrc", "/m/x/a.lrc"));
    CHECK(no("") && no("/") && no("../a.mp3") && no("x/../../a.mp3") && no("x/./a.mp3") && no(".DS_Store") && no("x/._a.mp3") && no(".rec/a.mp3") && no("x/a.mp3/"));
    CHECK(no("a.exe") && no("a") && no("mp3") && no("a.txt") && no("a.mp3 .") == false);
    char *lang = malloc(1000); memset(lang, 'a', 999); memcpy(lang + 995, ".mp3", 5); CHECK(no(lang)); free(lang);
    CHECK(put_path_other("/m/a.b/c.mp3", 1, o, sizeof o) && !strcmp(o, "/m/a.b/c.mp3") && put_path_other("/m/a.b/c.mp3", 2, o, sizeof o) && !strcmp(o, "/m/a.b/c (2).mp3") && !put_path_other("/m/c.mp3", 2, o, 10));
    srand(1);
    for (int i = 0; i < 300000; i++) {                       /* whatever is asked for: never out of the folder, never past the end */
        static const char k[] = "./\\ a:.mp3";
        char a[40], *b = malloc(24);
        size_t n = (size_t)rand() % sizeof a;
        for (size_t j = 0; j < n; j++) a[j] = k[(size_t)rand() % (sizeof k - 1)];
        a[n ? n - 1 : 0] = 0;
        if (put_path("/m", a, b, 24)) CHECK(!strncmp(b, "/m/", 3) && !strstr(b, "/.") && !strstr(b, "//") && strlen(b) < 24);
        free(b);
    }
    puts("where an upload goes: OK");
    return 0;
}
