/* A path that is typed letter by letter (lib/path_look.c): at every pause there is exactly what an ordinary search would have found, or as much of it as there
 * is room for; and nothing that didn't fit what was typed last */
#include "lib/path_look.h"
#include "lib/search.h"
#include "songid/song_id.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s (\"%s\")\n", __FILE__, __LINE__, #c, s_now); exit(1); } } while (0)
enum { SONGS = 12000 };
static char s_now[80];
static char s_path[SONGS][120];
bool library_shelf_shown(lib_by_t by, lib_shelf_t *out) { (void)by; (void)out; return false; }
void library_shelf_free(lib_shelf_t *s) { (void)s; }
const char *library_shelf_name(const lib_shelf_t *s, uint32_t i, char *out) { (void)s; (void)i; *out = 0; return out; }
const uint32_t *library_shelf_songs(const lib_shelf_t *s, uint32_t i, uint32_t *n) { (void)s; (void)i; *n = 0; return NULL; }
const char *library_text(uint32_t id, lib_text_t what) { (void)id; (void)what; return ""; }
const char *library_title(uint32_t id, char *out) { (void)id; *out = 0; return out; }
void library_reading(bool on) { (void)on; }
uint32_t library_next_file(uint32_t from, uint64_t *file, uint32_t *ms) { while (from % 11 == 5) from++; if (from >= SONGS) return LIB_NONE; *file = from + 1; *ms = 1; return from; }
const char *library_path(uint32_t id, char *out) { snprintf(out, LIB_PATH_MAX, "%s", s_path[id]); return out; }

static path_look_t s_have[PATH_LOOKS];
static int wait_for(void)
{
    uint32_t seen;
    bool done = false;
    int n = 0;
    for (int i = 0; !done; i++) { OK(i < 20000); seen = 0; n = path_look_have(s_have, &seen, &done); if (!done) usleep(500); }
    OK(path_look_have(s_have, &seen, &done) == -1 && done);
    return n;
}
static void check(const char *typed)
{
    static char want[SONGS][120];
    int wants = 0, folders = 0, had = 0;
    snprintf(s_now, sizeof s_now, "%s", typed);
    OK(path_look("/card/TapeDeck", typed));
    const int n = wait_for();
    char plain[80];
    text_plain(plain, sizeof plain, typed);
    const bool slash = *typed && typed[strlen(typed) - 1] == '/';
    for (int i = 0; i < SONGS; i++) {
        if (i % 11 == 5) continue;
        const char *p = s_path[i] + 6;                       /* "/card/" */
        const size_t k = search_path(p, plain, slash);
        if (!k) continue;
        bool is = false;
        for (int j = wants; j-- && !is;) is = strlen(want[j]) == k && !strncmp(want[j], p, k);
        if (is) continue;
        snprintf(want[wants++], sizeof want[0], "%.*s", (int)k, p);
        folders += p[k] == '/';
    }
    OK(n == (wants < PATH_LOOKS ? wants : PATH_LOOKS));
    for (int i = 0; i < n; i++) {
        bool is = false;
        for (int j = 0; j < wants && !is; j++) is = !strcmp(want[j], s_have[i].path);
        OK(is);
        for (int j = 0; j < i; j++) OK(strcmp(s_have[i].path, s_have[j].path));
        if (i) OK(s_have[i - 1].folder > s_have[i].folder || (s_have[i - 1].folder == s_have[i].folder && strcasecmp(s_have[i - 1].path, s_have[i].path) < 0));
        had += s_have[i].folder;
    }
    OK(had == (folders < PATH_LOOKS ? folders : PATH_LOOKS));
}
int main(void)
{
    static const char *const top[] = { "Music", "Compilations", "Old CDs", "Caf\xc3\xa9" }, *const band[] = { "Red Lamp", "Blue Harbor", "The Combs", "90s Hits", "Comp Tapes" };
    srand(5);
    for (int i = 0; i < SONGS; i++) {
        const int a = i / 3000, b = i / 12;
        snprintf(s_path[i], sizeof s_path[i], "/card/%s/%s %d/CD%d/%02d %s %c.mp3", top[a], band[b % 5], b, 1 + i % 12 / 6 * 9, i % 12, i % 7 ? "Song" : "Company", 'a' + i % 26);
    }
    /* what there is of a path */
    OK(!strcmp(search_path_own("/card/TapeDeck/Library/A/b.mp3", "/card/TapeDeck"), "A/b.mp3") && !strcmp(search_path_own("/card/A/b.mp3", "/card/TapeDeck"), "A/b.mp3") && !strcmp(search_path_own("/card/TapeDeck2/b.mp3", "/card/TapeDeck"), "TapeDeck2/b.mp3"));
    char p[] = "Music/The Combs 7/CD1/03 Song.mp3";
    OK(search_path(p, "comb", false) == 17 && search_path(p, "music", false) == 5 && search_path(p, "music", true) == 17 && search_path(p, "cd1 03", false) == strlen(p) && search_path(p, "cd1", true) == strlen(p));
    OK(!search_path(p, "cd", true) && !search_path(p, "song", true) && !search_path(p, "", false) && !search_path(p, "xyz", false) && search_path(p, "combs 7 cd1", true) == strlen(p));

    bool done;
    uint32_t seen = 0;
    OK(path_look("/card/TapeDeck", "") && path_look_have(s_have, &seen, &done) == -1);
    static const char *const words[] = { "c", "co", "com", "comp", "compi", "compilations", "compilations/", "compilations/r", "compilations/red lamp 3", "comp", "company", "company b", "cafe", "caf\xc3\xa9/", "cd1", "cd1/", "cd10/",
                                         "blue harbor 11", "blue harbor 111", "blue harbor 111/", "nothing here", "n", "/", "", "90s hits 13/cd1", "song z.mp3" };
    for (size_t i = 0; i < sizeof words / sizeof *words; i++) check(words[i]);
    for (int k = 0; k < 60; k++) {                           /* faster than it can look: letters come and go, and in the end it is right */
        const char *w = words[(size_t)rand() % (sizeof words / sizeof *words)];
        char t[80];
        for (size_t i = 1; i <= strlen(w); i++) { snprintf(t, sizeof t, "%.*s", (int)i, w); OK(path_look("/card/TapeDeck", t)); if (rand() % 3 == 0) usleep((useconds_t)(rand() % 1500)); }
        check(w);
    }
    OK(path_look("/card/TapeDeck", NULL) && !wait_for());
    puts("paths while they are typed: ok");
    return 0;
}
