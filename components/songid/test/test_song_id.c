/* Track IDs that must never change, and what makes two songs one */
#include "songid/song_id.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static const char *id(const char *t, const char *a, const char *b, const char *w, uint32_t ms)
{
    static char s[4][SONG_ID_TEXT];
    static int k;
    song_id_t i, j;
    char *o = s[k++ & 3];
    song_id_of(&i, t, a, b, w, ms);
    song_id_text(&i, o);
    CHECK(strlen(o) == 36 && o[14] == '5' && strchr("89ab", o[19]) && song_id_read(&j, o) && !memcmp(&i, &j, sizeof i));
    return o;
}
int main(void)
{
    /* the names cleaned up; from another file of the same song only the length differs a little */
    CHECK(!strcmp(id("Hoppípolla", "Björk", "Vetrarnótt", "", 241000), id("HOPPIPOLLA ", "bjork", "Vetrarnott", "", 239000)));
    CHECK(!strcmp(id("Don’t Stop (Live!)", "A", "B", "", 200000), id("Don't stop  live", "a", "b", "", 200000)));
    CHECK(strcmp(id("One", "A", "B", "", 200000), id("One", "A", "B", "", 260000)) && strcmp(id("One", "A", "B", "", 200000), id("One", "A", "C", "", 200000)));
    CHECK(strcmp(id("ab", "c", "", "", 0), id("a", "bc", "", "", 0)) && strcmp(id("", "", "", "2026-12-22T10:30:05", 200000), id("", "", "", "2026-12-22T10:30:06", 200000)));
    /* made with version 1 of the cleaning up; worked out by Python's uuid as well (test/host/run.sh) */
    puts(id("Hoppípolla", "Björk", "Vetrarnótt", "", 241000));
    puts(id("愛", "Перо", "Ærø & Œuvre", "2026-12-22T10:30:05", 4294967295u / 2));
    char l[400]; memset(l, 'x', sizeof l - 1); l[399] = 0;
    puts(id(l, l, l, l, 1));
    song_id_t a, b;
    song_id_random(&a); song_id_random(&b);
    CHECK(memcmp(&a, &b, 16) && a.b[6] >> 4 == 4 && file_id_random() != file_id_random());
    CHECK(!song_id_read(&a, "") && !song_id_read(&a, "7c1e520b-93d4-4f68-a537-0ec961f28d1") && !song_id_read(&a, "7c1e520b093d4-4f68-a537-0ec961f28d14") && !song_id_read(&a, "7c1e520g-93d4-4f68-a537-0ec961f28d14"));
    return 0;
}
